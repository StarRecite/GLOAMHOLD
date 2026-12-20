// Main-model transition constraints, evaluated on the displayed pose only.
// Walking/guard/dodge entry and grounded action exits use a one-sided sole
// floor constraint. Running gait changes also interpolate ankle/knee paths in
// model space and reserve separate lateral lanes for the armoured legs.
// The running constraint releases into authored FK at both blend boundaries.
// Running shoe orientations interpolate between the two authored model-space
// rotations as well, avoiding a sideways sole from chained FK interpolation.
// Actor, pelvis, segment lengths and gameplay clocks stay unchanged. No
// unblended pose, Hit or authored Stop is replaced. Legacy Jump
// owner flags remain for archived tools; gameplay has no Jump input/launch.
void CpuSkinnedMesh::PrepareGuardEntryGrounding(const AnimationClip* clip)
{
    m_GuardEntryGroundOverrides.clear();
    const auto& cfg=m_FootGround;
    const bool guardEntry=cfg.GuardEntryTransitionEnabled &&
        (m_CurrentClipName=="GuardEnter" || m_CurrentClipName=="JustGuardDeflect");
    const bool gait=m_CurrentClipName=="Walk" || m_CurrentClipName=="Run" ||
        m_CurrentClipName=="BackwardWalk" || m_CurrentClipName=="BackwardRun" ||
        m_CurrentClipName=="StrafeLeft" || m_CurrentClipName=="StrafeRight" ||
        m_CurrentClipName=="StrafeRunLeft" || m_CurrentClipName=="StrafeRunRight";
    const bool walkingGait=m_CurrentClipName=="Walk" || m_CurrentClipName=="BackwardWalk" ||
        m_CurrentClipName=="StrafeLeft" || m_CurrentClipName=="StrafeRight";
    const bool previousWalkingGait=m_PreviousClipName=="Walk" || m_PreviousClipName=="BackwardWalk" ||
        m_PreviousClipName=="StrafeLeft" || m_PreviousClipName=="StrafeRight";
    const bool previousGait=previousWalkingGait || m_PreviousClipName=="Run" ||
        m_PreviousClipName=="BackwardRun" || m_PreviousClipName=="StrafeRunLeft" || m_PreviousClipName=="StrafeRunRight";
    const bool runningTransition=previousGait && gait && (!previousWalkingGait || !walkingGait);
    const bool originalDirectionalTransition=previousGait && gait &&
        (GetClipSourcePath(m_CurrentClipName).find("Original1010_")!=std::string::npos ||
         GetClipSourcePath(m_PreviousClipName).find("Original1010_")!=std::string::npos) &&
        (m_CurrentClipName.starts_with("Strafe") || m_PreviousClipName.starts_with("Strafe") ||
         m_CurrentClipName.starts_with("Backward") || m_PreviousClipName.starts_with("Backward"));
    const bool cartesianLocomotionTransition=runningTransition || originalDirectionalTransition;
    const bool locomotionEntry=cfg.LocomotionEntryTransitionEnabled &&
        (m_PreviousClipName=="Idle" || m_PreviousClipName=="Jump" || previousGait) && gait;
    const bool jumpLanding=cfg.JumpLandingTransitionEnabled && m_PreviousClipName=="Jump" && m_CurrentClipName=="Jump";
    const bool dodge=m_CurrentClipName=="DodgeForward" || m_CurrentClipName=="DodgeBack" ||
        m_CurrentClipName=="DodgeLeft" || m_CurrentClipName=="DodgeRight";
    const bool groundedSource=m_PreviousClipName=="Idle" || m_PreviousClipName=="Walk" ||
        m_PreviousClipName=="Run" || m_PreviousClipName=="BackwardWalk" || m_PreviousClipName=="BackwardRun" ||
        m_PreviousClipName=="StrafeLeft" || m_PreviousClipName=="StrafeRight" ||
        m_PreviousClipName=="StrafeRunLeft" || m_PreviousClipName=="StrafeRunRight";
    const bool dodgeEntry=cfg.DodgeEntryTransitionEnabled && groundedSource && dodge;
    const bool actionSource=m_PreviousClipName=="Attack01" || m_PreviousClipName=="Attack02" || m_PreviousClipName=="Attack03" ||
        m_PreviousClipName=="DodgeForward" || m_PreviousClipName=="DodgeBack" || m_PreviousClipName=="DodgeLeft" ||
        m_PreviousClipName=="DodgeRight" || m_PreviousClipName=="GuardCounter" || m_PreviousClipName=="GuardExit";
    const bool actionExit=cfg.LocomotionEntryTransitionEnabled && actionSource && (gait || m_CurrentClipName=="Idle");
    const bool plantedActionTransition=m_CompactWallAttack && actionSource &&
        (m_CurrentClipName=="Attack01" || m_CurrentClipName=="Attack02" || m_CurrentClipName=="Attack03" || m_CurrentClipName=="GuardCounter");
    const bool defenseTransition=m_CurrentClipName.starts_with("Guard") || m_CurrentClipName=="JustGuardDeflect";
    const bool blockedLateralRest=m_PreviousClipName=="StrafeRunRight" && m_CurrentClipName=="Idle";
    const bool groundedPoseTransition=plantedActionTransition || defenseTransition || blockedLateralRest;
    if(!clip || (!guardEntry && !locomotionEntry && !dodgeEntry && !jumpLanding && !actionExit && !groundedPoseTransition) || !cfg.Probe || !m_IsBlending ||
       m_CrossFadeMethod==0 || m_StopActive || m_PreviousClipName=="Hit" ||
       m_CurrentLocalPose.size()!=m_Nodes.size())return;
    const Matrix world=cfg.ModelToWorld,inverseWorld=world.Invert();
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};
    std::vector<Matrix> sourceModels,targetModels;
    if(((cartesianLocomotionTransition && locomotionEntry) || groundedPoseTransition) && m_BlendSourceLocalPose.size()==m_Nodes.size()){
        // Ankle paths interpolate in model space, not along the FK rotation
        // arc that can push a shin through its neighbour or through the floor.
        // This read-only extra evaluation does not advance animation/history.
        const bool sampling=m_SamplingFootBase;m_SamplingFootBase=true;
        evaluate();targetModels=m_NodeModelTransforms;m_SamplingFootBase=sampling;
        sourceModels.resize(m_Nodes.size());
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n){
            const int parent=m_Nodes[n].Parent;
            sourceModels[n]=ComposeLocalPose(m_BlendSourceLocalPose[n])*(parent>=0?sourceModels[parent]:Matrix::Identity);
        }
        for(auto& model:sourceModels)model=model*m_GlobalInverseTransform;
        if(cartesianLocomotionTransition && !m_RunStepArcPlanned){
            m_RunStepArcPlanned=true;m_RunStepArcEnabled=false;
            int foot[2]={-1,-1},upper=-1,lower=-1;
            for(int n=0;n<static_cast<int>(m_Nodes.size());++n){
                const auto& name=m_Nodes[n].Name;
                if(name=="mixamorig:LeftFoot")foot[0]=n;if(name=="mixamorig:RightFoot")foot[1]=n;
                if(name=="mixamorig:LeftUpLeg")upper=n;if(name=="mixamorig:LeftLeg")lower=n;
            }
            if(foot[0]>=0 && foot[1]>=0 && upper>=0 && lower>=0){
                const bool saved=m_SamplingFootBase;m_SamplingFootBase=true;
                const double ticks=WrapTicks(m_CurrentTicks+(std::max)(0.f,m_BlendDurationSeconds-m_BlendElapsedSeconds)*
                    clip->TicksPerSecond*m_CurrentSpeed,clip->DurationTicks);
                UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,ticks);m_SamplingFootBase=saved;
                Vector3 from=Vector3::TransformNormal(sourceModels[foot[0]].Translation()-sourceModels[foot[1]].Translation(),world);
                Vector3 to=Vector3::TransformNormal(GetNodeModelPosition(foot[0])-GetNodeModelPosition(foot[1]),world);
                // The pair's lateral component is measured in the model frame;
                // actor yaw is common to both trajectories.
                const float sourceSide=sourceModels[foot[0]].Translation().x-sourceModels[foot[1]].Translation().x;
                const float targetSide=GetNodeModelPosition(foot[0]).x-GetNodeModelPosition(foot[1]).x;
                from.y=to.y=0;const Vector3 delta=to-from;
                const float at=delta.LengthSquared()>1e-8f?std::clamp(-from.Dot(delta)/delta.LengthSquared(),0.f,1.f):0.f;
                const float length=Vector3::TransformNormal(sourceModels[upper].Translation()-sourceModels[lower].Translation(),world).Length()+
                    Vector3::TransformNormal(sourceModels[lower].Translation()-sourceModels[foot[0]].Translation(),world).Length();
                // Test the actual two-foot paths. A model-X sign test misses
                // crossings when a sideways gait turns its lower body90deg.
                m_RunStepArcEnabled=(from+delta*at).Length()<length*.36f;
            }
        }
    }
    evaluate();
    int directionalHips=-1;
    if(originalDirectionalTransition && !sourceModels.empty()){
        int left=-1,right=-1;
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n){
            if(m_Nodes[n].Name=="mixamorig:Hips")directionalHips=n;
            if(m_Nodes[n].Name=="mixamorig:LeftUpLeg")left=n;
            if(m_Nodes[n].Name=="mixamorig:RightUpLeg")right=n;
        }
        if(directionalHips>=0 && left>=0 && right>=0){
            const Vector3 a=sourceModels[left].Translation()-sourceModels[right].Translation();
            const Vector3 b=targetModels[left].Translation()-targetModels[right].Translation();
            const Vector3 c=GetNodeModelPosition(left)-GetNodeModelPosition(right);
            if(a.x*a.x+a.z*a.z>1e-8f && b.x*b.x+b.z*b.z>1e-8f && c.x*c.x+c.z*c.z>1e-8f){
                // Opposite sideways headings must turn through the forward
                // stance, rather than the quaternion arc through a back turn.
                const float wanted=std::atan2(a.z,a.x)+(std::atan2(b.z,b.x)-std::atan2(a.z,a.x))*GetBlendRate();
                const float delta=std::remainder(wanted-std::atan2(c.z,c.x),DirectX::XM_2PI);
                Matrix desired=m_NodeModelTransforms[directionalHips]*Matrix::CreateRotationY(-delta);
                desired.Translation(m_NodeModelTransforms[directionalHips].Translation());
                const int parent=m_Nodes[directionalHips].Parent;
                if(parent>=0)desired*=m_NodeModelTransforms[parent].Invert();
                auto pose=m_CurrentLocalPose[directionalHips];pose.Rotation=DecomposeLocalPose(desired).Rotation;
                m_GuardEntryGroundOverrides[directionalHips]=pose;evaluate();
            }
        }
    }
    for(int side=0;side<2;++side){
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";
        const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot"};
        int joints[3]={-1,-1,-1};
        for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)
            if(m_Nodes[n].Name==names[j]){joints[j]=n;break;}
        const int upper=joints[0],lower=joints[1],foot=joints[2];
        if(upper<0 || lower<0 || foot<0 || m_Nodes[lower].Parent!=upper || m_Nodes[foot].Parent!=lower)continue;
        const Vector3 start=Vector3::Transform(GetNodeModelPosition(foot),world);
        const Vector3 hipWorld=Vector3::Transform(GetNodeModelPosition(upper),world);
        const Vector3 kneeWorld=Vector3::Transform(GetNodeModelPosition(lower),world);
        const float chainLength=Vector3::Distance(hipWorld,kneeWorld)+Vector3::Distance(kneeWorld,start);
        Vector3 floor,normal;
        if(!cfg.Probe(start,floor,normal) || !std::isfinite(floor.LengthSquared()) ||
           !std::isfinite(normal.LengthSquared()) || normal.y<.9f)continue;
        const float minimum=GetFootMinimumWorldHeight(side,world),gap=minimum-floor.y;
        // Guard/Dodge floor lift is bounded to7.5 authoring cm. Running's FK
        // arc can dip15cm; reserve20cm plus the leg-scaled swing clearance.
        // The arc's endpoints and first derivatives are zero. Ledges stay guarded.
        const float maximumLift=cartesianLocomotionTransition?.64f+chainLength*.18f:.24f;
        if(!std::isfinite(gap) || gap < -maximumLift)continue;
        Vector3 target=start;
        if(!sourceModels.empty())target=Vector3::Transform(Vector3::Lerp(
            sourceModels[foot].Translation(),targetModels[foot].Translation(),GetBlendRate()),world);
        if(cartesianLocomotionTransition && locomotionEntry){
            // Rotation-space blending can bring both calves through the centre
            // even when each authored endpoint has a clear stepping lane.
            // Keep each ankle in its own lane while the running pose blends.
            // The edge envelope releases the constraint into authored FK.
            int opposite=-1;
            const char* oppositeName=side?"mixamorig:LeftUpLeg":"mixamorig:RightUpLeg";
            for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==oppositeName){opposite=n;break;}
            if(opposite>=0){
                const Vector3 hip=Vector3::Transform(GetNodeModelPosition(upper),world);
                const Vector3 other=Vector3::Transform(GetNodeModelPosition(opposite),world);
                Vector3 outward=hip-other;outward.y=0;
                const float legLength=Vector3::Distance(hip,Vector3::Transform(GetNodeModelPosition(lower),world))+
                    Vector3::Distance(Vector3::Transform(GetNodeModelPosition(lower),world),start);
                // Use each half of the blend to enter/leave the clearance.
                // A 20% edge compressed the shoe's lateral release into only
                // 24ms at the shared .12s gait blend, producing a visible snap.
                float edge=std::clamp((std::min)(GetBlendRate(),1.f-GetBlendRate())/.5f,0.f,1.f);
                edge=edge*edge*(3.f-2.f*edge);
                if(outward.LengthSquared()>1e-8f){
                    outward.Normalize();const Vector3 centre=(hip+other)*.5f;
                    const float shift=edge*std::clamp(legLength*.12f-(target-centre).Dot(outward),0.f,legLength*.18f);
                    target+=outward*shift;
                }
            }
        }
        if(!sourceModels.empty()){
            const char* otherName=side?"mixamorig:LeftFoot":"mixamorig:RightFoot";
            int otherFoot=-1;
            for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==otherName){otherFoot=n;break;}
            if(otherFoot>=0){
                const Vector3 sourceHere=Vector3::Transform(sourceModels[foot].Translation(),world);
                const Vector3 sourceOther=Vector3::Transform(sourceModels[otherFoot].Translation(),world);
                const bool swing=sourceHere.y>sourceOther.y || (sourceHere.y==sourceOther.y && side==0);
                if(cartesianLocomotionTransition && swing && m_RunStepArcEnabled){
                    float arc=std::clamp((std::min)(GetBlendRate(),1.f-GetBlendRate())/.35f,0.f,1.f);arc=arc*arc*(3.f-2.f*arc);
                    // When directional stepping paths cross, let the outgoing
                    // swing shoe pass above the support shoe. Keep the lower
                    // foot's path and both authored endpoints; widening both
                    // feet indiscriminately creates a new knee crossing.
                    target.y+=chainLength*.18f*arc;
                }
            }
        }
        if(sourceModels.empty() && gap<0)target.y+=-gap+1e-4f;
        if(Vector3::DistanceSquared(target,start)<1e-10f)continue;
        Vector3 scale,translation;Quaternion shoeRotation;
        (m_NodeModelTransforms[foot]*world).Decompose(scale,shoeRotation,translation);
        if(!sourceModels.empty()){
            Quaternion sourceRotation,targetRotation;
            (sourceModels[foot]*world).Decompose(scale,sourceRotation,translation);
            (targetModels[foot]*world).Decompose(scale,targetRotation,translation);
            shoeRotation=Quaternion::Slerp(sourceRotation,targetRotation,GetBlendRate());shoeRotation.Normalize();
            if(originalDirectionalTransition && directionalHips>=0){
                Quaternion a,b,c;
                (sourceModels[directionalHips]*world).Decompose(scale,a,translation);
                (targetModels[directionalHips]*world).Decompose(scale,b,translation);
                (m_NodeModelTransforms[directionalHips]*world).Decompose(scale,c,translation);
                const Quaternion relativeA=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(sourceRotation)*Matrix::CreateFromQuaternion(a).Invert());
                const Quaternion relativeB=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(targetRotation)*Matrix::CreateFromQuaternion(b).Invert());
                shoeRotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(Quaternion::Slerp(relativeA,relativeB,GetBlendRate()))*Matrix::CreateFromQuaternion(c));
                shoeRotation.Normalize();
            }
        }
        const Vector3 originalKnee=sourceModels.empty()?GetNodeModelPosition(lower):Vector3::Lerp(
            sourceModels[lower].Translation(),targetModels[lower].Translation(),GetBlendRate());
        Vector3 authoredPole;
        if(!sourceModels.empty()){
            auto bend=[&](const std::vector<Matrix>& models){
                const Vector3 hip=models[upper].Translation(),knee=models[lower].Translation();
                Vector3 axis=models[foot].Translation()-hip;axis.Normalize();
                Vector3 pole=knee-hip-axis*(knee-hip).Dot(axis);
                if(pole.LengthSquared()>1e-8f)pole.Normalize();
                return pole;
            };
            // Transport the authored bending direction itself. Recomputing a
            // pole from the Cartesian knee midpoint can flip the bend inward
            // when the ankle turns a corner, even with separated shoes.
            authoredPole=Vector3::Lerp(bend(sourceModels),bend(targetModels),GetBlendRate());
            if(cartesianLocomotionTransition){
                int pelvis=-1;
                for(int n=0;n<static_cast<int>(m_Nodes.size());++n)
                    if(m_Nodes[n].Name=="mixamorig:Hips"){pelvis=n;break;}
                if(pelvis>=0){
                    // Blend the bend directions in their anatomical hip frame.
                    // Opposite sideways runs otherwise cancel their world-space
                    // knee vectors at50%, flipping a shin through its neighbour.
                    const Vector3 a=Vector3::TransformNormal(bend(sourceModels),sourceModels[pelvis].Invert());
                    const Vector3 b=Vector3::TransformNormal(bend(targetModels),targetModels[pelvis].Invert());
                    authoredPole=Vector3::TransformNormal(Vector3::Lerp(a,b,GetBlendRate()),m_NodeModelTransforms[pelvis]);
                }
            }
        }
        auto align=[&](int node,Vector3 from,Vector3 to){
            const Matrix inverse=m_NodeModelTransforms[node].Invert();
            from=Vector3::TransformNormal(from,inverse);to=Vector3::TransformNormal(to,inverse);
            if(from.LengthSquared()<1e-10f || to.LengthSquared()<1e-10f)return;
            from.Normalize();to.Normalize();Vector3 axis=from.Cross(to);
            const float dot=std::clamp(from.Dot(to),-1.f,1.f);
            if(axis.LengthSquared()<1e-10f)return;
            axis.Normalize();auto pose=m_CurrentLocalPose[node];
            pose.Rotation=Quaternion::CreateFromRotationMatrix(
                Matrix::CreateFromAxisAngle(axis,std::acos(dot))*Matrix::CreateFromQuaternion(pose.Rotation));
            pose.Rotation.Normalize();m_GuardEntryGroundOverrides[node]=pose;evaluate();
        };
        auto solve=[&]{
            const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower),ankle=GetNodeModelPosition(foot);
            const float a=Vector3::Distance(hip,knee),b=Vector3::Distance(knee,ankle);
            if(a<1e-5f || b<1e-5f)return;
            Vector3 axis=Vector3::Transform(target,inverseWorld)-hip;
            if(!std::isfinite(axis.LengthSquared()) || axis.LengthSquared()<1e-8f)return;
            const float epsilon=(a+b)*1e-6f;
            const float distance=std::clamp(axis.Length(),std::abs(a-b)+epsilon,a+b-epsilon);axis.Normalize();
            Vector3 hint=sourceModels.empty()?originalKnee-hip:authoredPole;
            Vector3 pole=hint-axis*hint.Dot(axis);
            if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitZ-axis*axis.z;
            if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitX-axis*axis.x;
            pole.Normalize();const float along=(a*a-b*b+distance*distance)/(2*distance);
            const Vector3 kneeTarget=hip+axis*along+pole*std::sqrt((std::max)(0.f,a*a-along*along));
            align(upper,knee-hip,kneeTarget-hip);
            const Vector3 changedKnee=GetNodeModelPosition(lower);
            align(lower,GetNodeModelPosition(foot)-changedKnee,hip+axis*distance-changedKnee);
            Quaternion parentRotation;
            (m_NodeModelTransforms[lower]*world).Decompose(scale,parentRotation,translation);
            auto pose=m_CurrentLocalPose[foot];
            pose.Rotation=Quaternion::CreateFromRotationMatrix(
                Matrix::CreateFromQuaternion(shoeRotation)*Matrix::CreateFromQuaternion(parentRotation).Invert());
            pose.Rotation.Normalize();m_GuardEntryGroundOverrides[foot]=pose;evaluate();
        };
        // Read the actual weighted shoe/toe vertices after each solve. No skin
        // upload, clip advancement, actor movement or recursive Update occurs.
        for(int iteration=0;iteration<3;++iteration){
            target.y=std::clamp(target.y,runningTransition?start.y-maximumLift:start.y,start.y+maximumLift);solve();
            const float height=GetFootMinimumWorldHeight(side,world);
            if(!std::isfinite(height) || height>=floor.y-1e-5f)break;
            target.y+=floor.y-height+1e-4f;
        }
#if defined(CODEX_RELEASE_COMBAT_QA)
        if(plantedActionTransition && side==0 && std::filesystem::exists("contact-blend-foot-trace.enabled")){
            static std::ofstream trace("ContactBlendFoot.csv");trace.precision(10);
            trace<<m_CurrentClipName<<','<<m_CurrentTicks<<','<<GetBlendRate()<<','<<target.x<<','<<target.y<<','<<target.z;
            const Vector3 achieved=Vector3::Transform(GetNodeModelPosition(foot),world);
            trace<<','<<achieved.x<<','<<achieved.y<<','<<achieved.z;
            if(!sourceModels.empty()){
                const Vector3 from=Vector3::Transform(sourceModels[foot].Translation(),world),to=Vector3::Transform(targetModels[foot].Translation(),world);
                trace<<','<<from.x<<','<<from.y<<','<<from.z<<','<<to.x<<','<<to.y<<','<<to.z;
            }
            trace<<'\n';
        }
#endif
    }
}
