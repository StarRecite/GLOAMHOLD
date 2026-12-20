// Constrain the displayed Hit crossfade, after local-pose blending. End-point
// clips can both be grounded while their interpolated leg chain cuts the floor.
// Only a below-floor shoe moves vertically; actor, pelvis and timing are intact.
void CpuSkinnedMesh::PrepareHitGrounding(const AnimationClip* clip)
{
    m_HitGroundOverrides.clear();
    const auto& cfg=m_FootGround;
    if(!clip || !cfg.HitTransitionEnabled || !cfg.Probe || !m_IsBlending ||
       m_CrossFadeMethod==0 || (m_CurrentClipName!="Hit" && m_PreviousClipName!="Hit") ||
       m_CurrentLocalPose.size()!=m_Nodes.size())return;
    const Matrix world=cfg.ModelToWorld,inverseWorld=world.Invert();
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};
    evaluate();
    for(int side=0;side<2;++side){
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";
        const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot"};
        int joints[3]={-1,-1,-1};
        for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)
            if(m_Nodes[n].Name==names[j]){joints[j]=n;break;}
        const int upper=joints[0],lower=joints[1],foot=joints[2];
        if(upper<0 || lower<0 || foot<0 || m_Nodes[lower].Parent!=upper || m_Nodes[foot].Parent!=lower)continue;
        const Vector3 start=Vector3::Transform(GetNodeModelPosition(foot),world);
        Vector3 floor,normal;
        if(!cfg.Probe(start,floor,normal) || !std::isfinite(floor.LengthSquared()) ||
           !std::isfinite(normal.LengthSquared()) || normal.y<.9f)continue;
        const float minimum=GetFootMinimumWorldHeight(side,world),gap=minimum-floor.y;
        constexpr float maximumLift=.14f;
        // Large offsets/ledges are not this transition correction's domain.
        if(!std::isfinite(gap) || gap>=-1e-5f || gap < -maximumLift)continue;
        Vector3 target=start;target.y+=-gap+1e-4f;
        Vector3 scale,translation;Quaternion shoeRotation;
        (m_NodeModelTransforms[foot]*world).Decompose(scale,shoeRotation,translation);
        const Vector3 originalKnee=GetNodeModelPosition(lower);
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
            pose.Rotation.Normalize();m_HitGroundOverrides[node]=pose;evaluate();
        };
        auto solve=[&]{
            const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower),ankle=GetNodeModelPosition(foot);
            const float a=Vector3::Distance(hip,knee),b=Vector3::Distance(knee,ankle);
            if(a<1e-5f || b<1e-5f)return;
            Vector3 axis=Vector3::Transform(target,inverseWorld)-hip;
            if(!std::isfinite(axis.LengthSquared()) || axis.LengthSquared()<1e-8f)return;
            const float epsilon=(a+b)*1e-6f;
            const float distance=std::clamp(axis.Length(),std::abs(a-b)+epsilon,a+b-epsilon);axis.Normalize();
            Vector3 pole=originalKnee-hip-axis*(originalKnee-hip).Dot(axis);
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
            pose.Rotation.Normalize();m_HitGroundOverrides[foot]=pose;evaluate();
        };
        // Weighted shoe geometry includes toes. Verify its true minimum after
        // each rigid-chain solve; at most three bounded vertical refinements.
        for(int iteration=0;iteration<3;++iteration){
            target.y=std::clamp(target.y,start.y,start.y+maximumLift);solve();
            const float height=GetFootMinimumWorldHeight(side,world);
            if(!std::isfinite(height) || height>=floor.y-1e-5f)break;
            target.y+=floor.y-height+1e-4f;
        }
    }
}
