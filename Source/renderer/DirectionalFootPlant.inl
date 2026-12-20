bool CpuSkinnedMesh::IsDirectionalFootPlantAdjusted(int side) const
{
    return side >= 0 && side < 2 && m_DirectionalFeet[side].Adjusted;
}

bool CpuSkinnedMesh::GetDirectionalFootPlant(int side, Vector3& rawAnkle, Vector3& anchor) const
{
    if (!IsDirectionalFootPlantAdjusted(side)) return false;
    rawAnkle = m_DirectionalFeet[side].RawAnkle;
    anchor = m_DirectionalFeet[side].Anchor;
    return true;
}

bool CpuSkinnedMesh::ResolveDirectionalFootJoints()
{
    if (m_DirectionalJointsReady) return true;
    constexpr const char* names[2][3] = {
        {"mixamorig:LeftUpLeg", "mixamorig:LeftLeg", "mixamorig:LeftFoot"},
        {"mixamorig:RightUpLeg", "mixamorig:RightLeg", "mixamorig:RightFoot"}
    };
    for (int side = 0; side < 2; ++side)
    {
        auto& joints = m_DirectionalFootJoints[side];
        joints.fill(-1);
        for (int n = 0; n < static_cast<int>(m_Nodes.size()); ++n)
            for (int joint = 0; joint < 3; ++joint)
                if (m_Nodes[n].Name == names[side][joint]) joints[joint] = n;
        if (joints[0] < 0 || joints[1] < 0 || joints[2] < 0 ||
            m_Nodes[joints[1]].Parent != joints[0] || m_Nodes[joints[2]].Parent != joints[1])
            return false;
    }
    m_DirectionalJointsReady = true;
    return true;
}

bool CpuSkinnedMesh::SolvePlantedLeg(std::array<LocalBonePose, 3>& poses, const std::array<Matrix, 3>& joints,
    const Matrix& parent, const Vector3& otherHip, Vector3 target, const Vector3& up) const
{
    const Vector3 hip = joints[0].Translation(), knee = joints[1].Translation(), ankle = joints[2].Translation();
    const float a = Vector3::Distance(hip, knee), b = Vector3::Distance(knee, ankle);
    if (a < 1e-5f || b < 1e-5f) return false;
    const float leg = a + b;
    // Keep the current anatomical half-plane and rigid leg lengths, even on sharp turns.
    Vector3 outward = hip - otherHip;
    outward -= up * outward.Dot(up);
    if (outward.LengthSquared() < 1e-8f) return false;
    outward.Normalize();
    const Vector3 hipCenter = (hip + otherHip) * .5f;
    const float minSide = (std::min)((ankle - hipCenter).Dot(outward), leg * .035f);
    target += outward * (std::max)(0.0f, minSide - (target - hipCenter).Dot(outward));
    if (Vector3::DistanceSquared(target, ankle) < 1e-7f) return false;

    Vector3 axis = target - hip;
    const float vertical = axis.Dot(up);
    Vector3 horizontal = axis - up * vertical;
    const float maxReach = leg * .99999f;
    const float maxHorizontal = std::sqrt((std::max)(0.0f, maxReach * maxReach - vertical * vertical));
    const float lengthHorizontal = horizontal.Length();
    if (lengthHorizontal > maxHorizontal && lengthHorizontal > 1e-5f) horizontal *= maxHorizontal / lengthHorizontal;
    axis = horizontal + up * vertical;
    const float distance = axis.Length();
    if (distance <= std::abs(a - b) + 1e-5f || distance > maxReach + .0001f) return false;
    axis /= distance;
    Vector3 pole = knee - hip - axis * (knee - hip).Dot(axis);
    if (pole.LengthSquared() < 1e-8f) return false;
    pole.Normalize();
    const float along = (a * a - b * b + distance * distance) / (2.0f * distance);
    const Vector3 kneeTarget = hip + axis * along + pole * std::sqrt((std::max)(0.0f, a * a - along * along));

    const auto align = [](LocalBonePose& pose, const Matrix& model, Vector3 from, Vector3 to) {
        const Matrix inverse = model.Invert();
        from = Vector3::TransformNormal(from, inverse);
        to = Vector3::TransformNormal(to, inverse);
        if (from.LengthSquared() < 1e-8f || to.LengthSquared() < 1e-8f) return;
        from.Normalize(); to.Normalize();
        Vector3 rotationAxis = from.Cross(to);
        if (rotationAxis.LengthSquared() < 1e-10f) return;
        rotationAxis.Normalize();
        const float angle = std::acos(std::clamp(from.Dot(to), -1.0f, 1.0f));
        pose.Rotation = Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(rotationAxis, angle) *
            Matrix::CreateFromQuaternion(pose.Rotation));
        pose.Rotation.Normalize();
    };
    auto& upper = poses[0];
    auto& lower = poses[1];
    auto& shoe = poses[2];
    align(upper, joints[0], knee - hip, kneeTarget - hip);
    const Matrix upperModel = ComposeLocalPose(upper) * parent;
    Matrix lowerModel = ComposeLocalPose(lower) * upperModel;
    const Vector3 newKnee = lowerModel.Translation();
    const Vector3 newAnkle = (ComposeLocalPose(shoe) * lowerModel).Translation();
    align(lower, lowerModel, newAnkle - newKnee, hip + axis * distance - newKnee);
    lowerModel = ComposeLocalPose(lower) * upperModel;
    Quaternion authoredShoe, lowerRotation;
    Vector3 scale, translation;
    Matrix shoeModel = joints[2];
    if (!shoeModel.Decompose(scale, authoredShoe, translation) ||
        !lowerModel.Decompose(scale, lowerRotation, translation)) return false;
    shoe.Rotation = Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(authoredShoe) *
        Matrix::CreateFromQuaternion(lowerRotation).Transpose());
    shoe.Rotation.Normalize();
    return true;
}

