const LocomotionBlendSpace::Weights& CpuSkinnedMesh::SetLocomotionBlendSpace(const LocomotionBlendSpace::Request& request)
{
    m_LocomotionBlendWeights = LocomotionBlendSpace::Resolve(request, [this](const char* name) {
        const auto clip = m_Clips.find(name);
        return clip != m_Clips.end() && std::isfinite(clip->second.DurationTicks) &&
            clip->second.DurationTicks > 0.0 && clip->second.MatchedChannelCount > 0;
    });
    return m_LocomotionBlendWeights;
}

void CpuSkinnedMesh::ClearLocomotionBlendSpace()
{
    m_LocomotionBlendWeights = {};
    m_LocomotionBlendApplied = false;
    m_LocomotionBlendGlobals.clear();
    m_LocomotionBlendBones.clear();
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    m_LocomotionBlendLocalPose.clear();
    ResetBlendSpaceSupport();
#endif
}

bool CpuSkinnedMesh::GetRenderedBoneModelTransform(const std::string& name, Matrix& result) const
{
    if (!m_LocomotionBlendApplied || m_LocomotionBlendBones.empty()) return GetBoneModelTransform(name, result);
    const auto found = m_BoneIndexMap.find(name);
    if (found == m_BoneIndexMap.end() || !m_LastPoseDrawable || m_LastUsedBasePoseFallback) return false;
    const auto index = found->second;
    result = m_Bones[index].OffsetMatrix.Invert() * m_LocomotionBlendBones[index];
    return true;
}

Matrix CpuSkinnedMesh::MakeSkinningMatrix(const Matrix& offset, const Matrix& global) const
{
    // The ordinary and experimental poses use the same FBX matrix convention.
    switch (m_SkinningMatrixMode)
    {
    case 1: return m_GlobalInverseTransform * global * offset;
    case 2: return global * offset * m_GlobalInverseTransform;
    case 3: return m_GlobalInverseTransform * offset * global;
    case 4: return offset * global;
    case 5: return global * offset;
    case 6: return (offset * global * m_GlobalInverseTransform).Transpose();
    case 7: return (m_GlobalInverseTransform * global * offset).Transpose();
    case 8: return (global * offset * m_GlobalInverseTransform).Transpose();
    case 9: return (m_GlobalInverseTransform * offset * global).Transpose();
    case 10: return (offset * global).Transpose();
    case 11: return (global * offset).Transpose();
    default: return offset * global * m_GlobalInverseTransform;
    }
}

