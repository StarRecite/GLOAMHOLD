bool CpuSkinnedMesh::BeginWalkAttackContact(const Matrix& world,float phase,
    float leftContact,float rightContact,float startupSeconds,int supportOverride,float stepLift,
    const std::function<bool(const Vector3&,Vector3&,Vector3&)>& groundProbe)
{
    m_WalkAttackContact = {};
    // QA can compare the exact same executable and animation data with the
    // previous transition without changing any saved tuning or FBX.
    char disabled[2]{};
    if(GetEnvironmentVariableA("GLOAMHOLD_WALK_ATTACK_CONTACT_OFF",disabled,sizeof(disabled))==1 &&
       disabled[0]=='1')return false;
    if(m_CurrentClipName!="Walk" || m_Nodes.empty() || m_CurrentLocalPose.size()!=m_Nodes.size() ||
       !ResolveDirectionalFootJoints() || !std::isfinite(phase))return false;
    const auto elapsed=[](float time,float contact){
        float result=std::fmod(time-contact+1.f,1.f);
        return result<0.f?result+1.f:result;
    };
    const float leftAge=elapsed(phase,leftContact),rightAge=elapsed(phase,rightContact);
    m_WalkAttackContact.Support=supportOverride>=0 && supportOverride<=1 ? supportOverride : leftAge<=rightAge?0:1;
    m_WalkAttackContact.Duration=std::clamp(startupSeconds*.9f,.10f,.25f);
    m_WalkAttackContact.StepLift=std::clamp(stepLift,0.f,.40f);
    m_WalkAttackContact.ModelToWorld=world;
    for(int side=0;side<2;++side){
        const int foot=m_DirectionalFootJoints[side][2];
        Matrix displayed;
        m_WalkAttackContact.Valid[side]=GetRenderedBoneModelTransform(m_Nodes[foot].Name,displayed);
        if(m_WalkAttackContact.Valid[side])
            m_WalkAttackContact.WorldAnkle[side]=Vector3::Transform(displayed.Translation(),world);
        m_WalkAttackContact.Valid[side]&=std::isfinite(m_WalkAttackContact.WorldAnkle[side].LengthSquared());
    }
    m_WalkAttackContact.Active=m_WalkAttackContact.Valid[0]&&m_WalkAttackContact.Valid[1];
    if(m_WalkAttackContact.Active && groundProbe){
        Vector3 modelUp=Vector3::TransformNormal(Vector3::UnitY,world.Invert());
        float gap[2]{FLT_MAX,FLT_MAX};
        if(modelUp.LengthSquared()>1e-8f){
            for(int side=0;side<2;++side){
                Vector3 sole;
                if(!GetFootSoleModelPoint(side,modelUp,sole))continue;
                const Vector3 worldSole=Vector3::Transform(sole,world);
                Vector3 ground,normal;
                if(groundProbe(worldSole,ground,normal) && normal.y>=.98f &&
                   std::isfinite(ground.y) && std::isfinite(worldSole.y))
                    gap[side]=worldSole.y-ground.y;
            }
        }
        const int support=m_WalkAttackContact.Support,other=1-support;
        // The authored contact phase wins when both shoes are near the flat
        // floor. If its shoe is visibly airborne, use the grounded one.
        if(supportOverride<0 && gap[support]>.18f && gap[other]>=-.10f && gap[other]<=.18f)
            m_WalkAttackContact.Support=other;
        const float selected=gap[m_WalkAttackContact.Support];
        if(selected>=-.10f && selected<=.35f)
            m_WalkAttackContact.GroundCorrection=std::clamp(-selected,-.20f,.20f);
        else if(gap[0]>.35f && gap[1]>.35f)
            m_WalkAttackContact.Active=false;
    }
    return m_WalkAttackContact.Active;
}

