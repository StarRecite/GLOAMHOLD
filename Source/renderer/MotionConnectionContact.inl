bool CpuSkinnedMesh::BeginMotionConnection(const Matrix& world,
    const MotionConnection::Entry& entry,float sourceSeconds)
{
    m_MotionContact={};
    if(!MotionConnection::Valid(entry) || !entry.Value.ContactEnabled ||
       m_CurrentClipName!=entry.Source.From || !std::isfinite(sourceSeconds) ||
       m_CurrentLocalPose.size()!=m_Nodes.size() || !ResolveDirectionalFootJoints() ||
       !m_LastPoseDrawable || m_LastUsedBasePoseFallback)return false;
    auto& contact=m_MotionContact;
    contact.Settings=entry.Value;contact.Target=entry.Source.To;contact.ModelToWorld=world;
    bool grounded[2]{};
    float footSpeed[2]{(std::numeric_limits<float>::max)(),(std::numeric_limits<float>::max)()};
    const Vector3 modelUp=Vector3::TransformNormal(Vector3::UnitY,world.Invert());
    float soleY[2]{};
    for(int side=0;side<2;++side){
        const int foot=m_DirectionalFootJoints[side][2];
        Matrix rendered;
        contact.Valid[side]=GetRenderedBoneModelTransform(m_Nodes[foot].Name,rendered);
        if(contact.Valid[side]){
            contact.WorldAnkle[side]=Vector3::Transform(rendered.Translation(),world);
            contact.FootLocalRotation[side]=m_CurrentLocalPose[foot].Rotation;
            Matrix footWorld=rendered*world;
            Vector3 footScale,footPosition;
            if(!footWorld.Decompose(footScale,contact.FootWorldRotation[side],footPosition))
                contact.Valid[side]=false;
        }
        contact.Valid[side]&=std::isfinite(contact.WorldAnkle[side].LengthSquared());
        Vector3 sole;
        contact.SoleValid[side]=modelUp.LengthSquared()>1e-8f &&
            GetFootSoleModelPoint(side,modelUp,sole);
        if(contact.SoleValid[side]){
            contact.WorldContact[side]=Vector3::Transform(sole,world);
            soleY[side]=contact.WorldContact[side].y;
            contact.SoleOffset[side]=contact.WorldAnkle[side].y-soleY[side];
            Matrix rendered;
            if(GetRenderedBoneModelTransform(m_Nodes[foot].Name,rendered)){
                const Matrix footWorld=rendered*world;
                contact.LocalContact[side]=Vector3::Transform(contact.WorldContact[side],footWorld.Invert())+
                    Vector3(entry.Value.ContactLocal[side][0],entry.Value.ContactLocal[side][1],
                        entry.Value.ContactLocal[side][2]);
                contact.WorldContact[side]=Vector3::Transform(contact.LocalContact[side],footWorld);
            }
            else contact.SoleValid[side]=false;
        }
        if(m_PreviousLocalPose.size()==m_Nodes.size() && m_LastPoseDeltaSec>.0001f){
            Matrix previous=Matrix::Identity;
            for(int node=foot;node>=0;node=m_Nodes[node].Parent)
                previous*=ComposeLocalPose(m_PreviousLocalPose[node]);
            const Vector3 prior=Vector3::Transform((previous*m_GlobalInverseTransform).Translation(),world);
            footSpeed[side]=Vector3::Distance(prior,contact.WorldAnkle[side])/m_LastPoseDeltaSec;
        }
        grounded[side]=sourceSeconds>=entry.Value.ContactStart[side] &&
            sourceSeconds<=entry.Value.ContactEnd[side];
    }
    if(!contact.Valid[0] || !contact.Valid[1])return false;
    if(contact.SoleValid[0] && contact.SoleValid[1])
        contact.GroundY=(std::min)(soleY[0],soleY[1]);
    else if(contact.SoleValid[0] || contact.SoleValid[1])
        contact.GroundY=soleY[contact.SoleValid[0]?0:1];
    if(entry.Value.Support==2)contact.Support=-1;
    else if(entry.Value.Support>=0)contact.Support=entry.Value.Support;
    else if(grounded[0]!=grounded[1])contact.Support=grounded[0]?0:1;
    else if(grounded[0] && grounded[1]){
        if(std::isfinite(footSpeed[0]) && std::isfinite(footSpeed[1]) &&
           (std::min)(footSpeed[0],footSpeed[1])<2.f)
            contact.Support=footSpeed[0]<=footSpeed[1]?0:1;
        else if(contact.SoleValid[0] && contact.SoleValid[1])
            contact.Support=soleY[0]<=soleY[1]?0:1;
    }
    if(contact.Support>=0 && contact.SoleValid[contact.Support])
        contact.GroundY=soleY[contact.Support];
    else if(contact.Support>=0)contact.Support=-1;
    if(contact.Support>=0 && m_FootGround.Probe){
        Vector3 floor,normal;
        if(!m_FootGround.Probe(contact.WorldContact[contact.Support],floor,normal) ||
           !std::isfinite(normal.LengthSquared()) || normal.y<.95f)
            contact.Support=-1;
        else{
            normal.Normalize();contact.GroundNormal=normal;
            contact.GroundY=floor.y;
        }
    }
    // Height alone does not establish contact. With neither foot marked,
    // automatic mode leaves both feet free rather than locking an airborne shoe.
    contact.Active=true;
    m_MotionPelvisIndex=-1;
    for(int index=0;index<static_cast<int>(m_Nodes.size());++index)
        if(m_Nodes[index].Name.find("Hips")!=std::string::npos ||
           m_Nodes[index].Name.find("Pelvis")!=std::string::npos)
        {m_MotionPelvisIndex=index;break;}
    return true;
}