const std::vector<Matrix>* CpuSkinnedMesh::PrepareLocomotionBlendBones(const AnimationClip* driver)
{
    using namespace LocomotionBlendSpace;
    m_LocomotionBlendApplied = false;
    m_LocomotionBlendBones.clear();
    if (m_LocomotionBlendWeights.Count == 0 || !driver || m_StopActive)
    {
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        ResetBlendSpaceSupport();
#endif
        return nullptr;
    }
    const auto* driverSite = FindSite(driver->Name);
    if (!driverSite || m_CurrentLocalPose.size() != m_Nodes.size())
    {
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        ResetBlendSpaceSupport();
#endif
        return nullptr;
    }

    const auto& action = GameTuning::Action();
    struct Contacts { std::array<float, 2> Begin, Length; };
    const auto contacts = [&](const Site& site
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        , bool physical = false
#endif
        ) {
        const bool running = site.Lane == Tier::Run;
        Contacts cycle = running ? Contacts{{action.RunLeftFootNormalizedTime, action.RunRightFootNormalizedTime}, {.36f, .36f}} :
            Contacts{{action.WalkLeftFootNormalizedTime, action.WalkRightFootNormalizedTime}, {.54f, .54f}};
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        const auto& file = GetClipSourcePath(site.Clip);
        if (physical && (PlayerAnimationProfile::IsOriginalMotionSource(file) || file.find("PlayerAnimated/Animations/Anim_") != std::string::npos ||
            file.find("Player_Original1010_Directional_v05/") != std::string::npos))
        {
            // Measured from each shoe's low, rearward-moving interval on the
            // original cycles. Side steps retain that cadence; audio markers
            // remain separate and are not changed by the trial.
            cycle = running ? Contacts{{.30f, .82f}, {.34f, .31f}} : Contacts{{.22f, .70f}, {.57f, .60f}};
        }
#endif
        if (site.Direction == 180.0f)
        {
            // These backward FBXs are the authored forward cycles played in reverse.
            // The old toe-off is the new contact; phase still advances forwards.
            for (int side = 0; side < 2; ++side)
                cycle.Begin[side] = LocomotionPhase::Wrap(1.0f - cycle.Begin[side] - cycle.Length[side]);
        }
        return cycle;
    };
    const auto driverContacts = contacts(*driverSite);
    struct Evaluation
    {
        const AnimationClip* Clip = nullptr;
        const PlayerPoseAnimation::Clip* Edit = nullptr;
        float Phase = 0, Weight = 0, Carry = 0, Guard = 0;
    };
    std::array<Evaluation, 4> poses;
    const bool bakedCarry = GetClipSourcePath("Idle") == PlayerAnimationProfile::FullBodyIdleFile && ClipHasBakedWeaponPose("Idle");
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    std::array<float, 2> support{};
    const bool supportEnabled = m_FootGround.BlendSpaceSupport && m_FootGround.Probe && m_PoseEvaluationDeltaSec > 0.0f &&
        !(m_IsBlending && m_CrossFadeMethod == 0);
#endif
    const std::size_t count = m_LocomotionBlendWeights.Count;
    std::size_t reference = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        auto& sample = m_LocomotionBlendWeights.Samples[i];
        const auto source = m_Clips.find(sample.Clip);
        const auto* site = FindSite(sample.Clip);
        if (source == m_Clips.end() || !site) return nullptr;
        const auto& clip = source->second;
        float phase = m_VisualNormalizedTime;
        if (site->Lane == Tier::Idle && driverSite->Lane != Tier::Idle) phase = .2f;
        else if (site->Lane != Tier::Idle && driverSite->Lane != Tier::Idle && &clip != driver)
        {
            const auto targetContacts = contacts(*site);
            phase = LocomotionPhase::Map(phase, driverContacts.Begin[0], driverContacts.Begin[1],
                targetContacts.Begin[0], targetContacts.Begin[1]);
        }
        if (&clip != driver)
            phase = static_cast<float>(GetClipTimeMap(clip.Name).SourceAtFloatNormalized(phase));
        const bool carry = m_WeaponCarryPoseEnabled && !clip.BakedWeaponPose && m_WeaponGuardRotations.size() == 3;
        const float guard = clip.Name == "Walk" ? .88f : clip.Name == "Run" ? .78f : clip.Name.starts_with("Strafe") ? .92f : 0.0f;
        poses[i] = {&clip, m_PoseEditsEnabled ? GetPoseEdit(clip.Name) : nullptr,
            phase, sample.Weight, carry ? 1.0f : 0.0f, guard};
        sample.Phase = phase;
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        if (supportEnabled && site->Lane != Tier::Idle)
        {
            const auto targetContacts = contacts(*site, true);
            for (int side = 0; side < 2; ++side)
            {
                const float fromHeel = LocomotionPhase::Wrap(phase - targetContacts.Begin[side]);
                support[side] += sample.Weight * AnimationDeadBlend::Weight(fromHeel, .065f) *
                    AnimationDeadBlend::Weight(targetContacts.Length[side] - fromHeel, .085f);
            }
        }
#endif
        if (sample.Weight > m_LocomotionBlendWeights.Samples[reference].Weight) reference = i;
    }
    m_LocomotionBlendApplied = true;
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    if (!supportEnabled) ResetBlendSpaceSupport();
#endif
    // Keep the exact original palette at an already-selected endpoint until
    // contact correction is needed. Pure BackwardRun is eligible for it too.
    const bool baseEndpoint = count == 1 && poses[0].Clip == driver;
    if (baseEndpoint)
    {
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        const bool corrected = supportEnabled && ApplyBlendSpaceSupport(support, true);
        m_LocomotionBlendGlobals.clear();
        m_LocomotionBlendLocalPose.clear();
        return corrected ? &m_LocomotionBlendBones : nullptr;
#else
        return nullptr;
#endif
    }

    const float entry = m_IsBlending && m_CrossFadeMethod != 0 ? GetBlendRate() : 1.0f;
    m_LocomotionBlendGlobals.resize(m_Nodes.size());
    m_LocomotionDisplayedLocalPose.resize(m_Nodes.size());
    m_LocomotionBlendBones.resize(m_Bones.size());
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    if (supportEnabled) m_LocomotionBlendLocalPose.resize(m_Nodes.size());
#endif
    for (std::size_t i = 0; i < m_Bones.size(); ++i) m_LocomotionBlendBones[i] = m_Bones[i].FinalMatrix;
    for (int n = 0; n < static_cast<int>(m_Nodes.size()); ++n)
    {
        const auto& node = m_Nodes[n];
        if (node.Parent >= n)
        {
            m_LocomotionBlendApplied = false;
            m_LocomotionBlendGlobals.clear();
            m_LocomotionBlendBones.clear();
            return nullptr;
        }
        const auto carryJoint = m_WeaponGuardRotations.find(n);
        std::array<LocalBonePose, 4> local;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& sample = poses[i];
            const auto& clip = *sample.Clip;
            const auto channel = clip.ChannelIndexMap.find(node.Name);
            auto pose = DecomposeLocalPose(channel == clip.ChannelIndexMap.end() ? node.LocalTransform :
                BuildChannelTransform(clip.Channels[channel->second], sample.Phase * clip.DurationTicks, node.LocalTransform));
            if (sample.Carry > 0.0f && carryJoint != m_WeaponGuardRotations.end())
            {
                pose.Rotation = Quaternion::Slerp(pose.Rotation, carryJoint->second, sample.Guard);
                const float roll = node.Name == "mixamorig:RightForeArm" ? 15.0f : node.Name == "mixamorig:RightHand" ? 10.0f : 0.0f;
                const float degrees = bakedCarry ? roll * (1.0f - sample.Guard) : roll;
                pose.Rotation = Quaternion::CreateFromRotationMatrix(Matrix::CreateRotationY(-DirectX::XMConvertToRadians(degrees)) *
                    Matrix::CreateFromQuaternion(pose.Rotation));
            }
            if (const auto grip = m_WeaponFingerRotations.find(n); grip != m_WeaponFingerRotations.end())
                pose.Rotation = grip->second;
            if (clip.Name == "Idle") ApplyIdleLeftFingerFlex(n, pose.Rotation);
            if (sample.Edit)
            {
                const auto track = sample.Edit->Tracks.find(node.Name);
                if (track != sample.Edit->Tracks.end())
                {
                    const auto offset = PlayerPoseAnimation::Evaluate(track->second, sample.Phase);
                    pose.Position += offset.Position;
                    pose.Rotation = Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(offset.Rotation) *
                        Matrix::CreateFromQuaternion(pose.Rotation));
                }
            }
            pose.Rotation.Normalize();
            local[i] = pose;
        }

        LocalBonePose blended{Vector3::Zero, Quaternion(0, 0, 0, 0), Vector3::Zero};
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& pose = local[i];
            const float weight = poses[i].Weight;
            blended.Position += pose.Position * weight;
            blended.Scale += pose.Scale * weight;
            // The signs of equivalent FBX quaternions may differ by clip or key.
            const float signWeight = pose.Rotation.Dot(local[reference].Rotation) < 0.0f ? -weight : weight;
            blended.Rotation.x += pose.Rotation.x * signWeight;
            blended.Rotation.y += pose.Rotation.y * signWeight;
            blended.Rotation.z += pose.Rotation.z * signWeight;
            blended.Rotation.w += pose.Rotation.w * signWeight;
        }
        if (blended.Rotation.LengthSquared() <= 1e-8f) blended.Rotation = local[reference].Rotation;
        else blended.Rotation.Normalize();
        if (entry < 1.0f) blended = BlendLocalPose(m_CurrentLocalPose[n], blended, entry);
        m_LocomotionDisplayedLocalPose[n] = blended;
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        if (supportEnabled) m_LocomotionBlendLocalPose[n] = blended;
#endif
        const Matrix global = ComposeLocalPose(blended) *
            (node.Parent >= 0 ? m_LocomotionBlendGlobals[node.Parent] : Matrix::Identity);
        m_LocomotionBlendGlobals[n] = global;
        const auto bone = m_BoneIndexMap.find(node.Name);
        if (bone != m_BoneIndexMap.end())
        {
            const int index = bone->second;
            m_LocomotionBlendBones[index] = MakeSkinningMatrix(m_Bones[index].OffsetMatrix, global);
        }
    }
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    if (supportEnabled) ApplyBlendSpaceSupport(support, false);
    m_LocomotionBlendLocalPose.clear();
