// Displayed main-model pose adaptation to height differences beneath each shoe.
// Preserve authored swing height, actor root, clocks and rigid leg lengths.
// Healthy flat-ground poses remain unchanged. Existing penetrations are lifted.
// This layer runs after stops/action crossfades.
void CpuSkinnedMesh::PrepareTerrainContact(const AnimationClip* clip)
{
    const auto& cfg=m_FootGround;
    if(!clip || !cfg.TerrainEnabled || !cfg.Probe){m_TerrainAnchorClip.clear();m_TerrainAnchorValid[0]=m_TerrainAnchorValid[1]=false;return;}
    const bool anchoredReturn=m_StopActive && m_StopPreserveUpperBlend && m_CurrentClipName=="Idle";
    const bool firstAnchoredReturn=anchoredReturn && m_StopShiftSampleTime<=0.f;
    const bool retargetedIdle=m_CurrentClipName=="Idle" &&
        PlayerAnimationProfile::IsRetargetedIdleSource(GetClipSourcePath(m_CurrentClipName));
    const bool checkWalls=cfg.ConstrainFoot && !cfg.RecoveryTerrainOnly && !firstAnchoredReturn;
    const Matrix world=cfg.ModelToWorld,inverse=world.Invert();
    const float rootHeight=world.Translation().y;
    auto smooth=[](float x){x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);};
    auto quintic=[](float x){x=std::clamp(x,0.f,1.f);return x*x*x*(x*(x*6-15)+10);};
    const auto stopStepPhase=[&](int side){
        const float t=anchoredReturn?m_StopShiftSampleTime:(std::max)(0.f,m_StopElapsed-m_PoseEvaluationDeltaSec);
        return side==m_StopSupport?(t-m_StopSecondStepStart)/m_StopSecondStepDuration:
            (t-m_StopInitialDuration)/m_StopFirstStepDuration;
    };
    const auto visitSole=[&](int side,const auto& visit){
        for(size_t vertex:m_FootSoleIndices[side]){
            Vector3 point{};const auto& weights=m_VertexWeights[vertex];
            for(int j=0;j<4;++j)
                if(weights.Weights[j]>0 && weights.BoneIndices[j]>=0 && weights.BoneIndices[j]<static_cast<int>(m_Bones.size()))
                    point+=Vector3::Transform(m_BaseVertices[vertex].position,m_Bones[weights.BoneIndices[j]].FinalMatrix)*weights.Weights[j];
            visit(Vector3::Transform(point,world));
        }
    };
    float destinationWeight=m_IsBlending?GetBlendRate():1.f;
    if(m_IsBlending && m_CrossFadeMethod==2)destinationWeight=smooth(destinationWeight);
    const bool gait=m_CurrentClipName=="Walk" || m_CurrentClipName=="Run" || m_CurrentClipName=="BackwardWalk" || m_CurrentClipName=="BackwardRun" || m_CurrentClipName=="StrafeLeft" || m_CurrentClipName=="StrafeRight" || m_CurrentClipName=="StrafeRunLeft" || m_CurrentClipName=="StrafeRunRight";
    const bool roll=m_CurrentClipName.starts_with("Dodge") || (m_IsBlending && m_PreviousClipName.starts_with("Dodge"));
    if(m_TerrainAnchorClip!=m_CurrentClipName){m_TerrainAnchorClip=m_CurrentClipName;m_TerrainAnchorValid[0]=m_TerrainAnchorValid[1]=false;}
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};
    evaluate();
    const auto authoredModels=m_NodeModelTransforms;
    Vector3 initialSole[2]{},initialGround[2]{},initialNormal[2]{},wallOffset[2]{};bool probed[2]{};
    Vector3 modelUp=Vector3::TransformNormal(Vector3::UnitY,inverse);modelUp.Normalize();
    float pelvisDrop=0;int pelvis=-1;Vector3 pelvisWallOffset{};
    for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name=="mixamorig:Hips")pelvis=n;
    bool rollNearWall=false;
    if(checkWalls){
        // Thigh armour is attached near the hip, so ankle/knee IK alone
        // cannot clear it during hits, guards or folded rolls. Move the pelvis inward;
        // authored world ankle targets and the gameplay actor stay fixed.
        for(const char* name:{"mixamorig:LeftUpLeg","mixamorig:RightUpLeg"})
            for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==name){
                const Vector3 hip=Vector3::Transform(GetNodeModelPosition(n),world);
                const float phase=clip->DurationTicks>0?static_cast<float>(m_CurrentTicks/clip->DurationTicks):0.f;
                const float fold=m_CurrentClipName.starts_with("Dodge")?std::sin(DirectX::XM_PI*std::clamp(phase,0.f,1.f)):0.f;
                const float clearance=.42f+.38f*fold*fold;
                for(const Vector3 margin:{Vector3(clearance,0,0),Vector3(-clearance,0,0),Vector3(0,0,clearance),Vector3(0,0,-clearance)}){
                    const Vector3 delta=cfg.ConstrainFoot(hip+margin)-(hip+margin);
                    for(int axis=0;axis<3;++axis)if(std::abs((&delta.x)[axis])>std::abs((&pelvisWallOffset.x)[axis]))(&pelvisWallOffset.x)[axis]=(&delta.x)[axis];
                }
            }
        const float maxOffset=roll?.65f:.25f;
        if(pelvisWallOffset.Length()>maxOffset)pelvisWallOffset*=maxOffset/pelvisWallOffset.Length();
        // The stop solver is already maintaining both world ankle targets.
        // A separate pelvis push can move a support shoe that skips terrain IK.
        if(anchoredReturn)pelvisWallOffset=Vector3::Zero;
        if(roll){
            const Vector3 center=world.Translation()+Vector3(0,.8f,0);
            for(const Vector3 margin:{Vector3(1.2f,0,0),Vector3(-1.2f,0,0),Vector3(0,0,1.2f),Vector3(0,0,-1.2f)})
                rollNearWall|=Vector3::DistanceSquared(cfg.ConstrainFoot(center+margin),center+margin)>1e-8f;
        }
    }
    for(int side=0;side<2;++side){
        Vector3 sole;if(!GetFootSoleModelPoint(side,modelUp,sole))continue;
        initialSole[side]=Vector3::Transform(sole,world);
        const Vector3 safe=checkWalls?cfg.ConstrainFoot(initialSole[side]):initialSole[side];
        wallOffset[side]=safe-initialSole[side];
        probed[side]=cfg.Probe(safe,initialGround[side],initialNormal[side]);
        if(!probed[side] || initialNormal[side].y<.6f)continue;
        const bool idleReach=anchoredReturn || (retargetedIdle && !m_IsBlending);
        if(cfg.RecoveryTerrainOnly || (!idleReach && (!gait || m_IsBlending || m_StopActive)))continue;
        const float terrainHeight=initialGround[side].y-rootHeight;
        if(std::abs(terrainHeight)>.6f)continue;
        if(std::abs(terrainHeight)<.005f && initialNormal[side].y>.9999f)continue;
        const float lift=terrainHeight*(anchoredReturn?quintic(stopStepPhase(side)):1.f);
        if(idleReach && lift>=0.f)continue;
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";int joint[3]={-1,-1,-1};
        const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot"};
        for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])joint[j]=n;
        if(joint[0]<0 || joint[1]<0 || joint[2]<0)continue;
        const Vector3 hip=GetNodeModelPosition(joint[0]),knee=GetNodeModelPosition(joint[1]),ankle=GetNodeModelPosition(joint[2]);
        // Keep the solved Idle knee bent as the downhill shoe moves lower.
        // Otherwise the second IK pass would straighten a reachable leg to
        // the chain limit and leave the sole floating over the downslope.
        const float reach=idleReach?Vector3::Distance(hip,ankle):
            (Vector3::Distance(hip,knee)+Vector3::Distance(knee,ankle))*.999f;
        const Vector3 delta=ankle+Vector3::TransformNormal(Vector3(0,lift,0),inverse)-hip;
        const float vertical=delta.Dot(modelUp),horizontal=(delta-modelUp*vertical).LengthSquared();
        if(vertical<0 && horizontal<reach*reach){
            const float excess=-vertical-std::sqrt(reach*reach-horizontal);
            if(excess>0)pelvisDrop=(std::max)(pelvisDrop,Vector3::TransformNormal(modelUp*excess,world).Length());
        }
    }
    // Lower only the visual pelvis when a lower tread would otherwise require
    // stretching a leg or dragging its planted ankle toward the actor. Both
    // ankle targets remain in the original world frame. No root/collider move.
    if(pelvisDrop>.3f)pelvisDrop=0;
    if(pelvis>=0 && (pelvisDrop>.001f || pelvisWallOffset.LengthSquared()>1e-8f)){
        const int parent=m_Nodes[pelvis].Parent;
        const Vector3 offset=Vector3::TransformNormal(pelvisWallOffset+Vector3(0,pelvisDrop>.001f?-pelvisDrop-.001f:0.f,0),inverse);
        auto pose=m_CurrentLocalPose[pelvis];pose.Position+=parent>=0?Vector3::TransformNormal(offset,m_NodeModelTransforms[parent].Invert()):offset;
        m_TerrainOverrides[pelvis]=pose;evaluate();
    }
    for(int side=0;side<2;++side){
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";
        const bool originalGait=GetClipSourcePath(m_CurrentClipName).find("Original1010_")!=std::string::npos ||
            GetClipSourcePath(m_CurrentClipName).find("Animations/Anim_Walk")!=std::string::npos ||
            GetClipSourcePath(m_CurrentClipName).find("Animations/Anim_Run")!=std::string::npos;
        const bool running=m_CurrentClipName.find("Run")!=std::string::npos;
        const float duty=running?(originalGait?.36f:m_CurrentClipName.find("Strafe")!=std::string::npos?.32f:.36f):.54f;
        float contact=originalGait?(running?.08f:.12f):0.f;
        if(originalGait && m_CurrentClipName.starts_with("Backward"))contact=1-contact;
        const float phase=LocomotionPhase::ToSourceCycle(
            std::fmod((clip->DurationTicks>0?static_cast<float>(m_CurrentTicks/clip->DurationTicks):0.f)-contact+side*.5f+1.f,1.f),
            originalGait && m_CurrentClipName.starts_with("Backward"));
        const bool directionalBlend=m_IsBlending && originalGait && gait &&
            (m_PreviousClipName.starts_with("Strafe") || m_CurrentClipName.starts_with("Strafe") ||
             m_PreviousClipName.starts_with("Backward") || m_CurrentClipName.starts_with("Backward"));
        // A held guard has two planted shoes. Keep its breathing sway in the
        // pelvis/upper body instead of translating the support ankles.
        const bool heldGuard=m_CurrentClipName=="GuardLoop";
        const bool plantedActionBlend=m_CompactWallAttack && m_IsBlending &&
            (m_PreviousClipName.starts_with("Attack0") || m_PreviousClipName=="GuardCounter") &&
            (m_CurrentClipName.starts_with("Attack0") || m_CurrentClipName=="GuardCounter");
        const bool plantedDefenseBlend=m_IsBlending &&
            (m_PreviousClipName.starts_with("Guard") || m_PreviousClipName=="JustGuardDeflect") &&
            (m_CurrentClipName.starts_with("Guard") || m_CurrentClipName=="JustGuardDeflect");
        const bool plantedBlend=plantedActionBlend || plantedDefenseBlend;
        const bool support=!cfg.RecoveryTerrainOnly &&
            (heldGuard || plantedBlend || (gait && !m_IsBlending && phase>duty*.15f && phase<duty*.75f));
        if(!support)m_TerrainAnchorValid[side]=false;
        int joint[4]={-1,-1,-1,-1};const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot",prefix+"ToeBase"};
        for(int j=0;j<4;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])joint[j]=n;
        const int upper=joint[0],lower=joint[1],foot=joint[2];
        if(upper<0 || lower<0 || foot<0)continue;
        Vector3 up=Vector3::TransformNormal(Vector3::UnitY,inverse);up.Normalize();
        Vector3 sole;if(!GetFootSoleModelPoint(side,up,sole))continue;
        const Vector3 worldSole=initialSole[side];Vector3 ground=initialGround[side],normal=initialNormal[side];
        if(!probed[side] || !std::isfinite(ground.y) || normal.y<.6f)continue;
        float referenceHeight=rootHeight;
        if(m_Attack1Body.Enabled && m_CurrentClipName=="Attack01"){
            // Attack01 holds its soles in the attack-start world frame, then
            // returns each shoe to raw clip space. Its reference plane must
            // follow the same interpolation; using the moving actor's height
            // lifts a planted shoe as the actor travels downhill.
            const auto& attack=m_Attack1Body;
            float returned=0;
            if(attack.Phase==2){
                returned=side ? (attack.SupportTransfer?smooth((attack.Recovery-.52f)/.45f):smooth((attack.Recovery-.23f)/.45f))
                    : (attack.SupportTransfer?smooth((attack.Recovery-attack.LeftSupportEnd)/(.65f-attack.LeftSupportEnd)):smooth(attack.Recovery/.23f));
            }
            const float anchoredHeight=Vector3::Transform(m_AttackContacts[side],world).y;
            referenceHeight=anchoredHeight+(rootHeight-anchoredHeight)*returned;
        }
        const float lift=ground.y-referenceHeight;
        float initialPenetration=0.f;
        if(cfg.RecoveryTerrainOnly || firstAnchoredReturn){
            bool uneven=std::abs(lift)>.005f || normal.y<.9999f;
            visitSole(side,[&](const Vector3& point){
                Vector3 hit,n;
                if(cfg.Probe(point,hit,n) && n.y>=.6f && std::abs(hit.y-rootHeight)<=.6f){
                    uneven|=std::abs(hit.y-rootHeight)>.005f || n.y<.9999f;
                    initialPenetration=(std::max)(initialPenetration,hit.y-point.y);
                }
            });
            if(initialPenetration<=.0001f || (cfg.RecoveryTerrainOnly && !uneven))continue;
        }
        bool boundary=worldSole.y<ground.y-.0001f || wallOffset[side].LengthSquared()>1e-8f || rollNearWall;
        float boundaryLift=std::abs(lift);
        if(std::abs(lift)<.005f && normal.y>.9999f && pelvisDrop<=.001f){
            visitSole(side,[&](const Vector3& point){
                Vector3 hit,n;
                if(checkWalls && Vector3::DistanceSquared(cfg.ConstrainFoot(point),point)>1e-8f)boundary=true;
                if(cfg.Probe(point,hit,n) && std::abs(hit.y-rootHeight)<=.6f){
                    boundaryLift=(std::max)(boundaryLift,std::abs(hit.y-rootHeight));
                    if(std::abs(hit.y-rootHeight)>.005f || hit.y-point.y>.0001f)boundary=true;
                }
            });
            // A level tread still needs a planted anchor. Skipping it here
            // let the right strafe-run shoe slide as the actor approached a
            // wall, and discarded sub-3mm sole penetrations at action exits.
            if(!boundary && !support && checkWalls){
                const Vector3 kneeWorld=Vector3::Transform(GetNodeModelPosition(lower),world);
                const float armourMargin=(gait || m_StopActive) && !roll?.36f:.40f;
                const Vector3 margins[]={Vector3(armourMargin,0,0),Vector3(-armourMargin,0,0),Vector3(0,0,armourMargin),Vector3(0,0,-armourMargin)};
                for(const auto& margin:margins)if(Vector3::DistanceSquared(cfg.ConstrainFoot(kneeWorld+margin),kneeWorld+margin)>1e-8f)boundary=true;
            }
            if(!boundary && !support && m_CurrentClipName!="Walk" && !directionalBlend)continue;
        }
        if(std::abs(lift)>.6f)continue; // No extending legs across unsupported ledges.
        const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower),ankle=GetNodeModelPosition(foot);
        const float a=Vector3::Distance(hip,knee),b=Vector3::Distance(knee,ankle);
        if(a<1e-5f || b<1e-5f)continue;
        Vector3 scale,translation;Quaternion shoe;
        (authoredModels[foot]*world).Decompose(scale,shoe,translation);
        float heightWeight=destinationWeight,rotationWeight=destinationWeight,poleWeight=destinationWeight;
        float swing=gait?smooth((phase-duty)/.06f)*smooth((1-phase)/.06f):(m_IsBlending?4*destinationWeight*(1-destinationWeight):0.f);
        float swingWeight=destinationWeight;
        if(m_StopActive && m_CurrentClipName=="Idle"){
            // Stop has its own source->raw Idle interpolation, after ordinary
            // crossfade. Its source already includes terrain IK. Match its
            // actual per-shoe quintic, not the unrelated clip blend clock.
            const float t=anchoredReturn?m_StopShiftSampleTime:(std::max)(0.f,m_StopElapsed-m_PoseEvaluationDeltaSec);
            const bool first=side!=m_StopSupport;
            const float settled=m_StopSecondStepStart+m_StopSecondStepDuration;
            const float u=std::clamp(stopStepPhase(side),0.f,1.f);
            heightWeight=rotationWeight=quintic(u);poleWeight=quintic(t/settled);
            const float v=std::clamp((t-settled)/.16f,0.f,1.f);
            swing=16*u*u*(1-u)*(1-u)+(m_StopHasRecoveryStep && first?16*v*v*(1-v)*(1-v):0.f);
            swingWeight=1;
        }
        if(cfg.RecoveryTerrainOnly)heightWeight=rotationWeight=poleWeight=swingWeight=0.f;
        // The displayed blend source has already been grounded once. Only
        // the newly introduced target fraction receives another terrain delta.
        const float raise=initialPenetration>0.f?(std::min)(initialPenetration+.001f,.3f):0.f;
        Vector3 target=authoredModels[foot].Translation()+Vector3::TransformNormal(Vector3(0,(ground.y-referenceHeight)*heightWeight+raise,0),inverse);
        if(!anchoredReturn || !m_StopSupporting[side])
            target+=Vector3::TransformNormal(wallOffset[side],inverse);
        Vector3 outward=Vector3::Zero;
        // The hip pair supplies the anatomical lateral direction regardless
        // of actor yaw or the FBX handedness. Give raised armoured shins room.
        const std::string otherName=std::string(side?"mixamorig:Left":"mixamorig:Right")+"UpLeg";
        Vector3 hipCenter=hip;
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==otherName){outward=hip-GetNodeModelPosition(n);hipCenter=(hip+GetNodeModelPosition(n))*.5f;}
        outward-=up*outward.Dot(up);if(outward.LengthSquared()>1e-8f)outward.Normalize();
        const float terrainWeight=std::clamp(boundaryLift/.25f,0.f,1.f);
        if(!anchoredReturn)target+=outward*((a+b)*.06f*terrainWeight*swing*swingWeight);
        if(support && m_TerrainAnchorValid[side]){
            const Vector3 anchor=Vector3::Transform(m_TerrainAnchor[side],inverse);
            const float reach=Vector3::TransformNormal(anchor-target,world).Length();
            if(reach<.6f){
                float weight=(heldGuard || plantedBlend)?1.f:smooth((phase-duty*.15f)/(duty*.1f))*smooth((duty*.75f-phase)/(duty*.1f));
                // Release a moving shoe continuously as its stored plant gets
                // out of reach, instead of releasing full strength at .6.
                // Guard/action plants retain their existing behaviour.
                if(gait){
                    // Healthy level-floor plants keep their original hold.
                    // Terrain release ramps in with the actual height change;
                    // a sloped contact needs it throughout the support window.
                    const float terrainRelease=normal.y<.9999f?1.f:smooth((boundaryLift-.005f)/.02f);
                    weight*=1.f+terrainRelease*(smooth((.6f-reach)/(.6f*.35f))-1.f);
                }
                target=Vector3::Lerp(target,anchor,weight);
            }else m_TerrainAnchorValid[side]=false;
        }
        // On a raised tread, a lifted walking ankle could cross the pelvis
        // mid-plane and send the armoured calf through its neighbour.
        // Match the full-width clearance envelope in the gait-entry solver;
        // do not reintroduce a one-frame lateral push on a short blend.
        const float gaitBlendEdge=directionalBlend?
            smooth(std::clamp((std::min)(GetBlendRate(),1.f-GetBlendRate())/.50f,0.f,1.f)):0.f;
        // Stop already owns an anchored two-step path while the hips turn.
        // A moving hip mid-plane must not push that shoe back into the support calf.
        if(!cfg.RecoveryTerrainOnly && !anchoredReturn && !(m_StopActive && m_StopFirstStepDuration<.28f) && (gait || m_StopActive || m_CurrentClipName=="Idle" || roll)){
            const float lateral=(target-hipCenter).Dot(outward);
            target+=outward*(std::max)(0.f,(a+b)*(roll?.085f:.06f+.04f*gaitBlendEdge)-lateral);
        }
        normal.Normalize();Vector3 tiltAxis=Vector3::UnitY.Cross(normal);
        if(tiltAxis.LengthSquared()>1e-10f){tiltAxis.Normalize();shoe=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(shoe)*Matrix::CreateFromAxisAngle(tiltAxis,std::acos(std::clamp(normal.y,-1.f,1.f))*rotationWeight));}
        Vector3 straightLegHint = Vector3::Zero;
        if (cfg.PreserveAuthoredKneePlane && joint[3] >= 0 && !cfg.RecoveryTerrainOnly && !firstAnchoredReturn)
        {
            Vector3 authoredAxis = authoredModels[foot].Translation() - authoredModels[upper].Translation();
            if (authoredAxis.LengthSquared() > 1e-8f)
            {
                authoredAxis.Normalize();
                const Vector3 thigh = authoredModels[lower].Translation() - authoredModels[upper].Translation();
                const float bend = (thigh - authoredAxis * thigh.Dot(authoredAxis)).Length() / (a + b);
                Vector3 toes = authoredModels[joint[3]].Translation() - authoredModels[foot].Translation();
                toes -= authoredAxis * toes.Dot(authoredAxis);
                if (toes.LengthSquared() > 1e-8f)
                {
                    toes.Normalize();
                    // An almost straight source leg has an unstable bend plane.
                    // Use its toe direction until the authored knee bend becomes clear.
                    straightLegHint = toes * ((a + b) * .20f * (1.0f - smooth((bend - .06f) / .14f)));
                }
            }
        }
        for(int iteration=0;iteration<16;++iteration){
        const Vector3 currentKnee=GetNodeModelPosition(lower),currentAnkle=GetNodeModelPosition(foot);
        Vector3 axis=target-hip;
        const float distance=std::clamp(axis.Length(),std::abs(a-b)+(a+b)*1e-6f,(a+b)*(1-1e-6f));
        if(axis.LengthSquared()<1e-8f)continue;axis.Normalize();
        // Keep the validated side-walk bend plane; extra knee splay made its
        // thigh armour touch the opposite leg on the downhill support frame.
        const float kneeClearance = cfg.PreserveAuthoredKneePlane ? 0.0f :
            m_CurrentClipName=="StrafeRight"?.18f:.28f;
        Vector3 hint=knee-hip+straightLegHint+outward*((a+b)*kneeClearance*terrainWeight*poleWeight);
        Vector3 pole=hint-axis*hint.Dot(axis);
        if(pole.LengthSquared()<1e-8f)continue;pole.Normalize();
        const float along=(a*a-b*b+distance*distance)/(2*distance);
        const float radius=std::sqrt((std::max)(0.f,a*a-along*along));
        const Vector3 circleCenter=hip+axis*along;
        if(checkWalls){
            auto cost=[&](const Vector3& candidate){
                const Vector3 modelPoint=circleCenter+candidate*radius;
                const Vector3 point=Vector3::Transform(modelPoint,world);
                const float armourMargin=(gait || m_StopActive) && !roll?.36f:.40f;
                const Vector3 margins[]={Vector3(armourMargin,0,0),Vector3(-armourMargin,0,0),Vector3(0,0,armourMargin),Vector3(0,0,-armourMargin)};
                float value=0;for(const auto& margin:margins)value+=Vector3::DistanceSquared(cfg.ConstrainFoot(point+margin),point+margin);
                if(gait || m_StopActive || m_CurrentClipName=="Idle" || roll){
                    const float deficit=(std::max)(0.f,(a+b)*(roll?.16f:.10f+.06f*gaitBlendEdge)-(modelPoint-hipCenter).Dot(outward));
                    value+=Vector3::TransformNormal(outward*deficit,world).LengthSquared();
                }
                return value;
            };
            float bestCost=cost(pole);const Vector3 authoredPole=pole;
            // The knee lies on a circle fixed by the two rigid segment lengths.
            // Rotating around that circle changes its bend plane without
            // stretching the shin or pulling an ankle out of its contact.
            for(int step=1;step<=32 && bestCost>1e-8f;++step){
                for(int sign:{-1,1}){
                    const Vector3 candidate=Vector3::TransformNormal(authoredPole,Matrix::CreateFromAxisAngle(axis,sign*DirectX::XM_PI*step/32));
                    const float value=cost(candidate);
                    if(value<bestCost){bestCost=value;pole=candidate;}
                    if(bestCost<=1e-8f)break;
                }
            }
        }
        const Vector3 kneeTarget=circleCenter+pole*radius;
        auto align=[&](int node,Vector3 from,Vector3 to){
            const Matrix inv=m_NodeModelTransforms[node].Invert();
            from=Vector3::TransformNormal(from,inv);to=Vector3::TransformNormal(to,inv);
            if(from.LengthSquared()<1e-8f || to.LengthSquared()<1e-8f)return;
            from.Normalize();to.Normalize();Vector3 rotationAxis=from.Cross(to);
            if(rotationAxis.LengthSquared()<1e-10f)return;rotationAxis.Normalize();
            auto pose=m_CurrentLocalPose[node];
            pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(rotationAxis,std::acos(std::clamp(from.Dot(to),-1.f,1.f)))*Matrix::CreateFromQuaternion(pose.Rotation));
            pose.Rotation.Normalize();m_TerrainOverrides[node]=pose;evaluate();
        };
        align(upper,currentKnee-hip,kneeTarget-hip);
        const Vector3 changedKnee=GetNodeModelPosition(lower);
        align(lower,GetNodeModelPosition(foot)-changedKnee,hip+axis*distance-changedKnee);
        // Tilt the authored shoe with the surface, retaining its heel/toe roll.
        Quaternion parent;(m_NodeModelTransforms[lower]*world).Decompose(scale,parent,translation);
        auto pose=m_CurrentLocalPose[foot];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(shoe)*Matrix::CreateFromQuaternion(parent).Invert());
        pose.Rotation.Normalize();m_TerrainOverrides[foot]=pose;evaluate();
        m_FootGroundAdjusted[side]=true;
        // A shoe can straddle a riser: its centroid may remain on the lower
        // tread while its toe is already above the higher tread. Test actual
        // weighted shoe vertices, rather than lifting against one ankle ray.
        float penetration=0;Vector3 wallCorrection{};
        visitSole(side,[&](const Vector3& point){
            Vector3 hit,n;
            if(checkWalls){
                const Vector3 offset=cfg.ConstrainFoot(point)-point;
                for(int axis=0;axis<3;++axis)if(std::abs((&offset.x)[axis])>std::abs((&wallCorrection.x)[axis]))(&wallCorrection.x)[axis]=(&offset.x)[axis];
            }
            if(cfg.Probe(point,hit,n) && n.y>=.6f && std::abs(hit.y-rootHeight)<=.6f)
                penetration=(std::max)(penetration,hit.y-point.y);
        });
        if(penetration<.0001f && wallCorrection.LengthSquared()<1e-8f)break;
        target+=Vector3::TransformNormal(Vector3(0,(std::min)(penetration+.001f,.3f),0),inverse);
        target+=Vector3::TransformNormal(wallCorrection,inverse);
        }
#if defined(CODEX_RELEASE_COMBAT_QA)
        if(plantedActionBlend && side==0 && std::filesystem::exists("contact-blend-foot-trace.enabled")){
            static std::ofstream trace("ContactBlendTerrain.csv");trace.precision(10);
            const Vector3 wanted=Vector3::Transform(target,world),achieved=Vector3::Transform(GetNodeModelPosition(foot),world);
            trace<<m_CurrentClipName<<','<<m_CurrentTicks<<','<<GetBlendRate()<<','<<wanted.x<<','<<wanted.y<<','<<wanted.z<<','<<achieved.x<<','<<achieved.y<<','<<achieved.z<<','<<wallOffset[side].x<<','<<wallOffset[side].z<<','<<pelvisWallOffset.x<<','<<pelvisWallOffset.z<<'\n';
        }
#endif
        if(support && !m_TerrainAnchorValid[side]){m_TerrainAnchor[side]=Vector3::Transform(GetNodeModelPosition(foot),world);m_TerrainAnchorValid[side]=true;}
    }
}
