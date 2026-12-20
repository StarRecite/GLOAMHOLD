// Attack01's measured Mixamo rig only. This is a small authored step profile,
// solved with two rigid leg segments; it is not an ankle translation/scale edit.
void CpuSkinnedMesh::PrepareAttack1Body(const AnimationClip* clip)
{
    const auto& p = m_Attack1Body;
    auto smooth = [](float x) { x=std::clamp(x,0.0f,1.0f); return x*x*(3-2*x); };
    auto index = [&](const char* suffix) {
        const std::string name=std::string("mixamorig:")+suffix;
        for(int i=0;i<static_cast<int>(m_Nodes.size());++i) if(m_Nodes[i].Name==name) return i;
        return -1;
    };
    const int hips=index("Hips"), spine[]={index("Spine"),index("Spine1"),index("Spine2")};
    const int neck=index("Neck"), head=index("Head");
    if(hips<0 || neck<0 || head<0) return;
    for(int n:spine) if(n<0) return;
    auto evaluate = [&] { UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks); };
    const auto turnTorso = [&] {
        const auto turn = [&](int n,float degrees) {
            if(std::fabs(degrees)<0.00001f) return;
            Vector3 axis=Vector3::TransformNormal(p.Up,m_NodeModelTransforms[n].Invert());axis.Normalize();
            m_AttackPoseRotations[n]=Quaternion::CreateFromAxisAngle(axis,DirectX::XMConvertToRadians(degrees));evaluate();
        };
        turn(hips,p.HipDegrees*0.08f);
        turn(spine[0],p.ChestDegrees*0.20f);
        turn(spine[1],p.ChestDegrees*0.32f);
        turn(spine[2],p.ChestDegrees*0.40f);
        turn(neck,-p.ChestDegrees*0.22f);
        turn(head,-p.ChestDegrees*0.33f);
    };
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    if(!p.SolveFootPlacement)
    {
        turnTorso();
        return;
    }
    const int leg[2][3]={{index("LeftUpLeg"),index("LeftLeg"),index("LeftFoot")},
                       {index("RightUpLeg"),index("RightLeg"),index("RightFoot")}};
    const int toe[2]={index("LeftToeBase"),index("RightToeBase")};
    for(int side=0;side<2;++side)
        if(toe[side]<0 || leg[side][0]<0 || leg[side][1]<0 || leg[side][2]<0 ||
           m_Nodes[leg[side][1]].Parent!=leg[side][0] || m_Nodes[leg[side][2]].Parent!=leg[side][1]) return;
    auto rotation = [&](int n) {
        Vector3 scale,translation; Quaternion q;
        m_NodeModelTransforms[n].Decompose(scale,q,translation); q.Normalize(); return q;
    };
    if(!m_Attack1ReferencesReady)
    {
        // Preserve the authored stance and the return pose. Never rewrite the FBX.
        for(int end=0;end<2;++end)
        {
            UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,end?clip->DurationTicks:0);
            if(!end) m_AttackPelvisStartHeight=GetNodeModelPosition(hips).Dot(p.Up);
            for(int side=0;side<2;++side)
            {
                const auto h=GetNodeModelPosition(leg[side][0]), k=GetNodeModelPosition(leg[side][1]);
                const auto f=GetNodeModelPosition(leg[side][2]);
                Vector3 axis=f-h; axis.Normalize();
                Vector3 pole=k-h-axis*(k-h).Dot(axis); pole.Normalize();
                if(end) { m_AttackFeetEnd[side]=f;m_AttackEndRotation[side]=rotation(leg[side][2]);m_AttackEndPole[side]=pole;m_AttackToeEndRotation[side]=m_CurrentLocalPose[toe[side]].Rotation; }
                else { m_AttackFeetStart[side]=f;m_AttackFeetRotation[side]=rotation(leg[side][2]);m_AttackKneePole[side]=pole;m_AttackToeStartRotation[side]=m_CurrentLocalPose[toe[side]].Rotation; }
            }
        }
        m_Attack1ReferencesReady=true;
        evaluate();
    }
    m_AttackPelvisIndex=hips;
    const Vector3 up=p.Up, forward=p.Forward;
    const Vector3 left=forward.Cross(up);
    const Vector3 rightStart=m_AttackFeetStart[1];
    const Vector3 landing=p.SupportTransfer?rightStart+p.AnchorForward*(p.LandingForward-rightStart.Dot(p.AnchorForward)):
        rightStart+forward*((p.Travel+p.StepLead-rightStart.Dot(forward))*p.TravelRatio);
    float plant=p.StepPlant;
    if(p.SupportTransfer)
    {
        const Vector3 h=GetNodeModelPosition(leg[1][0]),k=GetNodeModelPosition(leg[1][1]),f=GetNodeModelPosition(leg[1][2]);
        const float chain=Vector3::Distance(h,k)+Vector3::Distance(k,f);
        // A long stride needs a longer swing than the requested earliest plant.
        // With the measured rig, the original 1.25 m stride planted at 60% while
        // the actor was still behind it, forcing a sudden 16-18 cm pelvis drop.
        // Keep the saved plant setting as the lower bound; scale the required
        // airborne interval by stride / two leg lengths and finish during Active.
        const float stridePlant=Vector3::Distance(rightStart,landing)/((std::max)(chain,0.001f)*2.0f);
        plant=(std::max)(plant,std::clamp(stridePlant,p.StepStart+0.10f,0.90f));
    }
    const float step=smooth((p.Swing-p.StepStart)/(std::max)(plant-p.StepStart,0.05f));
    const float raise=smooth(p.Raise);
    const float recovery=p.SupportTransfer?smooth((p.Recovery-p.LeftSupportEnd)/(0.98f-p.LeftSupportEnd)):smooth(p.Recovery/0.70f);
    const float transfer=p.Phase==0 ? 0.0f : p.SupportTransfer?step:smooth(p.Swing/p.StepPlant);
    const float bodyWeight=p.Phase==2 ? 1-recovery : raise;
    // The pelvis and stepping foot share one progress curve. Driving the pelvis
    // from the sharply accelerated actor travel used to add 14 cm of local hip
    // advance to an 8 cm actor step in a single 60 Hz frame. This visual shift
    // does not change the actor trajectory, attack timing, or planted anchors.
    float advance=p.HipShift*transfer*bodyWeight*p.TravelRatio;
    if(p.SupportTransfer && p.TravelRatio<0.999f)
    {
        const Vector3 landing=Vector3::Transform(p.AnchorForward*p.LandingForward,p.AnchorToModel);
        advance=(std::min)(advance,(std::max)(0.0f,(landing-GetNodeModelPosition(hips)).Dot(forward)-p.StepLead*0.20f));
    }
    // The source clip crouches deeply here. Maintain a supported pelvis height
    // as actual actor travel transfers weight, instead of scripting a knee angle.
    const float height=p.SupportTransfer?(std::max)(0.0f,m_AttackPelvisStartHeight+p.PelvisHeight-GetNodeModelPosition(hips).Dot(up))*transfer*bodyWeight*p.TravelRatio:0;
    const Vector3 hipOffset=left*(0.5f-0.8f*transfer)*p.HipSideShift*bodyWeight*p.TravelRatio+forward*advance+up*height;
    const int parent=m_Nodes[hips].Parent;
    m_AttackPelvisOffset=parent>=0 ? Vector3::TransformNormal(hipOffset,m_NodeModelTransforms[parent].Invert()) : hipOffset;
    evaluate();
    // The shares sum to one. Hip motion leads the chest slightly at release.
    turnTorso();

    const float leftReturn=p.Phase==2 ? (p.SupportTransfer?smooth((p.Recovery-p.LeftSupportEnd)/(0.65f-p.LeftSupportEnd)):smooth(p.Recovery/0.23f)) : 0;
    const float rightReturn=p.Phase==2 ? (p.SupportTransfer?smooth((p.Recovery-0.52f)/0.45f):smooth((p.Recovery-0.23f)/0.45f)) : 0;
    Vector3 target[2]={Vector3::Transform(m_AttackFeetStart[0],p.AnchorToModel),
        Vector3::Transform(Vector3::Lerp(rightStart,landing,step),p.AnchorToModel)};
    m_AttackStrideModelUnits=(landing-rightStart).Dot(p.AnchorForward);
    m_AttackContacts[0]=Vector3::Transform(m_AttackFeetStart[0]-up*m_AttackFeetStart[0].Dot(up),p.AnchorToModel);
    m_AttackContacts[1]=Vector3::Transform(landing-up*landing.Dot(up),p.AnchorToModel);
    m_AttackSupporting[0]=leftReturn<=0;
    m_AttackSupporting[1]=step>=0.99999f && rightReturn<=0;
    if(p.Phase==1) target[1]+=up*(p.StepLift*std::sin(DirectX::XM_PI*step));
    if(p.Phase==2)
    {
        target[0]=Vector3::Lerp(target[0],m_AttackFeetEnd[0],leftReturn)+up*(p.StepLift*0.45f*std::sin(DirectX::XM_PI*leftReturn));
        target[1]=Vector3::Lerp(target[1],m_AttackFeetEnd[1],rightReturn)+up*(p.StepLift*0.8f*std::sin(DirectX::XM_PI*rightReturn));
    }
    if(p.SupportTransfer)
    {
        // Keep both rigid chains reachable with a bent-knee margin. Lower the
        // pelvis only as much as geometry requires, never stretch a leg or move
        // its planted target to hide an unreachable solve.
        float lowerPelvis=0;
        for(int side=0;side<2;++side)
        {
            const Vector3 h=GetNodeModelPosition(leg[side][0]),k=GetNodeModelPosition(leg[side][1]),f=GetNodeModelPosition(leg[side][2]);
            const float reach=(Vector3::Distance(h,k)+Vector3::Distance(k,f))*0.975f;
            Vector3 flat=h-target[side];flat-=up*flat.Dot(up);
            const float top=target[side].Dot(up)+std::sqrt((std::max)(0.0f,reach*reach-flat.LengthSquared()));
            lowerPelvis=(std::max)(lowerPelvis,h.Dot(up)-top);
        }
        if(lowerPelvis>0)
        {
            m_AttackPelvisOffset-=parent>=0?Vector3::TransformNormal(up*lowerPelvis,m_NodeModelTransforms[parent].Invert()):up*lowerPelvis;
            evaluate();
        }
    }
    Vector3 dummyScale,dummyTranslation; Quaternion anchorRotation;
    Matrix anchor=p.AnchorToModel;
    anchor.Decompose(dummyScale,anchorRotation,dummyTranslation);
    auto align = [&](int n,const Vector3& fromModel,const Vector3& toModel) {
        const Matrix inverse=m_NodeModelTransforms[n].Invert();
        Vector3 a=Vector3::TransformNormal(fromModel,inverse),b=Vector3::TransformNormal(toModel,inverse);
        if(a.LengthSquared()<0.000001f || b.LengthSquared()<0.000001f) return;
        a.Normalize();b.Normalize();Vector3 axis=a.Cross(b);
        if(axis.LengthSquared()<0.00000001f) return;
        axis.Normalize();
        m_AttackPoseRotations[n]=Quaternion::CreateFromAxisAngle(axis,std::acos(std::clamp(a.Dot(b),-1.0f,1.0f)));
        evaluate();
    };
    for(int side=0;side<2;++side)
    {
        const int h=leg[side][0],k=leg[side][1],f=leg[side][2];
        const Vector3 hip=GetNodeModelPosition(h);
        const float upper=Vector3::Distance(hip,GetNodeModelPosition(k));
        const float lower=Vector3::Distance(GetNodeModelPosition(k),GetNodeModelPosition(f));
        Vector3 axis=target[side]-hip;
        const float distance=std::clamp(axis.Length(),std::fabs(upper-lower)+0.01f,(upper+lower)*0.985f);
        if(axis.LengthSquared()<0.000001f) continue;
        axis.Normalize();
        Vector3 pole=Vector3::TransformNormal(m_AttackKneePole[side],p.AnchorToModel);
        if(side==1) pole=Vector3::Lerp(pole,forward+left*-0.12f,step);
        pole=Vector3::Lerp(pole,m_AttackEndPole[side],side==0?leftReturn:rightReturn);
        // Keep the two armoured knees in separate lanes during the supported
        // return. The ankle anchors and rigid segment lengths remain intact.
        if(p.Phase==2 && GetClipSourcePath("Attack01").find("Player_CombatContact_")!=std::string::npos)
            pole+=left*((side==0?1.f:-1.f)*.45f*smooth(p.Recovery/.16f)*(1-smooth((p.Recovery-.80f)/.20f)));
        pole-=axis*pole.Dot(axis);
        if(pole.LengthSquared()<0.00001f) pole=left*(side==0?1.0f:-1.0f);
        pole.Normalize();
        const float a=(upper*upper-lower*lower+distance*distance)/(2*distance);
        const float b=std::sqrt((std::max)(0.0f,upper*upper-a*a));
        const Vector3 knee=hip+axis*a+pole*b, ankle=hip+axis*distance;
        align(h,GetNodeModelPosition(k)-hip,knee-hip);
        const auto newKnee=GetNodeModelPosition(k);
        align(k,GetNodeModelPosition(f)-newKnee,ankle-newKnee);
        m_Attack1FootError=(std::max)(m_Attack1FootError,Vector3::Distance(GetNodeModelPosition(f),target[side]));

        Matrix desired=Matrix::CreateFromQuaternion(m_AttackFeetRotation[side])*Matrix::CreateFromQuaternion(anchorRotation);
        if(side==1)
        {
            // Turn the original outward-facing right toe toward the attack as it lifts.
            Vector3 toeDirection=GetNodeModelPosition(toe[side])-GetNodeModelPosition(f);
            // Derive the authored toe direction from the cached foot frame, not the solved knee.
            toeDirection=Vector3::TransformNormal(m_Nodes[toe[side]].LocalTransform.Translation(),desired);
            toeDirection-=up*toeDirection.Dot(up);toeDirection.Normalize();
            const float angle=std::atan2(toeDirection.Cross(forward).Dot(up),toeDirection.Dot(forward));
            desired*=Matrix::CreateFromAxisAngle(up,angle*step);
        }
        Quaternion desiredQ=Quaternion::CreateFromRotationMatrix(desired);
        desiredQ=Quaternion::Slerp(desiredQ,m_AttackEndRotation[side],side==0?leftReturn:rightReturn);
        const Matrix parentRotation=Matrix::CreateFromQuaternion(rotation(k));
        const Matrix baseLocal=Matrix::CreateFromQuaternion(m_CurrentLocalPose[f].Rotation);
        const Matrix offset=Matrix::CreateFromQuaternion(desiredQ)*parentRotation.Invert()*baseLocal.Invert();
        m_AttackPoseRotations[f]=Quaternion::CreateFromRotationMatrix(offset);
        evaluate();
        if(p.SupportTransfer)
        {
            // The original left-forward clip rolls its toes during the crouch.
            // With our planted ankle, retain the measured flat contact shape;
            // blend back to the authored toe only with the return step.
            const auto toeQ=Quaternion::Slerp(m_AttackToeStartRotation[side],m_AttackToeEndRotation[side],side==0?leftReturn:rightReturn);
            const Matrix toeBase=Matrix::CreateFromQuaternion(m_CurrentLocalPose[toe[side]].Rotation);
            m_AttackPoseRotations[toe[side]]=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(toeQ)*toeBase.Invert());
            evaluate();
        }
    }
#else
    turnTorso();
#endif
}
