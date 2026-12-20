// Local pose placement after normal crossfade. Captures the displayed pose, then
// lands a support and makes two separate steps; actor motion and action timing
// remain owned by Player. No skeleton, bind matrix, weight or clip is changed.
float CpuSkinnedMesh::GetFootMinimumWorldHeight(int side,const Matrix& world,float* terrainGap)
{
    if(terrainGap)*terrainGap=FLT_MAX;
    Vector3 unused,up=Vector3::TransformNormal(Vector3::UnitY,world.Invert());
    if(!GetFootSoleModelPoint(side,up,unused))return FLT_MAX;
    float result=FLT_MAX;
    for(size_t vertex:m_FootSoleIndices[side]){
        Vector3 point{};const auto& w=m_VertexWeights[vertex];
        for(int j=0;j<4;++j)if(w.Weights[j]>0 && w.BoneIndices[j]>=0 && w.BoneIndices[j]<static_cast<int>(m_Bones.size()))
            point+=Vector3::Transform(m_BaseVertices[vertex].position,m_Bones[w.BoneIndices[j]].FinalMatrix)*w.Weights[j];
        point=Vector3::Transform(point,world);
        result=(std::min)(result,point.y);
        if(terrainGap && m_FootGround.Probe){
            Vector3 ground,normal;
            if(m_FootGround.Probe(point,ground,normal) && normal.y>=.6f &&
               std::abs(ground.y-world.Translation().y)<=.6f)
                *terrainGap=(std::min)(*terrainGap,point.y-ground.y);
        }
    }
    return result;
}
void CpuSkinnedMesh::CancelLocomotionStop()
{
    m_StopActive=false;m_StopOverrides.clear();m_StopSupporting[0]=m_StopSupporting[1]=false;
}
#if defined(CODEX_LEGACY_FOOT_IK_QA)
bool CpuSkinnedMesh::BeginLocomotionStop(const Matrix& world, bool preserveUpperBlend, float idlePhase)
{
    CancelLocomotionStop();m_StopFirstStepDuration=.28f;m_StopInitialDuration=.10f;m_StopSecondStepStart=.38f;
    m_StopSecondStepDuration=.28f;
    m_StopPreserveUpperBlend=preserveUpperBlend;
    const auto idle=m_Clips.find("Idle");
    if(idle==m_Clips.end() || m_CurrentLocalPose.size()!=m_Nodes.size() || m_NodeModelTransforms.size()!=m_Nodes.size())return false;
    m_StopHips=-1;
    for(int side=0;side<2;++side){
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";
        const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot"};
        for(int j=0;j<3;++j){m_StopJoint[side][j]=-1;for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])m_StopJoint[side][j]=n;}
        if(m_StopJoint[side][0]<0 || m_StopJoint[side][1]<0 || m_StopJoint[side][2]<0)return false;
    }
    for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name=="mixamorig:Hips")m_StopHips=n;
    if(m_StopHips<0)return false;
    m_StopSource=m_CurrentLocalPose;m_StopSourceModel=m_NodeModelTransforms;m_StopWorld=world;
    const auto savedBones=m_Bones;const auto savedGround=m_FootGroundRotations;
    // The last visible support point belongs to the previous resolved actor
    // transform, including the final root displacement of a dodge or attack.
    const Matrix& startWorld=preserveUpperBlend && m_FootGround.Probe ? m_FootGround.ModelToWorld : world;
    for(int side=0;side<2;++side){
        const int foot=m_StopJoint[side][2],knee=m_StopJoint[side][1];
        m_StopStartFoot[side]=Vector3::Transform(GetNodeModelPosition(foot),startWorld);
        m_StopStartKnee[side]=Vector3::Transform(GetNodeModelPosition(knee),startWorld);
        Vector3 scale,position;(m_NodeModelTransforms[foot]*startWorld).Decompose(scale,m_StopStartRotation[side],position);
        float terrainGap=FLT_MAX;
        const float floor=GetFootMinimumWorldHeight(side,startWorld,preserveUpperBlend?&terrainGap:nullptr);
        if(terrainGap<FLT_MAX){
            // An ankle can hang over the lower tread while the weighted toe
            // already supports the body on the higher tread.
            m_StopGround[side]=floor-terrainGap;
            m_StopStartGap[side]=terrainGap;
        }else{
            Vector3 hit,normal;
            m_StopGround[side]=m_FootGround.Probe && m_FootGround.Probe(m_StopStartFoot[side],hit,normal)?hit.y:startWorld.Translation().y;
            m_StopStartGap[side]=floor-m_StopGround[side];
        }
    }
    // Read the selected Idle entry through the same retarget/authoring path,
    // without prior blend or terrain rotations. Restore the displayed pose
    // before the caller starts the regular crossfade.
    const double idleTicks=WrapTicks(idle->second.DurationTicks*
        (std::isfinite(idlePhase)?std::clamp(idlePhase,0.f,1.f):0.f),idle->second.DurationTicks);
    m_StopSampling=true;m_SamplingFootBase=true;m_FootGroundRotations.clear();
    UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,&idle->second,idleTicks);
    m_StopTarget=m_CurrentLocalPose;m_StopTargetModel=m_NodeModelTransforms;
    for(int side=0;side<2;++side){
        const int foot=m_StopJoint[side][2],knee=m_StopJoint[side][1];
        m_StopEndFoot[side]=Vector3::Transform(GetNodeModelPosition(foot),world);
        m_StopEndKnee[side]=Vector3::Transform(GetNodeModelPosition(knee),world);
        Vector3 scale,position;(m_NodeModelTransforms[foot]*world).Decompose(scale,m_StopEndRotation[side],position);
        m_StopEndGap[side]=GetFootMinimumWorldHeight(side,world)-m_StopGround[side];
    }
    m_StopSampling=false;m_SamplingFootBase=false;m_FootGroundRotations=savedGround;
    m_CurrentLocalPose=m_StopSource;m_NodeModelTransforms=m_StopSourceModel;m_Bones=savedBones;
    for(int side=0;side<2;++side){
        auto bendDirection=[&](const std::vector<Matrix>& models,const Matrix& poseWorld){
            const Vector3 hip=Vector3::Transform(models[m_StopJoint[side][0]].Translation(),poseWorld);
            const Vector3 knee=Vector3::Transform(models[m_StopJoint[side][1]].Translation(),poseWorld);
            const Vector3 foot=Vector3::Transform(models[m_StopJoint[side][2]].Translation(),poseWorld);
            Vector3 axis=foot-hip;axis.Normalize();Vector3 pole=knee-hip-axis*(knee-hip).Dot(axis);
            if(pole.LengthSquared()<1e-8f){pole=Vector3::TransformNormal(Vector3(0,0,-1),poseWorld);pole-=axis*pole.Dot(axis);}
            pole.Normalize();return pole;
        };
        m_StopStartPole[side]=bendDirection(m_StopSourceModel,startWorld);
        m_StopEndPole[side]=bendDirection(m_StopTargetModel,world);
        m_StopPreviousPole[side]=m_StopStartPole[side];
    }
    // Contact first, then height. If both are airborne, the lower foot lands
    // during the initial .10s; it is never reported as supporting in midair.
    const bool contact0=m_StopStartGap[0]<=.08f,contact1=m_StopStartGap[1]<=.08f;
    m_StopSupport=contact0!=contact1?(contact0?0:1):(m_StopStartGap[0]<=m_StopStartGap[1]?0:1);
    if(preserveUpperBlend)
    {
        float travel[2]{};
        float duration[2]{};
        for(int side=0;side<2;++side)
        {
            if(!std::isfinite(m_StopStartGap[side]) || !std::isfinite(m_StopEndGap[side]) ||
               std::abs(m_StopStartGap[side])>10.f || std::abs(m_StopEndGap[side])>10.f)
                return false;
            const Vector3 difference=m_StopEndFoot[side]-m_StopStartFoot[side];
            travel[side]=std::hypot(difference.x,difference.z);
            const float angle=2.f*std::acos(std::clamp(std::abs(m_StopStartRotation[side].Dot(m_StopEndRotation[side])),0.f,1.f));
            const bool step=travel[side]>.045f || angle>DirectX::XMConvertToRadians(8.f);
            m_StopFootLift[side]=step?std::clamp(.07f+.14f*travel[side]+.055f*angle,.09f,.30f):0.f;
            duration[side]=step?std::clamp(.19f+.075f*travel[side],.21f,.35f):.055f;
            m_StopStepDetour[side]=Vector3::Zero;
        }
        if(m_StopFootLift[0]==0.f && m_StopFootLift[1]==0.f &&
           std::abs(m_StopStartGap[0])<.07f && std::abs(m_StopStartGap[1])<.07f)
            return false;

        // With two grounded feet, keep the one closer to its own Idle spot
        // planted first. If only one shoe is down, it remains the support.
        if(contact0 && contact1)m_StopSupport=travel[0]<=travel[1]?0:1;
        m_StopInitialDuration=contact0 || contact1?.045f:.10f;
        m_StopFirstStepDuration=duration[1-m_StopSupport];
        m_StopSecondStepDuration=duration[m_StopSupport];
        m_StopSecondStepStart=m_StopInitialDuration+m_StopFirstStepDuration;
    }
    // A left-facing stride can place the left shoe across the future Idle hip
    // plane. Land the right shoe first and return the left in front of it.
    if(!preserveUpperBlend && m_CurrentClipName=="StrafeRunLeft" && GetClipSourcePath(m_CurrentClipName).find("Original1010_")!=std::string::npos){
        Vector3 lateral=Vector3::TransformNormal(m_StopTargetModel[m_StopJoint[0][0]].Translation()-m_StopTargetModel[m_StopJoint[1][0]].Translation(),world);lateral.y=0;
        Vector3 feet=m_StopStartFoot[0]-m_StopStartFoot[1];feet.y=0;
        if(feet.Dot(lateral)<0){m_StopSupport=1;m_StopFirstStepDuration=.24f;m_StopInitialDuration=.16f;m_StopSecondStepStart=.44f;}
    }
    m_StopSupportLanding=m_StopStartFoot[m_StopSupport];
    if(!preserveUpperBlend && m_StopFirstStepDuration<.28f){
        Vector3 right=Vector3::TransformNormal(Vector3::UnitX,world);right.y=0;right.Normalize();
        const Vector3 anatomicalRight=Vector3::TransformNormal(m_StopTargetModel[m_StopJoint[1][0]].Translation()-m_StopTargetModel[m_StopJoint[0][0]].Translation(),world);
        if(right.Dot(anatomicalRight)<0)right=-right;
        const float side=(m_StopSupportLanding-world.Translation()).Dot(right);
        m_StopSupportLanding+=right*(std::max)(0.f,.80f-side);
        Vector3 forward=Vector3::TransformNormal(Vector3::UnitZ,world);forward.y=0;forward.Normalize();
        if(forward.Dot(m_StopEndFoot[0]-m_StopEndFoot[1])<0)forward=-forward;
        m_StopSupportLanding+=forward*1.0f;        if(m_FootGround.ConstrainFoot)m_StopSupportLanding=m_FootGround.ConstrainFoot(m_StopSupportLanding);
    }
    // In a crossed stance, the first Idle landing can be occupied by the other
    // planted shoe. Land clear of it, move the other foot, then make a short
    // final settling step. A longer bow cannot fix an occupied endpoint.
    Vector3 landing=m_StopEndFoot[1-m_StopSupport]-m_StopSupportLanding;landing.y=0;
    const float separation=landing.Length();
    m_StopHasRecoveryStep=separation<.576f;m_StopTemporaryLanding={};
    if(m_StopHasRecoveryStep){
        if(separation>1e-5f)landing/=separation;
        else{landing=Vector3::TransformNormal(Vector3::UnitX,world);landing.Normalize();if(1-m_StopSupport)landing=-landing;}
        m_StopTemporaryLanding=landing*(.96f-separation);
    }
    if(preserveUpperBlend)
    {
        // The action can advance the actor on its last frame before Idle is
        // selected. Keep the visible hips and feet together at step entry.
        const int parent=m_Nodes[m_StopHips].Parent;
        const Matrix parentWorld=parent>=0?m_StopSourceModel[parent]*world:m_GlobalInverseTransform*world;
        m_StopSource[m_StopHips]=DecomposeLocalPose(m_StopSourceModel[m_StopHips]*startWorld*parentWorld.Invert());

        const auto kneeAngle=[](Vector3 upper,Vector3 lower){
            upper.Normalize();lower.Normalize();
            return std::acos(std::clamp(upper.Dot(lower),-1.f,1.f));
        };
        for(int side=0;side<2;++side)
        {
            const int upper=m_StopJoint[side][0];
            const Vector3 startHip=Vector3::Transform(m_StopSourceModel[upper].Translation(),startWorld);
            const Vector3 endHip=Vector3::Transform(m_StopTargetModel[upper].Translation(),world);
            m_StopStartKneeAngle[side]=kneeAngle(startHip-m_StopStartKnee[side],m_StopStartFoot[side]-m_StopStartKnee[side]);
            m_StopEndKneeAngle[side]=kneeAngle(endHip-m_StopEndKnee[side],m_StopEndFoot[side]-m_StopEndKnee[side]);
        }

        const int first=1-m_StopSupport;
        if(m_StopHasRecoveryStep)
        {
            m_StopFootLift[first]=(std::max)(.24f,m_StopFootLift[first]);
            m_StopFirstStepDuration=(std::max)(.23f,m_StopFirstStepDuration);
            m_StopSecondStepStart=m_StopInitialDuration+m_StopFirstStepDuration;
        }
        Vector3 left=Vector3::TransformNormal(m_StopTargetModel[m_StopJoint[0][0]].Translation()-
            m_StopTargetModel[m_StopJoint[1][0]].Translation(),world);
        left.y=0;left.Normalize();
        for(int side=0;side<2;++side)
        {
            const Vector3 destination=m_StopEndFoot[side]+(side==first?m_StopTemporaryLanding:Vector3::Zero);
            const Vector3 support=side==first?m_StopSupportLanding:m_StopEndFoot[first]+m_StopTemporaryLanding;
            Vector3 path=destination-m_StopStartFoot[side];path.y=0;
            if(path.LengthSquared()<.0025f)continue;
            const float progress=(support-m_StopStartFoot[side]).Dot(path)/path.LengthSquared();
            if(progress<=.05f || progress>=.95f)continue;
            Vector3 away=m_StopStartFoot[side]+path*progress-support;away.y=0;
            const float gap=away.Length();
            if(gap>=.62f)continue;
            // Route around the other ankle in the character's anatomical
            // plane. Offsetting the shortest path can clear a crossed stance.
            if(gap>.001f)away/=gap;
            else
            {
                away=Vector3::UnitY.Cross(path);away.Normalize();
                if(away.Dot(left)*(side==0?1.f:-1.f)<0.f)away=-away;
            }
            m_StopStepDetour[side]=away*(std::min)(.85f,(.62f-gap)/(4.f*progress*(1.f-progress)));
        }
    }
    m_StopLastHorizontalShift={};m_StopReturnShift={};m_StopShiftSampleTime=-1.f;
    m_StopElapsed=0;m_StopDuration=m_StopSecondStepStart+m_StopSecondStepDuration+(m_StopHasRecoveryStep?.16f:0.f);m_StopActive=true;return true;
}
void CpuSkinnedMesh::PrepareLocomotionStop(const AnimationClip* clip,float deltaTime)
{
    m_StopOverrides.clear();m_StopSupporting[0]=m_StopSupporting[1]=false;m_StopError[0]=m_StopError[1]=0;
    if(!m_StopActive || !clip || clip->Name!="Idle" || m_StopSource.size()!=m_Nodes.size()){CancelLocomotionStop();return;}
    const Matrix world=m_FootGround.ModelToWorld,inverseWorld=world.Invert();
    // A changing actor transform cannot be hidden by foot placement. Return to
    // ordinary animation on rotation/translation instead of delaying controls.
    Vector3 a=Vector3::TransformNormal(Vector3::UnitZ,world),b=Vector3::TransformNormal(Vector3::UnitZ,m_StopWorld);a.Normalize();b.Normalize();
    if(a.Dot(b)<.998f || Vector3::Distance(world.Translation(),m_StopWorld.Translation())>.035f)
    {
        if(m_StopPreserveUpperBlend && deltaTime>0.f && m_PreviousLocalPose.size()==m_Nodes.size())
        {
            // The preceding pose helpers may have sampled the raw Idle. The
            // frame-start history still contains the pose actually displayed.
            m_CurrentLocalPose=m_PreviousLocalPose;
            BlendFromCurrentPose(.10f);
        }
        CancelLocomotionStop();
        return;
    }
    const float t=m_StopElapsed;
    if(m_StopPreserveUpperBlend && t>=m_StopDuration && (!m_IsBlending || GetBlendRate()>=1.f))
    {
        CancelLocomotionStop();
        return;
    }
    auto smooth=[](float u){u=std::clamp(u,0.f,1.f);return u*u*u*(u*(u*6-15)+10);};
    const bool crossedLeftReturn=!m_StopPreserveUpperBlend && m_StopFirstStepDuration<.28f;
    const float settled=m_StopSecondStepStart+m_StopSecondStepDuration;
    const float body=crossedLeftReturn?smooth((t-.06f)/.32f):smooth(t/settled);
    const float recoveryDuration=m_StopHasRecoveryStep?.16f:0.f;
    // Keep the support weight shift while the other foot lands, then return
    // along the next step's quintic curve. A freshly computed minimum reach
    // correction alone can disappear in two frames when support starts moving.
    if(t>=m_StopSecondStepStart && m_StopShiftSampleTime<m_StopSecondStepStart)m_StopReturnShift=m_StopLastHorizontalShift;
    if(m_StopHasRecoveryStep && t>=settled && m_StopShiftSampleTime<settled)m_StopReturnShift=m_StopLastHorizontalShift;
    const bool finalReturn=m_StopHasRecoveryStep && t>=settled;
    const Vector3 returnEnvelope=t>=m_StopSecondStepStart?m_StopReturnShift*(1-smooth((t-(finalReturn?settled:m_StopSecondStepStart))/(finalReturn?.16f:m_StopSecondStepDuration))):Vector3::Zero;
    // Legacy gait stops use one clock for the entire body. Action returns
    // keep the ordinary upper-body fade and adjust only the hips and legs.
    const bool sampling=m_SamplingFootBase;m_StopSampling=true;m_SamplingFootBase=true;
    UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
    const auto targetPose=m_CurrentLocalPose;
    m_SamplingFootBase=sampling;m_StopSampling=false;
    if(m_StopPreserveUpperBlend)
    {
        m_StopOverrides[m_StopHips]=BlendLocalPose(m_StopSource[m_StopHips],targetPose[m_StopHips],body);
        for(const auto& leg:m_StopJoint)
            for(const int node:leg)
                m_StopOverrides[node]=BlendLocalPose(m_StopSource[node],targetPose[node],body);
    }
    else
    {
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n)
            m_StopOverrides[n]=BlendLocalPose(m_StopSource[n],targetPose[n],body);
    }
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};evaluate();
    Vector3 targets[2],poles[2];Quaternion rotations[2];float floors[2]{},reachCosine[2]{};
    for(int side=0;side<2;++side){
        const bool first=side!=m_StopSupport;
        const float u=std::clamp((t-(first?m_StopInitialDuration:m_StopSecondStepStart))/(first?m_StopFirstStepDuration:m_StopSecondStepDuration),0.f,1.f),r=smooth(u);
        const float finalStep=std::clamp((t-settled)/.16f,0.f,1.f);
        const float initialGap=m_StopPreserveUpperBlend?m_StopStartGap[side]:(std::max)(0.f,m_StopStartGap[side]);
        targets[side]=Vector3::Lerp(m_StopStartFoot[side],m_StopEndFoot[side],r);
        float travel=r,finalTravel=smooth(finalStep);
        float shoeProgress=r;
        if(m_StopPreserveUpperBlend)
        {
            // Clear the floor before moving a planted shoe. An outgoing run
            // can already have lifted its shoe. End that horizontal arc while
            // there is still clearance, then lower the shoe in place.
            constexpr float clearancePhase=.135f;
            const float takeoff=clearancePhase*(1.f-smooth((initialGap-.035f)/.075f));
            const float airborne=smooth((initialGap-.08f)/.22f);
            const float touchdown=clearancePhase+.18f*airborne;
            travel=smooth((u-takeoff)/(1.f-takeoff-touchdown));
            shoeProgress=r+(travel-r)*airborne;
            finalTravel=smooth((finalStep-clearancePhase)/(1.f-2.f*clearancePhase));
            const Vector3 stride=m_StopEndFoot[side]-m_StopStartFoot[side];
            const Vector3 offset=stride*(travel-r);
            targets[side]+=Vector3(offset.x,0.f,offset.z);

            // Preserve the authored extension at either endpoint. For a long
            // step with the former support shoe, ease the knee into flexion
            // as weight transfers to the other leg, before the shoe swings.
            const float flexedLimit=DirectX::XMConvertToRadians(158.f);
            const float entryExtension=(std::max)(0.f,m_StopStartKneeAngle[side]-flexedLimit)*(1.f-smooth(t/.12f));
            const float exitExtension=(std::max)(0.f,m_StopEndKneeAngle[side]-flexedLimit)*smooth((t-settled-recoveryDuration+.12f)/.12f);
            const float longStep=first?0.f:smooth((std::hypot(stride.x,stride.z)-.60f)/.75f);
            const float tuck=smooth(u/.32f)*(1.f-smooth((u-.46f)/.46f));
            const float angle=flexedLimit+(std::max)(entryExtension,exitExtension)+DirectX::XMConvertToRadians(.25f-18.f*longStep*tuck);
            reachCosine[side]=std::cos(angle);
        }
        if(crossedLeftReturn && first){
            Vector3 forward=Vector3::TransformNormal(Vector3::UnitZ,world);forward.y=0;forward.Normalize();
            Vector3 delta=m_StopEndFoot[side]-m_StopStartFoot[side];delta.y=0;
            const Vector3 along=forward*delta.Dot(forward),across=delta-along;
            targets[side]=m_StopStartFoot[side]+along*smooth(u/.60f)+across*smooth(u/.60f);
            targets[side].y=m_StopStartFoot[side].y+(m_StopEndFoot[side].y-m_StopStartFoot[side].y)*r;
        }        if(crossedLeftReturn && side==m_StopSupport){
            targets[side]=Vector3::Lerp(m_StopSupportLanding,m_StopEndFoot[side],r);
            if(t<m_StopInitialDuration)targets[side]=Vector3::Lerp(m_StopStartFoot[side],m_StopSupportLanding,smooth(t/m_StopInitialDuration));
        }
        if(m_StopHasRecoveryStep && first)targets[side]+=m_StopTemporaryLanding*(travel*(1.f-finalTravel));
        const float rotationProgress=crossedLeftReturn && side==m_StopSupport?(std::max)(r,smooth(t/m_StopInitialDuration)):shoeProgress;
        rotations[side]=Quaternion::Slerp(m_StopStartRotation[side],m_StopEndRotation[side],rotationProgress);
        // Interpolate unit bend directions, not absolute knee positions. An
        // interpolated knee point can cross the current hip-ankle axis and flip
        // the IK solution by 180 degrees while the planted foot remains exact.
        const Vector3 from=m_StopStartPole[side],to=m_StopEndPole[side];
        const float dot=std::clamp(from.Dot(to),-1.f,1.f),angle=std::acos(dot);
        if(dot>.999f)poles[side]=Vector3::Lerp(from,to,body);
        else if(dot<-.999f){
            Vector3 axis=from.Cross(Vector3::UnitY);if(axis.LengthSquared()<1e-8f)axis=from.Cross(Vector3::UnitX);axis.Normalize();
            poles[side]=Vector3::TransformNormal(from,Matrix::CreateFromAxisAngle(axis,angle*body));
        }else poles[side]=(from*std::sin((1-body)*angle)+to*std::sin(body*angle))/std::sin(angle);
        poles[side].Normalize();
        const auto liftCurve=[&](float time){
            if(m_StopPreserveUpperBlend)
            {
                const float phase=smooth(time);
                return 4.f*phase*(1.f-phase);
            }
            return 16.f*time*time*(1.f-time)*(1.f-time);
        };
        const float clearance=m_StopPreserveUpperBlend?(std::max)(0.f,m_StopFootLift[side]-.55f*(std::max)(0.f,initialGap)):.60f;
        const float lift=liftCurve(u)*clearance+
            (m_StopHasRecoveryStep && first?liftCurve(finalStep)*.192f:0.f);
        floors[side]=m_StopGround[side]+(1-r)*initialGap+lift;
        if(side==m_StopSupport && t<m_StopSecondStepStart)floors[side]=m_StopGround[side]+initialGap*(1-smooth(t/m_StopInitialDuration));
        // Idle itself has a <.01-unit sole offset; retain that exact endpoint
        // only after landing so releasing the layer cannot create a new pop.
        floors[side]+=r*m_StopEndGap[side];
        if(m_StopPreserveUpperBlend)
        {
            targets[side]+=m_StopStepDetour[side]*(4.f*travel*(1.f-travel));
            if(m_FootGround.ConstrainFoot && travel>0.f)
                targets[side]=m_FootGround.ConstrainFoot(targets[side]);
        }
        else
        {
            Vector3 outward=Vector3::TransformNormal(Vector3::UnitX,world);outward.Normalize();
            const float startingWidth=(m_StopStartFoot[0]-m_StopStartFoot[1]).Dot(outward);
            const float bow=crossedLeftReturn?0.f:startingWidth<.50f?1.076f:.20f;
            targets[side]+=outward*((side?-1.f:1.f)*bow*16*u*u*(1-u)*(1-u));
        }
        m_StopSupporting[side]=(first?((crossedLeftReturn && t<=m_StopInitialDuration) || t>=m_StopInitialDuration+m_StopFirstStepDuration):(t>=m_StopInitialDuration && t<=m_StopSecondStepStart)) || t>=m_StopDuration;
        if(m_StopPreserveUpperBlend && !first && t<m_StopInitialDuration && m_StopStartGap[side]<=.08f)
            m_StopSupporting[side]=true;
        if(m_StopHasRecoveryStep){
            if(first && t>=settled && t<m_StopDuration)m_StopSupporting[side]=false;
            if(!first && t>=settled)m_StopSupporting[side]=true;
        }
        // Toe articulation is part of the planted foot, not the pelvis blend.
        const std::string prefix=side?"mixamorig:RightToe":"mixamorig:LeftToe";
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name.starts_with(prefix))m_StopOverrides[n]=BlendLocalPose(m_StopSource[n],m_StopTarget[n],shoeProgress);
    }
    evaluate();
    const auto availableReach=[&](int side,float upper,float lower){
        if(!m_StopPreserveUpperBlend)return (upper+lower)*.999f;
        return std::sqrt((std::max)(0.f,upper*upper+lower*lower-2.f*upper*lower*reachCosine[side]));
    };
    auto align=[&](int node,Vector3 from,Vector3 to){
        const Matrix inverse=m_NodeModelTransforms[node].Invert();from=Vector3::TransformNormal(from,inverse);to=Vector3::TransformNormal(to,inverse);
        if(from.LengthSquared()<1e-10f || to.LengthSquared()<1e-10f)return;
        from.Normalize();to.Normalize();Vector3 axis=from.Cross(to);float dot=std::clamp(from.Dot(to),-1.f,1.f);
        if(axis.LengthSquared()<1e-10f)return;axis.Normalize();
        auto pose=m_CurrentLocalPose[node];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(axis,std::acos(dot))*Matrix::CreateFromQuaternion(pose.Rotation));pose.Rotation.Normalize();
        m_StopOverrides[node]=pose;evaluate();
    };
    auto solve=[&](int side){
        const int upper=m_StopJoint[side][0],lower=m_StopJoint[side][1],foot=m_StopJoint[side][2];
        const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower),ankle=GetNodeModelPosition(foot);
        const Vector3 target=Vector3::Transform(targets[side],inverseWorld);
        const float lenA=Vector3::Distance(hip,knee),lenB=Vector3::Distance(knee,ankle),epsilon=(lenA+lenB)*1e-6f;
        Vector3 axis=target-hip;if(axis.LengthSquared()<1e-8f)return;
        const float distance=std::clamp(axis.Length(),std::abs(lenA-lenB)+epsilon,lenA+lenB-epsilon);axis.Normalize();
        Vector3 pole=Vector3::TransformNormal(poles[side],inverseWorld);pole-=axis*pole.Dot(axis);
        if(pole.LengthSquared()<1e-6f){pole=Vector3::TransformNormal(m_StopPreviousPole[side],inverseWorld);pole-=axis*pole.Dot(axis);}
        if(pole.LengthSquared()<1e-8f)pole=knee-hip-axis*(knee-hip).Dot(axis);
        if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitZ-axis*axis.z;
        pole.Normalize();m_StopPreviousPole[side]=Vector3::TransformNormal(pole,world);m_StopPreviousPole[side].Normalize();
        const float projection=(lenA*lenA-lenB*lenB+distance*distance)/(2*distance);
        const Vector3 kneeTarget=hip+axis*projection+pole*std::sqrt((std::max)(0.f,lenA*lenA-projection*projection));
        align(upper,knee-hip,kneeTarget-hip);
        const Vector3 changedKnee=GetNodeModelPosition(lower);align(lower,GetNodeModelPosition(foot)-changedKnee,hip+axis*distance-changedKnee);
        Vector3 scale,position;Quaternion parentRotation;(m_NodeModelTransforms[lower]*world).Decompose(scale,parentRotation,position);
        auto pose=m_CurrentLocalPose[foot];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(rotations[side])*Matrix::CreateFromQuaternion(parentRotation).Invert());pose.Rotation.Normalize();m_StopOverrides[foot]=pose;evaluate();
    };
    const LocalBonePose baseHipsPose=m_StopOverrides[m_StopHips];
    Vector3 solvedHorizontalShift{};
    // The first solve orients each shoe. Correct against its actual weighted
    // mesh minimum, then solve again. Rigid segment lengths are never stretched.
    for(int iteration=0;iteration<3;++iteration){
        for(int side=0;side<2;++side){solve(side);const float height=GetFootMinimumWorldHeight(side,world);if(std::isfinite(height))targets[side].y+=floors[side]-height;}
        // Move the pelvis toward reachable support before lowering it. The
        // minimum horizontal correction is a projection into both leg reach
        // disks; fixed feet, actor position and rigid segment lengths remain.
        // Recompute from the original blended hips each pass (no accumulation).
        m_StopOverrides[m_StopHips]=baseHipsPose;evaluate();
        Vector3 horizontalShift=returnEnvelope;
        for(int projection=0;projection<8;++projection){
            for(int side=0;side<2;++side){
                const Vector3 hip=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][0]),world);
                const Vector3 knee=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][1]),world),foot=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][2]),world);
                const float reach=availableReach(side,Vector3::Distance(hip,knee),Vector3::Distance(knee,foot));
                const float vertical=hip.y-targets[side].y;
                const float radius=std::sqrt((std::max)(0.f,reach*reach-vertical*vertical));
                Vector3 difference=targets[side]-hip-horizontalShift;difference.y=0;const float length=difference.Length();
                if(length>radius && length>1e-6f)horizontalShift+=difference*(1-radius/length);
            }
            const float length=horizontalShift.Length();if(length>.384f)horizontalShift*=.384f/length;
        }
        solvedHorizontalShift=horizontalShift;
        if(horizontalShift.LengthSquared()>1e-12f){
            auto pose=baseHipsPose;const int parent=m_Nodes[m_StopHips].Parent;
            const Matrix parentWorld=parent>=0?m_NodeModelTransforms[parent]*world:world;
            pose.Position+=Vector3::TransformNormal(horizontalShift,parentWorld.Invert());m_StopOverrides[m_StopHips]=pose;evaluate();
        }
        // Lower the pelvis only if an anchored foot would otherwise exceed the
        // chain's reach. This is a world-space height change, not leg scaling.
        float lowerBy=0;
        for(int side=0;side<2;++side){
            const Vector3 hip=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][0]),world);
            const Vector3 knee=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][1]),world),foot=Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][2]),world);
            const float reach=availableReach(side,Vector3::Distance(hip,knee),Vector3::Distance(knee,foot));
            const Vector3 difference=targets[side]-hip;const float horizontal=difference.x*difference.x+difference.z*difference.z;
            if(horizontal<reach*reach && hip.y>targets[side].y)lowerBy=(std::max)(lowerBy,hip.y-targets[side].y-std::sqrt(reach*reach-horizontal));
        }
        if(lowerBy>0){
            auto pose=m_StopOverrides[m_StopHips];const int parent=m_Nodes[m_StopHips].Parent;
            Matrix parentWorld=parent>=0?m_NodeModelTransforms[parent]*world:world;
            pose.Position+=Vector3::TransformNormal(Vector3(0,-lowerBy,0),parentWorld.Invert());m_StopOverrides[m_StopHips]=pose;evaluate();
        }
    }
    for(int side=0;side<2;++side){solve(side);m_StopError[side]=Vector3::Distance(Vector3::Transform(GetNodeModelPosition(m_StopJoint[side][2]),world),targets[side]);}
    m_StopLastHorizontalShift=solvedHorizontalShift;m_StopShiftSampleTime=t;
    if(!m_StopPreserveUpperBlend && t>=m_StopDuration)m_StopActive=false;
    else m_StopElapsed=(std::min)(m_StopDuration,m_StopElapsed+(std::max)(0.f,deltaTime));
}
#else
bool CpuSkinnedMesh::BeginLocomotionStop(const Matrix&, bool, float) { return false; }
#endif