void CpuSkinnedMesh::SetMotionConnectionWorld(const Matrix& world)
{
    if(!m_MotionContact.Active)return;
    if(Vector3::DistanceSquared(m_MotionContact.ModelToWorld.Translation(),world.Translation())>2.25f)
    {m_MotionContact.Active=false;return;}
    m_MotionContact.ModelToWorld=world;
}

bool CpuSkinnedMesh::GetMotionConnectionAnchor(int side,Vector3& point)const
{
    if(!m_MotionContact.Active || side<0 || side>1 || !m_MotionContact.Valid[side])return false;
    point=m_MotionContact.SoleValid[side]?
        m_MotionContact.WorldContact[side]:m_MotionContact.WorldAnkle[side];return true;
}

bool CpuSkinnedMesh::GetMotionConnectionCurrentContact(int side,Vector3& point)
{
    if(!m_MotionContact.Active || side<0 || side>1 || !m_MotionContact.SoleValid[side])return false;
    const int foot=m_DirectionalFootJoints[side][2];
    point=Vector3::Transform(m_MotionContact.LocalContact[side],
        m_NodeModelTransforms[foot]*m_MotionContact.ModelToWorld);
    return std::isfinite(point.LengthSquared());
}

bool CpuSkinnedMesh::GetMotionConnectionLanding(Vector3& point)const
{
    if(!m_MotionContact.Active || !m_MotionContact.SwingLandingReady)return false;
    point=m_MotionContact.SwingLandingWorld;return true;
}

