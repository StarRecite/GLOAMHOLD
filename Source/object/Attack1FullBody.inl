Player::Attack1LegDebug Player::GetAttack1LegDebug() const
{
    Attack1LegDebug out;
    if(!UsesAttack1FullBody() || (m_AttackAnimationPreviewEnabled?m_AttackAnimationPreviewStep:m_AttackStep)!=1) return out;
    const Matrix world=GetAttackPoseWorld()*Matrix::CreateTranslation(m_AttackPreviewVisualOffset);
    auto point=[&](const char* name,Vector3& value) {Matrix m;if(!m_AnimatedMesh.GetBoneModelTransform(name,m))return false;value=Vector3::Transform(m.Translation(),world);return true;};
    if(!point("mixamorig:Hips",out.Pelvis)) return out;
    const char* names[2][3]={{"mixamorig:LeftUpLeg","mixamorig:LeftLeg","mixamorig:LeftFoot"},{"mixamorig:RightUpLeg","mixamorig:RightLeg","mixamorig:RightFoot"}};
    for(int side=0;side<2;++side)
    {
        if(!point(names[side][0],out.Hip[side]) || !point(names[side][1],out.Knee[side]) || !point(names[side][2],out.Ankle[side])) return out;
        out.Contact[side]=Vector3::Transform(m_AnimatedMesh.GetAttack1Contact(side),world);
        out.Supporting[side]=m_AnimatedMesh.IsAttack1Supporting(side);
        Vector3 a=out.Hip[side]-out.Knee[side],b=out.Ankle[side]-out.Knee[side];a.Normalize();b.Normalize();
        out.Flex[side]=180-DirectX::XMConvertToDegrees(std::acos(std::clamp(a.Dot(b),-1.0f,1.0f)));
    }
    out.ForwardSeparation=(out.Ankle[1]-out.Ankle[0]).Dot(m_AttackAnimationPreviewEnabled?GetForwardXZ():m_AttackDirection);
    out.RightStride=m_AnimatedMesh.GetAttack1StrideModelUnits()*m_Scale.x;
    out.ActorTravel=m_AttackAnimationPreviewEnabled?m_AttackPreviewVisualOffset.Dot(GetForwardXZ()):
        (m_Position-m_AttackPoseOrigin.Translation()).Dot(m_AttackDirection);
    out.Valid=true;return out;
}

bool Player::UsesAttack1FullBody() const
{
    return m_UseAnimatedMesh && m_LoadedPlayerModel==0 &&
        !PlayerAnimationProfile::IsOriginalMotionSource(m_AnimatedMesh.GetClipSourcePath("Attack01")) &&
        !m_AnimatedMesh.ClipHasBakedAttackPose("Attack01") && GameTuning::Animation().Attack1FullBodyEnabled>=0.5f;
}

Matrix Player::GetAttackPoseWorld() const
{
    const auto& model=GameTuning::Player();
    return Matrix::CreateScale(m_Scale)*Matrix::CreateFromYawPitchRoll(
        DirectX::XMConvertToRadians(model.AnimatedModelYawOffsetDeg),
        DirectX::XMConvertToRadians(model.AnimatedModelPitchOffsetDeg),
        DirectX::XMConvertToRadians(model.AnimatedModelRollOffsetDeg))*
        Matrix::CreateRotationY(m_Rotation.y)*Matrix::CreateTranslation(m_Position);
}