void CpuSkinnedMesh::ApplyWalkAttackContact(const AnimationClip* clip)
{
    if(!m_WalkAttackContact.Active)return;
    if(!clip || clip->Name!="Attack01" || !ResolveDirectionalFootJoints()){
        m_WalkAttackContact.Active=false;return;
    }
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    // The archived terrain/foot layers own the legs in QA builds.
    return;
#else
    const Matrix world=m_WalkAttackContact.ModelToWorld,inverse=world.Invert();
    Vector3 up=Vector3::TransformNormal(Vector3::UnitY,inverse);
    if(!std::isfinite(up.LengthSquared()) || up.LengthSquared()<1e-8f){m_WalkAttackContact.Active=false;return;}
    up.Normalize();
    m_WalkAttackContact.Elapsed+=(std::max)(0.f,m_PoseEvaluationDeltaSec);
    const float u=std::clamp(m_WalkAttackContact.Elapsed/m_WalkAttackContact.Duration,0.f,1.f);
    if(u>=1.f){m_WalkAttackContact.Active=false;return;}
    const auto smooth=[](float x){x=std::clamp(x,0.f,1.f);return x*x*(3.f-2.f*x);};
    const auto quintic=[](float x){x=std::clamp(x,0.f,1.f);return x*x*x*(10.f+x*(-15.f+6.f*x));};
    const float release=quintic((u-.35f)/.55f);
    bool corrected=false;
    m_WalkAttackContact.Adjusted[0]=m_WalkAttackContact.Adjusted[1]=false;
    for(int side=0;side<2;++side){
        if(!m_WalkAttackContact.Valid[side])continue;
        const auto [upper,lower,foot]=m_DirectionalFootJoints[side];
        const Vector3 ankle=GetNodeModelPosition(foot);
        Vector3 anchor=m_WalkAttackContact.WorldAnkle[side];
        if(side==m_WalkAttackContact.Support)
            anchor.y+=m_WalkAttackContact.GroundCorrection*smooth(u/.25f);
        const Vector3 source=Vector3::Transform(anchor,inverse);
        const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower);
        const float leg=Vector3::Distance(hip,knee)+Vector3::Distance(knee,ankle);
        if(leg<1e-5f){
            m_WalkAttackContact.Valid[side]=false;continue;
        }
        Vector3 target;
        if(side==m_WalkAttackContact.Support){
            // Hold the supporting ankle at its displayed world contact during
            // startup. Release before the authored attack owns the leg.
            const float reachFade=1.f-smooth((Vector3::Distance(hip,source)/leg-.88f)/.11f);
            target=Vector3::Lerp(ankle,source,(1.f-release)*reachFade);
        }else{
            // The other shoe travels through the air, instead of being
            // translated along the floor by the ordinary pose crossfade.
            target=Vector3::Lerp(source,ankle,quintic(u));
            const float arc=u*u*u*(1.f-u)*(1.f-u)*(1.f-u)*64.f;
            target+=Vector3::TransformNormal(Vector3(0,m_WalkAttackContact.StepLift*arc,0),inverse);
            const float reachFade=1.f-smooth((Vector3::Distance(hip,target)/leg-.75f)/.20f);
            target=Vector3::Lerp(ankle,target,reachFade);
        }
        if(Vector3::Distance(target,ankle)<1e-4f)continue;
        const int parent=m_Nodes[upper].Parent;
        std::array poses{m_CurrentLocalPose[upper],m_CurrentLocalPose[lower],m_CurrentLocalPose[foot]};
        const std::array models{m_NodeModelTransforms[upper],m_NodeModelTransforms[lower],m_NodeModelTransforms[foot]};
        const Vector3 otherHip=GetNodeModelPosition(m_DirectionalFootJoints[1-side][0]);
        if(!SolvePlantedLeg(poses,models,parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform,
            otherHip,target,up))continue;
        for(int joint=0;joint<3;++joint){
            m_WalkAttackOverrideNode[m_WalkAttackOverrideCount]=m_DirectionalFootJoints[side][joint];
            m_WalkAttackOverridePose[m_WalkAttackOverrideCount]=poses[joint];
            ++m_WalkAttackOverrideCount;
        }
        m_WalkAttackContact.Adjusted[side]=true;
        corrected=true;
    }
    if(corrected){
        UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
        // A single rigid-chain solve can leave a few centimetres of error
        // when the gait blend and attack use different knee planes. Refine
        // the supporting chain once without resampling either clip.
        const int side=m_WalkAttackContact.Support;
        if(m_WalkAttackContact.Adjusted[side]){
            const auto [upper,lower,foot]=m_DirectionalFootJoints[side];
            Vector3 anchor=m_WalkAttackContact.WorldAnkle[side];
            anchor.y+=m_WalkAttackContact.GroundCorrection*smooth(u/.25f);
            const Vector3 source=Vector3::Transform(anchor,inverse);
            const Vector3 ankle=GetNodeModelPosition(foot),hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower);
            const float leg=Vector3::Distance(hip,knee)+Vector3::Distance(knee,ankle);
            if(leg>1e-5f){
                const float reachFade=1.f-smooth((Vector3::Distance(hip,source)/leg-.88f)/.11f);
                const Vector3 target=Vector3::Lerp(ankle,source,(1.f-release)*reachFade);
                if(Vector3::Distance(Vector3::Transform(target,world),Vector3::Transform(ankle,world))>.02f){
                    const int parent=m_Nodes[upper].Parent;
                    std::array poses{m_CurrentLocalPose[upper],m_CurrentLocalPose[lower],m_CurrentLocalPose[foot]};
                    const std::array models{m_NodeModelTransforms[upper],m_NodeModelTransforms[lower],m_NodeModelTransforms[foot]};
                    const Vector3 otherHip=GetNodeModelPosition(m_DirectionalFootJoints[1-side][0]);
                    if(SolvePlantedLeg(poses,models,parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform,
                        otherHip,target,up)){
                        for(int joint=0;joint<3;++joint)
                            for(int slot=0;slot<m_WalkAttackOverrideCount;++slot)
                                if(m_WalkAttackOverrideNode[slot]==m_DirectionalFootJoints[side][joint])
                                    m_WalkAttackOverridePose[slot]=poses[joint];
                        UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
                    }
                }
            }
        }
    }
#endif
}