#endif
    m_LocomotionBlendGlobals.clear();
    return &m_LocomotionBlendBones;
}

#if defined(CODEX_LEGACY_FOOT_IK_QA)
void CpuSkinnedMesh::ResetBlendSpaceSupport()
{
    m_LocomotionBlendSupportReady = false;
    m_LocomotionBlendFeet = {};
}

void CpuSkinnedMesh::UpdateBlendSpaceLeg(int node)
{
    const auto& info = m_Nodes[node];
    const Matrix global = ComposeLocalPose(m_LocomotionBlendLocalPose[node]) *
        (info.Parent >= 0 ? m_LocomotionBlendGlobals[info.Parent] : Matrix::Identity);
    m_LocomotionBlendGlobals[node] = global;
    const auto bone = m_BoneIndexMap.find(info.Name);
    if (bone != m_BoneIndexMap.end())
        m_LocomotionBlendBones[bone->second] = MakeSkinningMatrix(m_Bones[bone->second].OffsetMatrix, global);
    for (int child : info.Children) UpdateBlendSpaceLeg(child);
}

bool CpuSkinnedMesh::ApplyBlendSpaceSupport(const std::array<float, 2>& confidence, bool baseEndpoint)
{
    const auto& cfg = m_FootGround;
    const Matrix& world = cfg.ModelToWorld;
    const Vector3 root = world.Translation();
    Vector3 forward = Vector3::TransformNormal(Vector3::UnitZ, world);
    const float scale = forward.Length();
    if (!std::isfinite(scale) || scale < 1e-5f || !ResolveDirectionalFootJoints())
    {
        ResetBlendSpaceSupport();
        return false;
    }
    forward /= scale;
    Vector3 travel = m_LocomotionBlendSupportReady ? root - m_LocomotionBlendLastRoot : Vector3::Zero;
    if (travel.LengthSquared() > 2.25f || m_PoseEvaluationDeltaSec > .1f)
    {
        ResetBlendSpaceSupport();
        travel = Vector3::Zero;
    }
    const bool pivot = m_LocomotionBlendSupportReady && forward.Dot(m_LocomotionBlendLastForward) < .85f;
    m_LocomotionBlendLastRoot = root;
    m_LocomotionBlendLastForward = forward;
    m_LocomotionBlendSupportReady = true;
    travel.y = 0.0f;

    const Matrix inverse = world.Invert();
    Vector3 up = Vector3::TransformNormal(Vector3::UnitY, inverse);
    up.Normalize();
    const auto smooth = [](float u) { return AnimationDeadBlend::Weight(u, 1.0f); };
    const auto model = [&](int node) {
        return baseEndpoint ? m_NodeModelTransforms[node] : m_LocomotionBlendGlobals[node] * m_GlobalInverseTransform;
    };
    float forwardWeight = 0.0f, forwardRunWeight = 0.0f;
    for (std::size_t i = 0; i < m_LocomotionBlendWeights.Count; ++i)
    {
        const auto& sample = m_LocomotionBlendWeights.Samples[i];
        const std::string_view name = sample.Clip;
        if (name == "Walk" || name == "Run") forwardWeight += sample.Weight;
        if (name == "Run") forwardRunWeight += sample.Weight;
    }
    // The forward slow-speed mixture already carries much of the root travel.
    // Keep its correction small so the planted shoe has less to give back.
    const float quietForward = smooth((forwardWeight - .70f) / .25f) * (1.0f - smooth((forwardRunWeight - .33f) / .40f));
    const float anchorLimit = std::lerp(.45f, .16f, quietForward);
    const float releaseLimit = std::lerp(.49f, .19f, quietForward);
    bool corrected = false;
    for (int side = 0; side < 2; ++side)
    {
        auto& foot = m_LocomotionBlendFeet[side];
        const Vector3 previousRaw = foot.RawSole;
        const Vector3 previousDisplay = foot.LastSole;
        const float previousGap = foot.LastGap;
        const bool previousSample = foot.Seen;
        Vector3 previousOffset = previousDisplay - previousRaw;
        previousOffset.y = 0.0f;
        const bool releasing = foot.Seen && previousOffset.LengthSquared() > 1e-6f;
        // A dormant swing foot doesn't require vertex sampling or a terrain ray.
        if (!foot.Anchored && !releasing && confidence[side] <= .04f)
        {
            foot.Seen = false;
            continue;
        }
        Vector3 sole;
        if (!SampleFootSoleModelPoint(side, up, sole, baseEndpoint ? nullptr : &m_LocomotionBlendBones))
        {
            foot = {};
            continue;
        }
        foot.RawSole = Vector3::Transform(sole, world);
        Vector3 ground, normal;
        if (!cfg.Probe(foot.RawSole, ground, normal) || normal.y < .94f || !std::isfinite(ground.y))
        {
            foot = {};
            continue;
        }
        const float gap = foot.RawSole.y - ground.y;
        if (gap < -.32f || gap > .42f)
        {
            foot = {};
            continue;
        }

        const float onFloor = (1.0f - smooth((gap - .04f) / .15f)) *
            (1.0f - smooth((-gap - .14f) / .16f));
        const float demand = smooth((confidence[side] - .04f) / .48f);
        if (gap <= .19f && demand > .05f && (!foot.Anchored || pivot) && (travel.LengthSquared() > 1e-5f || foot.Anchored))
        {
            // Reuse the last actual point through a gait change/quick pivot,
            // but let a newly landed shoe acquire contact at its own position.
            foot.Anchor = foot.Seen && (foot.LastConfidence > .10f || pivot) ? foot.LastSole : foot.RawSole;
            foot.Anchored = true;
        }
        foot.Seen = true;
        foot.LastConfidence = confidence[side];
        foot.LastGap = gap;
        foot.LastSole = foot.RawSole;
        if (!foot.Anchored && !releasing) continue;

        const float rate = demand > foot.Gain ? 28.0f : 17.0f;
        const float step = m_PoseEvaluationDeltaSec * rate;
        foot.Gain += std::clamp(demand - foot.Gain, -step, step);
        if (foot.Gain <= 0.0f || gap > .19f) foot.Anchored = false;
        if (!foot.Anchored && !releasing) continue;
        Vector3 anchorGround, anchorNormal;
        if (foot.Anchored && (!cfg.Probe(foot.Anchor, anchorGround, anchorNormal) || anchorNormal.y < .94f ||
            std::abs(anchorGround.y - ground.y) > .055f))
        {
            foot.Anchored = false;
            foot.Gain = 0.0f;
            continue;
        }

        const auto [upper, lower, ankle] = m_DirectionalFootJoints[side];
        const std::array joints{model(upper), model(lower), model(ankle)};
        const Vector3 anklePosition = joints[2].Translation();
        const float leg = Vector3::Distance(joints[0].Translation(), joints[1].Translation()) +
            Vector3::Distance(joints[1].Translation(), anklePosition);
        Vector3 offset = foot.Anchored ? foot.Anchor - foot.RawSole : Vector3::Zero;
        offset.y = 0.0f;
        const float length = offset.Length() / scale;
        if (leg < 1e-5f) continue;
        if (length > 1e-4f)
        {
            const float reach = 1.0f - smooth((length / leg - .59f) / .48f);
            offset *= foot.Gain * onFloor * reach * (std::min)(1.0f, leg * anchorLimit / length);
        }
        if (previousSample)
        {
            // When a release gives back a large correction, leave the extra
            // travel for the lift. The grounded shoe cannot catch up faster
            // than the current uncorrected step plus a small frame allowance.
            Vector3 rawStep = foot.RawSole - previousRaw;
            rawStep.y = 0.0f;
            Vector3 plannedStep = rawStep + offset - previousOffset;
            const float lift = smooth(((std::max)(gap, previousGap) - .14f) / .20f);
            const float minimum = std::lerp(2.6f, .65f, quietForward);
            const float maximum = (std::max)(rawStep.Length(), m_PoseEvaluationDeltaSec * minimum) +
                m_PoseEvaluationDeltaSec * (.25f + 22.0f * lift);
            const float movement = plannedStep.Length();
            if (movement > maximum) offset += plannedStep * (maximum / movement - 1.0f);
            const float maxOffset = leg * releaseLimit * scale;
            const float actualOffset = offset.Length();
            if (actualOffset > maxOffset) offset *= maxOffset / actualOffset;
        }
        if (offset.LengthSquared() < 1e-8f) continue;
        Vector3 targetSole = foot.RawSole + offset;
        if (cfg.ConstrainFoot) targetSole = cfg.ConstrainFoot(targetSole);
        Vector3 targetGround, targetNormal;
        if (!cfg.Probe(targetSole, targetGround, targetNormal) || targetNormal.y < .94f ||
            std::abs(targetGround.y - ground.y) > .055f) continue;
        offset = targetSole - foot.RawSole;
        offset.y = 0.0f;
        const Vector3 target = anklePosition + Vector3::TransformNormal(offset, inverse);

        const auto& locals = baseEndpoint ? m_CurrentLocalPose : m_LocomotionBlendLocalPose;
        std::array poses{locals[upper], locals[lower], locals[ankle]};
        const int parent = m_Nodes[upper].Parent;
        if (!SolvePlantedLeg(poses, joints, parent >= 0 ? model(parent) : m_GlobalInverseTransform,
            model(m_DirectionalFootJoints[1 - side][0]).Translation(), target, up)) continue;

        if (baseEndpoint && !corrected)
        {
            // Seed only when the exact original endpoint actually needs IK.
            m_LocomotionBlendLocalPose = m_CurrentLocalPose;
            const Matrix inverseModel = m_GlobalInverseTransform.Invert();
            m_LocomotionBlendGlobals.resize(m_Nodes.size());
            for (std::size_t i = 0; i < m_Nodes.size(); ++i)
                m_LocomotionBlendGlobals[i] = m_NodeModelTransforms[i] * inverseModel;
            m_LocomotionBlendBones.resize(m_Bones.size());
            for (std::size_t i = 0; i < m_Bones.size(); ++i) m_LocomotionBlendBones[i] = m_Bones[i].FinalMatrix;
        }
        m_LocomotionBlendLocalPose[upper] = poses[0];
        m_LocomotionBlendLocalPose[lower] = poses[1];
        m_LocomotionBlendLocalPose[ankle] = poses[2];
        UpdateBlendSpaceLeg(upper);
        // The IK holds the shoe's authored orientation, so its sole follows
        // the solved ankle translation while retaining the heel/toe roll.
        const Vector3 moved = (m_LocomotionBlendGlobals[ankle] * m_GlobalInverseTransform).Translation() - anklePosition;
        foot.LastSole += Vector3::TransformNormal(moved, world);
        corrected = true;
    }
    return corrected;
}
#endif