void CpuSkinnedMesh::ApplyDirectionalFootPlant(const AnimationClip* clip)
{
    const auto& cfg = m_FootGround;
    const int gait = cfg.DirectionalGait && clip && clip->DurationTicks > 0.0 && cfg.Probe &&
        !(m_IsBlending && m_CrossFadeMethod == 0) ?
        (clip->Name == "Walk" ? 1 : clip->Name == "Run" ? 2 : 0) : 0;
    const Matrix& world = cfg.ModelToWorld;
    const Vector3 root = world.Translation();
    if (gait != m_DirectionalGait || (gait && Vector3::DistanceSquared(root, m_DirectionalLastRoot) > 2.25f))
        m_DirectionalFeet = {};
    m_DirectionalGait = gait;
    if (!gait) return;
    m_DirectionalLastRoot = root;

    if (!ResolveDirectionalFootJoints()) return;

    const auto smooth = [](float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    };
    const bool turning = std::abs(cfg.GaitTurn) > (std::max)(.025f, m_PoseEvaluationDeltaSec * 1.4f);
    const bool newPivot = std::abs(cfg.GaitTurn) > .55f;
    const float cycle = static_cast<float>(m_CurrentTicks / clip->DurationTicks);
    const float duty = gait == 2 ? .36f : .54f;
    const auto supportWeight = [&](int side) {
        const float phase = LocomotionPhase::Wrap(cycle - cfg.GaitContacts[side]);
        return smooth((phase - .025f) / .085f) * smooth((duty - phase) / .11f);
    };
    // Most gait frames need only two ankle samples, no inverse or IK.
    if (!turning && !m_DirectionalFeet[0].Anchored && !m_DirectionalFeet[1].Anchored)
    {
        for (int side = 0; side < 2; ++side)
        {
            auto& state = m_DirectionalFeet[side];
            state.LastSupport = supportWeight(side);
            state.LastAnkle = Vector3::Transform(GetNodeModelPosition(m_DirectionalFootJoints[side][2]), world);
            state.Adjusted = false;
        }
        return;
    }
    const float worldScale = Vector3::TransformNormal(Vector3::UnitY, world).Length();
    if (!std::isfinite(worldScale) || worldScale < 1e-5f) return;
    const Matrix inverseWorld = world.Invert();
    Vector3 up = Vector3::TransformNormal(Vector3::UnitY, inverseWorld);
    up.Normalize();

    bool corrected = false;
    for (int side = 0; side < 2; ++side)
    {
        auto& state = m_DirectionalFeet[side];
        state.Adjusted = false;
        const auto [upper, lower, foot] = m_DirectionalFootJoints[side];
        const Vector3 ankle = GetNodeModelPosition(foot);
        state.RawAnkle = Vector3::Transform(ankle, world);
        const float support = supportWeight(side);
        if (support <= 0.0f) state.Anchored = false;
        if (turning && (!state.Anchored || newPivot) && state.LastSupport > .12f && support > .12f)
        {
            // A reversal after a reach-limited turn pivots at the shoe's
            // current contact, not the old point the shoe could not reach.
            state.Anchor = state.LastAnkle;
            state.Anchored = true;
        }
        state.LastSupport = support;
        if (!state.Anchored) continue;

        Vector3 hit, normal, anchorHit, anchorNormal;
        if (!cfg.Probe(state.RawAnkle, hit, normal) || !cfg.Probe(state.Anchor, anchorHit, anchorNormal) ||
            normal.y < .92f || anchorNormal.y < .92f || std::abs(hit.y - anchorHit.y) > .12f)
        {
            state.Anchored = false;
            continue;
        }

        const Vector3 hip = GetNodeModelPosition(upper), knee = GetNodeModelPosition(lower);
        const float a = Vector3::Distance(hip, knee), b = Vector3::Distance(knee, ankle);
        if (a < 1e-5f || b < 1e-5f) continue;
        Vector3 offset = state.Anchor - state.RawAnkle;
        offset.y = 0.0f;
        const float length = offset.Length() / worldScale;
        if (length < 1e-4f) continue;
        const float leg = a + b;
        const float reachFade = 1.0f - smooth((length / leg - .60f) / .50f);
        offset *= support * reachFade * (std::min)(1.0f, leg * .44f / length);
        if (offset.LengthSquared() < 1e-8f) continue;
        Vector3 worldTarget = state.RawAnkle + offset;
        if (cfg.ConstrainFoot) worldTarget = cfg.ConstrainFoot(worldTarget);
        worldTarget.y = state.RawAnkle.y;
        const Vector3 target = Vector3::Transform(worldTarget, inverseWorld);
        const Vector3 otherHip = GetNodeModelPosition(m_DirectionalFootJoints[1 - side][0]);
        const int parent = m_Nodes[upper].Parent;
        std::array poses{m_CurrentLocalPose[upper], m_CurrentLocalPose[lower], m_CurrentLocalPose[foot]};
        const std::array models{m_NodeModelTransforms[upper], m_NodeModelTransforms[lower], m_NodeModelTransforms[foot]};
        if (!SolvePlantedLeg(poses, models, parent >= 0 ? m_NodeModelTransforms[parent] : m_GlobalInverseTransform,
            otherHip, target, up)) continue;
        m_TerrainOverrides[upper] = poses[0];
        m_TerrainOverrides[lower] = poses[1];
        m_TerrainOverrides[foot] = poses[2];
        state.RawModelAnkle = ankle;
        state.RawModelKnee = knee;
        state.Adjusted = corrected = true;
    }
    if (corrected) UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
    for (int side = 0; side < 2; ++side)
        m_DirectionalFeet[side].LastAnkle = Vector3::Transform(GetNodeModelPosition(m_DirectionalFootJoints[side][2]), world);
}