void Player::UpdateAttack1BodyPose(bool preview)
{
    CpuSkinnedMesh::Attack1BodyPose pose;
    m_AttackBodyTwist=0;
    m_AttackPreviewVisualOffset=Vector3::Zero;
    if(!UsesAttack1FullBody() || m_AnimatedMesh.IsCompactWallAttack() || (preview?m_AttackAnimationPreviewStep:m_AttackStep)!=1)
    { m_AnimatedMesh.SetAttack1BodyPose(pose);return; }
    const auto& a=GameTuning::Action();const auto& anim=GameTuning::Animation();
    const float active=(std::max)(GetAttackActiveSec(1),0.01f);
    const float raise=GetAttackStartupSeconds(1,preview ? m_AttackAnimationPreviewCharged : m_AttackUsesChargeInput);
    float held=m_CurrentChargeTimeSec,releaseWeight=m_Attack1ReleaseDrawback;
    float phaseSeconds=m_ActionPhaseElapsedSec,travel=GetAttackMoveDistance(1)+m_AttackAssistDistance;
    if(preview)
    {
        const float startup=m_AttackAnimationPreviewCharged ? GetChargePreviewStartupSeconds(m_AttackAnimationPreviewReleaseSec) : raise;
        const float t=m_AttackAnimationPreviewElapsedSec;
        pose.Phase=t<startup?0:t<startup+active?1:2;
        phaseSeconds=t-(pose.Phase==0?0:pose.Phase==1?startup:startup+active);
        held=m_AttackAnimationPreviewCharged?(std::min)(t,m_AttackAnimationPreviewReleaseSec):0;
        releaseWeight=m_AttackAnimationPreviewCharged?CalculateChargeDrawback(m_AttackAnimationPreviewReleaseSec):0;
        const float power=m_AttackAnimationPreviewCharged?std::clamp((m_AttackAnimationPreviewReleaseSec-a.Attack1ChargeThresholdSec)/
            (std::max)(a.Attack1ChargeSec-a.Attack1ChargeThresholdSec,0.001f),0.0f,1.0f):0;
        travel=a.AttackMoveDistance*(1+(a.ChargedMoveMultiplier-1)*power);
    }
    else pose.Phase=m_ActionState==PlayerActionState::Attack1Anticipation?0:m_ActionState==PlayerActionState::Attack1Active?1:2;
    pose.Enabled=true;
    pose.SolveFootPlacement=false;
    pose.Raise=pose.Phase==0?std::clamp(phaseSeconds/raise,0.0f,1.0f):1;
    pose.Swing=pose.Phase==0?0:pose.Phase==1?std::clamp(phaseSeconds/active,0.0f,1.0f):1;
    pose.Recovery=0;
    if(pose.Phase==2){
        if(preview){
            const bool full=m_AttackAnimationPreviewCharged && GetChargePreviewStartupSeconds(m_AttackAnimationPreviewReleaseSec)>=a.Attack1ChargeSec-.0001f;
            const auto map=GetRecoveryTimeMap(1,m_AttackAnimationPreviewCharged,full?3:0);
            const float duration=(std::max)(.001f,GetRawAttackRecoverySec(1)*static_cast<float>(map.Length()));
            pose.Recovery=static_cast<float>(map.SourceAtFloatNormalized(phaseSeconds/duration));
        }else pose.Recovery=RecoverySourceRate(1,phaseSeconds);
    }
    const float released=anim.Attack1ChargeTwistDeg*releaseWeight;
    const float reverse=anim.Attack1ReleaseTwistDeg*(0.6f+0.4f*releaseWeight);
    auto twist=[&](float finish) {
        if(pose.Phase==0) return anim.Attack1ChargeTwistDeg*CalculateChargeDrawback(held);
        if(pose.Phase==2) return -reverse*(1-Smooth01(pose.Recovery/0.70f));
        return released+(-reverse-released)*Smooth01(pose.Swing/finish);
    };
    const float releaseRate=std::clamp(anim.Attack1TwistReleaseRate,0.25f,0.85f);
    pose.ChestDegrees=twist(releaseRate);
    pose.HipDegrees=twist((std::max)(0.15f,releaseRate-0.08f));
    m_AttackBodyTwist=pose.ChestDegrees;
    pose.StepStart=std::clamp(anim.Attack1StepStartRate,0.0f,0.25f);
    pose.StepPlant=std::clamp(anim.Attack1StepPlantRate,pose.StepStart+0.10f,0.85f);
    const auto& model=GameTuning::Player();
    const Matrix inverseAxis=Matrix::CreateFromYawPitchRoll(
        DirectX::XMConvertToRadians(model.AnimatedModelYawOffsetDeg),
        DirectX::XMConvertToRadians(model.AnimatedModelPitchOffsetDeg),
        DirectX::XMConvertToRadians(model.AnimatedModelRollOffsetDeg)).Invert();
    pose.Up=Vector3::TransformNormal(Vector3::UnitY,inverseAxis);
    if(preview)
        m_AttackPreviewVisualOffset=GetForwardXZ()*(travel*Smooth01(
            std::clamp((pose.Swing-pose.StepStart)/(pose.StepPlant-pose.StepStart),0.f,1.f)));
    m_AnimatedMesh.SetAttack1BodyPose(pose);
}