void CpuSkinnedMesh::ApplyMotionConnection(const AnimationClip* clip)
{
    auto& contact=m_MotionContact;
    if(!contact.Active)return;
    if(!clip || clip->Name!=contact.Target || !ResolveDirectionalFootJoints())
    {contact.Active=false;return;}
    contact.Elapsed+=(std::max)(0.f,m_PoseEvaluationDeltaSec);
    const auto& v=contact.Settings;
    const float end=(std::max)({v.BlendSeconds,v.ReleaseStart+v.ReleaseSeconds,v.StepEnd});
    if(contact.Elapsed>=end+.001f){contact.Active=false;return;}
    const auto smooth=[](float x){x=std::clamp(x,0.f,1.f);return x*x*(3.f-2.f*x);};
    const float t=contact.Elapsed;
    Matrix world=contact.ModelToWorld;
    const Matrix inverse=world.Invert();
    Vector3 actorScale,actorPosition;
    Quaternion actorRotation;
    if(!world.Decompose(actorScale,actorRotation,actorPosition)){contact.Active=false;return;}
    const Matrix orientation=Matrix::CreateFromQuaternion(actorRotation);
    Vector3 up=Vector3::TransformNormal(Vector3::UnitY,inverse);
    if(!std::isfinite(up.LengthSquared()) || up.LengthSquared()<1e-8f){contact.Active=false;return;}
    up.Normalize();
    const float entered=smooth(t/(std::max)(v.HoldStart,.001f));
    const float released=smooth((t-v.ReleaseStart)/(std::max)(v.ReleaseSeconds,.001f));
    const float supportWeight=v.Strength*(1.f-released)*(v.HoldStart<=.0001f?1.f:entered);
    const float totalFade=1.f-smooth((t-end+.05f)/.05f);
    const float hipEntry=smooth(t/(std::max)(.025f,(std::min)(.06f,v.BlendSeconds*.5f)));
    // Hips are a render-pose correction. World/actor transform and collision
    // are untouched. Limit all components in the saved settings validator.
    if(m_MotionPelvisIndex>=0){
        Vector3 worldOffset=Vector3::TransformNormal(
            Vector3(v.HipSide,v.HipHeight,v.HipForward),orientation);
        if(contact.Support>=0 && v.BodyAssistMax>0 && supportWeight>.001f){
            const auto [upper,lower,foot]=m_DirectionalFootJoints[contact.Support];
            const Vector3 originalHip=Vector3::Transform(GetNodeModelPosition(upper),world);
            const Vector3 hipWorld=originalHip+worldOffset;
            const Vector3 kneeWorld=Vector3::Transform(GetNodeModelPosition(lower),world);
            const Vector3 ankleWorld=Vector3::Transform(GetNodeModelPosition(foot),world);
            const float leg=Vector3::Distance(originalHip,kneeWorld)+
                Vector3::Distance(kneeWorld,ankleWorld);
            const Vector3 currentPoint=Vector3::Transform(contact.LocalContact[contact.Support],
                m_NodeModelTransforms[foot]*world);
            Vector3 desiredAnkle=contact.WorldContact[contact.Support]-(currentPoint-ankleWorld);
            Vector3 toward=desiredAnkle-hipWorld;
            const float distance=toward.Length();
            if(distance>leg*.92f && distance>1e-5f){
                toward/=distance;
                worldOffset+=toward*(std::min)(v.BodyAssistMax,distance-leg*.92f)*supportWeight;
            }
        }
        const Vector3 modelOffset=Vector3::TransformNormal(worldOffset,inverse);
        const int parent=m_Nodes[m_MotionPelvisIndex].Parent;
        m_MotionPelvisOffset=parent>=0?Vector3::TransformNormal(modelOffset,m_NodeModelTransforms[parent].Invert()):modelOffset;
        m_MotionPelvisOffset*=hipEntry*totalFade;
        m_MotionPelvisRotation=Quaternion::CreateFromAxisAngle(up,
            DirectX::XMConvertToRadians(v.HipYaw*hipEntry*totalFade));
        if(m_MotionPelvisOffset.LengthSquared()>1e-8f || std::abs(v.HipYaw)>.001f)
            UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
    }
    bool changed=false;
    for(int side=0;side<2;++side){
        if(!contact.Valid[side])continue;
        const auto [upper,lower,foot]=m_DirectionalFootJoints[side];
        const Vector3 ankle=GetNodeModelPosition(foot);
        const Vector3 currentContact=contact.SoleValid[side]?
            Vector3::Transform(contact.LocalContact[side],m_NodeModelTransforms[foot]*world):
            Vector3::Transform(ankle,world);
        const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower);
        const float leg=Vector3::Distance(hip,knee)+Vector3::Distance(knee,ankle);
        if(leg<1e-5f)continue;
        Vector3 target=ankle;
        float weight=0;
        if(side==contact.Support){
            const Vector3 anchor=Vector3::Transform(contact.WorldContact[side],inverse);
            const Vector3 contactOffset=Vector3::TransformNormal(currentContact-Vector3::Transform(ankle,world),inverse);
            const Vector3 ankleAnchor=anchor-contactOffset;
            const float reach=1.f-smooth((Vector3::Distance(hip,ankleAnchor)/leg-.96f)/.035f);
            const float distance=Vector3::TransformNormal(ankleAnchor-ankle,world).Length();
            const float limit=distance>1e-5f?(std::min)(1.f,v.MaxCorrection/distance):1.f;
            weight=supportWeight*reach*limit;
            target=Vector3::Lerp(ankle,ankleAnchor,weight);
            if(t>v.ReleaseStart && v.ReleaseSeconds>.001f){
                // Once the support foot is released, carry it above the floor
                // toward the incoming pose instead of sliding the pin away.
                const float u=std::clamp((t-v.ReleaseStart)/v.ReleaseSeconds,0.f,1.f);
                const float path=smooth(u);
                const float arc=std::sin(DirectX::XM_PI*u);
                Vector3 desiredWorld=Vector3::Lerp(contact.WorldContact[side],currentContact,path);
                desiredWorld.y+=v.StepLift*arc;
                if(contact.SoleValid[side])
                    desiredWorld.y=(std::max)(desiredWorld.y,
                        contact.GroundY+contact.SoleOffset[side]+v.StepLift*arc);
                const Vector3 desired=Vector3::Transform(desiredWorld,inverse)-contactOffset;
                const float stepReach=std::lerp(reach,
                    1.f-smooth((Vector3::Distance(hip,desired)/leg-.94f)/.055f),path);
                const float stepDistance=Vector3::TransformNormal(desired-ankle,world).Length();
                const float stepLimit=stepDistance>1e-5f?
                    (std::min)(1.f,v.MaxCorrection/stepDistance):1.f;
                weight=v.Strength*stepReach*stepLimit*totalFade;
                target=Vector3::Lerp(ankle,desired,weight);
            }
        }else if(contact.Support>=0 && v.StepEnd>v.StepStart+.001f && t>=v.StepStart && t<=v.StepEnd){
            const float u=std::clamp((t-v.StepStart)/(v.StepEnd-v.StepStart),0.f,1.f);
            const float path=u<v.StepPeak? .5f*smooth(u/v.StepPeak):
                .5f+.5f*smooth((u-v.StepPeak)/(1.f-v.StepPeak));
            if(!contact.SwingLandingReady){
                contact.SwingLandingWorld=currentContact+
                    Vector3::TransformNormal(Vector3(v.LandingSide,0,v.LandingForward),orientation);
                contact.SwingLandingReady=true;
            }
            Vector3 footWorld=Vector3::Lerp(contact.WorldContact[side],contact.SwingLandingWorld,path);
            const float arc=u<v.StepPeak?smooth(u/v.StepPeak):1.f-smooth((u-v.StepPeak)/(1.f-v.StepPeak));
            footWorld.y+=(std::max)(0.f,v.StepLift*arc);
            if(contact.SoleValid[side])
                footWorld.y=(std::max)(footWorld.y,contact.GroundY+contact.SoleOffset[side]+v.StepLift*arc);
            const Vector3 desired=ankle+Vector3::TransformNormal(footWorld-currentContact,inverse);
            const float reach=1.f-smooth((Vector3::Distance(hip,desired)/leg-.94f)/.055f);
            const float distance=Vector3::TransformNormal(desired-ankle,world).Length();
            const float limit=distance>1e-5f?(std::min)(1.f,v.MaxCorrection/distance):1.f;
            weight=smooth(u/(std::max)(v.StepEaseIn,.001f)) *
                smooth((1.f-u)/(std::max)(v.StepEaseOut,.001f))*reach*limit*totalFade;
            target=Vector3::Lerp(ankle,desired,weight);
        }
        if(weight<.001f || Vector3::DistanceSquared(target,ankle)<1e-8f)continue;
        const int parent=m_Nodes[upper].Parent;
        std::array poses{m_CurrentLocalPose[upper],m_CurrentLocalPose[lower],m_CurrentLocalPose[foot]};
        const std::array models{m_NodeModelTransforms[upper],m_NodeModelTransforms[lower],m_NodeModelTransforms[foot]};
        const Vector3 otherHip=GetNodeModelPosition(m_DirectionalFootJoints[1-side][0]);
        if(!SolvePlantedLeg(poses,models,parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform,
            otherHip,target,up))continue;
        if(side==contact.Support && v.SoleRotation>0){
            const float hold=v.SoleRotation*supportWeight;
            Matrix parentWorld=ComposeLocalPose(poses[1])*
                ComposeLocalPose(poses[0])*(parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform)*world;
            Vector3 parentScale,parentPosition;
            Quaternion parentRotation;
            if(parentWorld.Decompose(parentScale,parentRotation,parentPosition)){
                const Matrix relative=Matrix::CreateFromQuaternion(contact.FootWorldRotation[side])*
                    Matrix::CreateFromQuaternion(parentRotation).Invert();
                const Quaternion desired=Quaternion::CreateFromRotationMatrix(relative);
                poses[2].Rotation=Quaternion::Slerp(poses[2].Rotation,desired,hold);
            }else poses[2].Rotation=Quaternion::Slerp(poses[2].Rotation,contact.FootLocalRotation[side],hold);
        }else if(side!=contact.Support && std::abs(v.ToeYaw)>.01f){
            const Quaternion turn=Quaternion::CreateFromAxisAngle(Vector3::UnitY,
                DirectX::XMConvertToRadians(v.ToeYaw*weight));
            poses[2].Rotation=turn*poses[2].Rotation;
        }
        for(int joint=0;joint<3;++joint){
            m_WalkAttackOverrideNode[m_WalkAttackOverrideCount]=m_DirectionalFootJoints[side][joint];
            m_WalkAttackOverridePose[m_WalkAttackOverrideCount]=poses[joint];
            ++m_WalkAttackOverrideCount;
        }
        changed=true;
    }
    if(changed)UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
}

void CpuSkinnedMesh::ApplyIdleFloorRecovery(const AnimationClip* clip)
{
    const auto& cfg=m_FootGround;
    if(!clip || clip->Name!="Idle" || !cfg.Enabled || !cfg.Probe || !ResolveDirectionalFootJoints())return;
    const Matrix world=cfg.ModelToWorld,inverse=world.Invert();
    Vector3 up=Vector3::TransformNormal(Vector3::UnitY,inverse);
    if(!std::isfinite(up.LengthSquared()) || up.LengthSquared()<1e-8f)return;
    up.Normalize();
    for(int side=0;side<2;++side){
        Vector3 sole;if(!GetFootSoleModelPoint(side,up,sole))continue;
        const Vector3 worldSole=Vector3::Transform(sole,world);
        Vector3 ground,normal;
        if(!cfg.Probe(worldSole,ground,normal) || normal.y<.98f ||
           !std::isfinite(ground.y) || !std::isfinite(worldSole.y))continue;
        const float depth=ground.y-worldSole.y;
        if(depth<=.005f || depth>.40f)continue;
        const auto [upper,lower,foot]=m_DirectionalFootJoints[side];
        const Vector3 ankle=GetNodeModelPosition(foot),hip=GetNodeModelPosition(upper);
        const Vector3 target=ankle+Vector3::TransformNormal(Vector3(0,(std::min)(depth,.35f),0),inverse);
        const int parent=m_Nodes[upper].Parent;
        std::array poses{m_CurrentLocalPose[upper],m_CurrentLocalPose[lower],m_CurrentLocalPose[foot]};
        const std::array models{m_NodeModelTransforms[upper],m_NodeModelTransforms[lower],m_NodeModelTransforms[foot]};
        const Vector3 otherHip=GetNodeModelPosition(m_DirectionalFootJoints[1-side][0]);
        if(!SolvePlantedLeg(poses,models,parent>=0?m_NodeModelTransforms[parent]:m_GlobalInverseTransform,
            otherHip,target,up))continue;
        for(int joint=0;joint<3;++joint){
            const int node=m_DirectionalFootJoints[side][joint];
            bool replaced=false;
            for(int slot=0;slot<m_WalkAttackOverrideCount;++slot)
                if(m_WalkAttackOverrideNode[slot]==node){m_WalkAttackOverridePose[slot]=poses[joint];replaced=true;break;}
            if(!replaced){
                if(m_WalkAttackOverrideCount>=static_cast<int>(m_WalkAttackOverrideNode.size()))return;
                m_WalkAttackOverrideNode[m_WalkAttackOverrideCount]=node;
                m_WalkAttackOverridePose[m_WalkAttackOverrideCount]=poses[joint];
                ++m_WalkAttackOverrideCount;
            }
        }
        UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
    }
}
