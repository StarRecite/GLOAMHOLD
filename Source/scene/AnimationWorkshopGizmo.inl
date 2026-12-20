// Part of AnimationEditorScene, not a second pose/weapon playback system.
bool AnimationEditorScene::HasSelection() const
{return m_HasSelection && m_Joint>=0 && m_Joint<static_cast<int>(m_Mesh.GetNodeCount());}

bool AnimationEditorScene::CanTranslateSelected() const
{
    if(!HasSelection() || m_EditingSword)return false;
    const auto& name=m_Mesh.GetNodeName(m_Joint);const auto* info=DescribeJoint(name);
    return m_Mesh.GetNodeParent(m_Joint)<0 || (info && std::string(info->Mixamo)=="Hips");
}

void AnimationEditorScene::SelectJoint(int joint,bool sword)
{
    if(joint<0 || joint>=static_cast<int>(m_Mesh.GetNodeCount()))return;
    m_Joint=joint;m_HasSelection=true;m_EditingSword=sword;m_DragAxis=m_DragJoint=-1;
    m_EditMode=sword?2:1;
}

void AnimationEditorScene::SelectSword()
{
    for(int i=0;i<static_cast<int>(m_Mesh.GetNodeCount());++i){
        const auto* info=DescribeJoint(m_Mesh.GetNodeName(i));
        if(info && std::string(info->Mixamo)=="RightHand"){SelectJoint(i,true);m_ShowSword=true;return;}
    }
    m_Status="右手が見つからないため剣方向を編集できません。";
}

void AnimationEditorScene::StepFrame(int direction)
{
    const float frame=std::round(m_Time*m_TimelineFPS)+direction;
    m_Time=std::clamp(frame/m_TimelineFPS,0.f,Duration());m_Playing=false;
}

bool AnimationEditorScene::SwordFrame(Vector3& grip,Vector3& tip,bool& measured) const
{
    measured=m_Weapon.GetGripAndTip(m_Mesh,m_World,grip,tip);
    if(measured)return true;
    Matrix socket;std::string name;Vector3 localGrip,localTip;
    if(!m_Mesh.GetEmbeddedSwordGeometry(name,localGrip,localTip)||!m_Mesh.GetBoneModelTransform(name,socket))return false;
    const Matrix world=socket*m_World;
    grip=Vector3::Transform(localGrip,world);tip=Vector3::Transform(localTip,world);measured=true;return true;
}

bool AnimationEditorScene::ApplyWorldGizmoRotation(const Matrix& delta)
{
    const auto offset=Pose::Evaluate({m_DragKey},m_DragKey.Time).Rotation;
    Quaternion rotation;
    if(!PoseGizmoMath::WorldRotationOffset(offset,m_DragNodeMatrix,m_DragParentMatrix,m_DragWorldMatrix,delta,rotation))return false;
    Pose::Key key=m_DragKey;key.Degrees=Pose::DegreesFromRotation(rotation);
    if(std::abs(offset.Dot(rotation))>=1.f-1e-7f && !m_DragChanged)return false;
    if(!m_DragChanged){Remember();m_DragChanged=true;}
    Pose::SetKey(m_Clip.Tracks[m_Mesh.GetNodeName(m_DragJoint)],key);Changed();return true;
}

bool AnimationEditorScene::ApplySwordFrameRotation(const Matrix& delta)
{
    const auto offset = Pose::Evaluate({m_DragKey}, m_DragKey.Time).Rotation;
    Quaternion rotation;
    if (!PoseGizmoMath::WorldRotationOffset(offset, m_DragNodeMatrix, m_DragParentMatrix,
            m_DragWorldMatrix, delta, rotation)) return false;
    if (!m_DragChanged && std::abs(offset.Dot(rotation)) >= 1.0f - 1e-7f) return false;

    auto& track = m_Clip.SwordFrames;
    if (!m_DragChanged)
    {
        // Keep the evaluated direction at the surrounding frames. A lone FK
        // key would extrapolate its correction through the whole clip.
        Remember();
        auto anchor = [&](int frame) {
            if (frame < 0 || frame >= static_cast<int>(m_SwordPoints.size())) return;
            const float time = m_SwordPoints[frame].Source;
            if (std::abs(time - m_DragKey.Time) < 1e-5f) return;
            auto key = Pose::SampleKey(m_Undo.back().Clip.SwordFrames.Keys, time);
            key.Time = time;
            if (m_Undo.back().Clip.SwordFrames.Keys.empty()) key.Interpolation = 2;
            Pose::SetKey(track.Keys, key);
        };
        anchor(m_DragSwordFrame - 1);
        anchor(m_DragSwordFrame + 1);
        track.Hand = m_Mesh.GetNodeName(m_DragJoint);
        m_DragChanged = true;
    }
    auto key = m_DragKey;
    key.Degrees = Pose::DegreesFromRotation(rotation);
    Pose::SetKey(track.Keys, key);
    Changed();
    return true;
}

void AnimationEditorScene::DrawPoseGizmo(bool hovered,float overlayBottom)
{
    auto& io=ImGui::GetIO();auto* draw=ImGui::GetWindowDrawList();
    const float width=io.DisplaySize.x-m_PanelWidth;
    const auto project=[&](const Vector3& point,Vector2& screen){
        const Vector4 h=Vector4::Transform(Vector4(point.x,point.y,point.z,1),m_View*m_Projection);
        if(!std::isfinite(h.w) || h.w<=.05f)return false;
        screen=Vector2(m_PanelWidth+(h.x/h.w+1)*width*.5f,m_RenderViewportTop+(1-h.y/h.w)*m_RenderViewportHeight*.5f);
        return std::isfinite(screen.x) && std::isfinite(screen.y);
    };
    const auto rayAt=[&](Vector2 mouse){
        const float x=(mouse.x-m_PanelWidth)/width*2-1,y=1-(mouse.y-m_RenderViewportTop)/m_RenderViewportHeight*2;
        const Matrix inverse=(m_View*m_Projection).Invert();
        const Vector3 a=Vector3::Transform(Vector3(x,y,0),inverse),b=Vector3::Transform(Vector3(x,y,1),inverse);
        Vector3 d=b-a;d.Normalize();return PoseGizmoMath::Ray{a,d};
    };
    const Vector2 mouse(io.MousePos.x,io.MousePos.y);
    int hot=-1;float nearest=8.f;
    int swordFrame = -1, swordClick = -1;
    Vector3 origin{},axes[3]={Vector3::UnitX,Vector3::UnitY,Vector3::UnitZ};
    Vector2 center{},screenUnits[3]{};
    Matrix node=Matrix::Identity,parent=Matrix::Identity;
    Vector3 grip{},tip{};bool measured=false,hasSword=false;
    float radius=0;
    if(HasSelection() && m_Mesh.GetNodeModelTransform(m_Joint,node)){
        origin=Vector3::Transform(node.Translation(),m_World);
        const int parentIndex=m_Mesh.GetNodeParent(m_Joint);
        if(parentIndex>=0)m_Mesh.GetNodeModelTransform(parentIndex,parent);
        Matrix rotation;
        if(m_GizmoSpace==1 && PoseGizmoMath::Rotation(node*m_World,rotation))
            for(auto& axis:axes){axis=Vector3::TransformNormal(axis,rotation);axis.Normalize();}
        hasSword=m_EditingSword && SwordFrame(grip,tip,measured);
        if(hasSword && measured)radius=Vector3::Distance(grip,tip);
    }
    const ImU32 colors[]={IM_COL32(250,95,95,255),IM_COL32(100,235,130,255),IM_COL32(90,165,255,255)};
    if(HasSelection() && m_ShowPositionGizmo && project(origin,center)){
        const float size=std::clamp(m_Distance*.10f,.12f,5.f);
        if(m_EditMode==0 && CanTranslateSelected()){
            for(int axis=0;axis<3;++axis){
                Vector2 end;if(!project(origin+axes[axis]*size,end))continue;
                Vector2 direction=end-center;if(direction.LengthSquared()<4)continue;
                screenUnits[axis]=direction/size;direction.Normalize();
                const Vector2 a=center+direction*13,b=center+direction*90;
                const float distance=PoseGizmoMath::SegmentDistance(mouse,a,b);
                if(distance<nearest){nearest=distance;hot=axis;}
                const Vector2 side(-direction.y,direction.x);
                draw->AddLine(ImVec2(a.x,a.y),ImVec2(b.x,b.y),colors[axis],m_DragAxis==axis?4.f:2.5f);
                draw->AddTriangleFilled(ImVec2(b.x,b.y),ImVec2(b.x-direction.x*11+side.x*5,b.y-direction.y*11+side.y*5),ImVec2(b.x-direction.x*11-side.x*5,b.y-direction.y*11-side.y*5),colors[axis]);
                const char label[]={static_cast<char>('X'+axis),0};draw->AddText(ImVec2(b.x+5,b.y+3),colors[axis],label);
            }
        }else if(m_EditMode==1){
            for(int axis=0;axis<3;++axis){
                const Vector3 u=axes[(axis+1)%3],v=axes[(axis+2)%3];
                Vector2 last;bool valid=false;
                for(int n=0;n<=72;++n){
                    const float a=n*DirectX::XM_2PI/72;Vector2 p;
                    const bool visible=project(origin+(u*std::cos(a)+v*std::sin(a))*size,p);
                    if(visible && valid){
                        const float distance=PoseGizmoMath::SegmentDistance(mouse,last,p);
                        if(distance<nearest){nearest=distance;hot=axis;}
                        draw->AddLine(ImVec2(last.x,last.y),ImVec2(p.x,p.y),colors[axis],m_DragAxis==axis?4.f:2.f);
                    }
                    valid=visible;last=p;
                }
            }
            draw->AddCircleFilled(ImVec2(center.x,center.y),3,IM_COL32(255,205,90,255));
        }
    }
    if(hasSword && m_ShowSwordSphere && m_ShowSword){
        RefreshSwordPoints();BuildSwordPreview();
        for(int plane=0;plane<3;++plane){
            const Vector3 u=plane==0?Vector3::UnitX:Vector3::UnitY;
            const Vector3 v=plane==2?Vector3::UnitX:Vector3::UnitZ;
            Vector2 last;bool valid=false;
            for(int n=0;n<=72;++n){Vector2 p;const float a=n*DirectX::XM_2PI/72;
                const bool visible=project(grip+(u*std::cos(a)+v*std::sin(a))*radius,p);
                if(visible && valid)draw->AddLine(ImVec2(last.x,last.y),ImVec2(p.x,p.y),IM_COL32(100,200,240,100),1.5f);
                valid=visible;last=p;
            }
        }
        const int selected = CurrentSwordPoint();
        Vector2 a,b;if(project(grip,a) && project(tip,b)){
            draw->AddCircleFilled(ImVec2(a.x,a.y),5,IM_COL32(255,205,70,255));
            draw->AddLine(ImVec2(a.x,a.y),ImVec2(b.x,b.y),IM_COL32(255,205,70,230),2);
            const bool canDrag = selected >= 0 && m_EditMode == 2 && m_ShowPositionGizmo &&
                !m_Playing && !m_CompareMode && !m_ShowOriginal && m_SwordDisplayVariant == 0;
            if (canDrag && Vector2::Distance(mouse, b) < 11.0f)
            {
                hot = 3;
                swordFrame = selected;
            }
            draw->AddCircle(ImVec2(b.x,b.y),hot==3?10.f:7.f,IM_COL32(255,205,70,255),20,2);
        }
        m_SwordHot=-1;float best=9.f;
        auto onSphere=[&](const Vector3& direction){return grip+SwordTrajectory::Unit(Vector3::TransformNormal(direction,m_World))*radius;};
        Vector2 previous;bool previousValid=false;
        for(int f=0;f<static_cast<int>(m_SwordPoints.size());++f){
            Vector2 p;const bool visible=project(onSphere(m_SwordPoints[f].Direction),p);
            if(visible&&previousValid)draw->AddLine(ImVec2(previous.x,previous.y),ImVec2(p.x,p.y),IM_COL32(100,205,230,100),1);
            if(visible){
                const float d=Vector2::Distance(mouse,p);
                if(d<best){best=d;m_SwordHot=f;}
            }
            previous=p;previousValid=visible;
        }
        if(m_SwordPreviewReady){
            previousValid=false;
            for(int f=(std::min)(m_SwordStart,m_SwordEnd);f<=(std::max)(m_SwordStart,m_SwordEnd);++f){
                const auto& point=m_SwordPreviewPoints[f];Vector2 actual,wanted;
                if(project(onSphere(SwordTrajectory::Unit(point.Target-m_SwordPoints[f].Grip)),wanted)){
                    if(previousValid)draw->AddLine(ImVec2(previous.x,previous.y),ImVec2(wanted.x,wanted.y),IM_COL32(185,140,255,235),2.5f);
                    previous=wanted;previousValid=true;
                }else previousValid=false;
                if(project(onSphere(point.Direction),actual)){
                    draw->AddCircleFilled(ImVec2(actual.x,actual.y),point.Limited?3.5f:2.f,point.Limited?IM_COL32(255,150,55,255):IM_COL32(215,160,255,220));
                    if(point.Limited&&project(onSphere(SwordTrajectory::Unit(point.Target-m_SwordPoints[f].Grip)),wanted))
                        draw->AddLine(ImVec2(actual.x,actual.y),ImVec2(wanted.x,wanted.y),IM_COL32(255,150,55,130));
                }
            }
        }
        // Draw highlighted points last, so coincident samples remain selectable.
        for(int pass=0;pass<2;++pass)for(int f=0;f<static_cast<int>(m_SwordPoints.size());++f){
            const bool highlighted=f==selected||f==m_SwordStart||f==m_SwordEnd||f==m_SwordHot;
            if(highlighted!=(pass==1))continue;Vector2 p;if(!project(onSphere(m_SwordPoints[f].Direction),p))continue;
            ImU32 color=f==m_SwordStart?IM_COL32(100,255,150,255):f==m_SwordEnd?IM_COL32(255,115,185,255):f==selected?IM_COL32(255,225,70,255):
                m_SwordPoints[f].Limited?IM_COL32(255,150,55,255):IM_COL32(110,220,250,220);
            draw->AddCircleFilled(ImVec2(p.x,p.y),highlighted?5.f:2.8f,color);
            if(f==selected)draw->AddCircle(ImVec2(p.x,p.y),8,IM_COL32(255,255,240,255),16,2);
            if(highlighted){
                std::string label=std::to_string(f)+(f==m_SwordStart?" 始点":"")+(f==m_SwordEnd?" 終点":"");
                draw->AddText(ImVec2(p.x+8,p.y-15),color,label.c_str());
            }
        }
        if (hovered && hot == 3 && m_DragAxis < 0)
            ImGui::SetTooltip("%d コマの剣先を左ドラッグで調整（Shiftで微調整）", swordFrame);
        else if(hovered&&m_SwordHot>=0&&m_DragAxis<0)
            ImGui::SetTooltip("%d コマ / %.3f秒（クリックで選択・Lで区間指定）",m_SwordHot,m_SwordPoints[m_SwordHot].Seconds);
        if(hovered&&m_SwordHot>=0){
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Left)&&!m_ShowDiscardDialog && m_DragAxis<0){
                int picked=m_SwordHot;
                // Repeated clicks cycle samples that project to the same pixel.
                Vector2 current;if(selected>=0&&project(onSphere(m_SwordPoints[selected].Direction),current)&&Vector2::Distance(mouse,current)<7){
                    for(int step=1;step<=static_cast<int>(m_SwordPoints.size());++step){
                        const int f=(selected+step)%static_cast<int>(m_SwordPoints.size());Vector2 p;
                        if(project(onSphere(m_SwordPoints[f].Direction),p)&&Vector2::Distance(mouse,p)<7){picked=f;break;}
                    }
                }
                if (hot == 3) swordClick = picked;
                else { SelectSwordPoint(picked); hot = 4; }
            }
        }
        const auto& results=m_Mesh.GetSwordPathResults();
        if(!results.empty()){
            const auto& result=results.back();Vector2 a,b;
            if(project(Vector3::Transform(result.Elbow,m_World),a)&&project(Vector3::Transform(result.Elbow+result.Pole*radius/ModelScale()*.35f,m_World),b))
                draw->AddLine(ImVec2(a.x,a.y),ImVec2(b.x,b.y),IM_COL32(110,255,170,240),3);
            if(result.Limited && project(Vector3::Transform(result.Actual,m_World),a)&&project(Vector3::Transform(result.Target,m_World),b)){
                draw->AddLine(ImVec2(a.x,a.y),ImVec2(b.x,b.y),IM_COL32(255,140,50,255),2);
                const std::string label="剣先差 "+std::to_string(result.Error*ModelScale());
                draw->AddText(ImVec2(b.x+7,b.y),IM_COL32(255,170,90,255),label.c_str());
            }
        }
    }
    const bool leftPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool rightPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if(!m_Playing && hovered && !m_ShowDiscardDialog && !m_CompareMode && m_DragAxis<0 && hot>=0 && hot<=3 &&
        (leftPressed || (hot<3 && rightPressed))){
        // Capture gesture ownership once, before camera code. Crossing a handle
        // after an outside drag has started never steals that camera gesture.
        m_DragAxis=hot;m_DragJoint=m_Joint;m_DragKind=hot==3?2:m_EditMode;
        m_DragButton=leftPressed?ImGuiMouseButton_Left:ImGuiMouseButton_Right;
        m_DragChanged=false;m_DragKey=SelectedKey();m_DragMouse=mouse;m_DragAngle=0;
        m_DragNodeMatrix=node;m_DragParentMatrix=parent;m_DragWorldMatrix=m_World;
        m_DragOrigin=origin;
        if (hot == 3)
        {
            m_DragSwordFrame = swordFrame;
            m_DragSwordClick = swordClick >= 0 ? swordClick : swordFrame;
            m_DragSwordStarted = false;
        }
        else
        {
            m_DragWorldAxis=axes[hot];m_DragScreenUnit=screenUnits[hot];
            m_DragParentMove=Vector3::TransformNormal(axes[hot],(parent*m_World).Invert());
            Vector3 point;
            if(m_DragKind==1 && (!PoseGizmoMath::Plane(rayAt(mouse),origin,axes[hot],point) || Vector3::DistanceSquared(point,origin)<1e-8f))m_DragAxis=m_DragJoint=-1;
            else if(m_DragKind==1){m_DragRadial=point-origin;m_DragRadial.Normalize();}
        }
    }
    if(m_DragAxis<0 && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hot<0){
        // Bone picking is performed by DrawViewport; an empty click clears it.
        if(m_ViewportPickedJoint>=0)SelectJoint(m_ViewportPickedJoint);
        else{m_HasSelection=false;m_EditingSword=false;}
    }
    if(m_DragAxis>=0){
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)){
            if(m_DragChanged)Undo();m_DragAxis=m_DragJoint=-1;m_DragChanged=false;
        }else if((!ImGui::IsMouseDown(m_DragButton) && !ImGui::IsMouseReleased(m_DragButton)) || !HasSelection())m_DragAxis=m_DragJoint=-1;
        else if(m_DragKind==0){
            const Vector2 delta=mouse-m_DragMouse;
            const float distance=delta.Dot(m_DragScreenUnit)/(std::max)(1e-8f,m_DragScreenUnit.LengthSquared())*(io.KeyShift?.1f:1.f);
            if(std::abs(distance)>1e-7f){
                Pose::Key key=SelectedKey();key.Position+=m_DragParentMove*std::clamp(distance,-2.f,2.f);
                if(!m_DragChanged){Remember();m_DragChanged=true;}
                Pose::SetKey(m_Clip.Tracks[m_Mesh.GetNodeName(m_DragJoint)],key);Changed();
            }
            m_DragMouse=mouse;
        }else if(m_DragKind==1){
            Vector3 point;
            if(PoseGizmoMath::Plane(rayAt(mouse),m_DragOrigin,m_DragWorldAxis,point) && Vector3::DistanceSquared(point,m_DragOrigin)>1e-8f){
                Vector3 radial=point-m_DragOrigin;radial.Normalize();
                m_DragAngle+=PoseGizmoMath::SignedAngle(m_DragRadial,radial,m_DragWorldAxis)*(io.KeyShift?.1f:1.f);
                ApplyWorldGizmoRotation(Matrix::CreateFromAxisAngle(m_DragWorldAxis,m_DragAngle));m_DragRadial=radial;
            }
        }else if(m_DragKind==2){
            if (!m_DragSwordStarted && Vector2::DistanceSquared(mouse, m_DragMouse) >= 9.0f)
            {
                SelectSwordPoint(m_DragSwordFrame);
                EvaluatePose();
                if (SwordFrame(grip, tip, measured) && m_Mesh.GetNodeModelTransform(m_DragJoint, m_DragNodeMatrix))
                {
                    m_DragParentMatrix = Matrix::Identity;
                    const int parentIndex = m_Mesh.GetNodeParent(m_DragJoint);
                    if (parentIndex >= 0) m_Mesh.GetNodeModelTransform(parentIndex, m_DragParentMatrix);
                    const float time = SourceTimeNormalized();
                    m_DragKey = Pose::SampleKey(m_Clip.SwordFrames.Keys, time);
                    m_DragKey.Time = time;
                    if (m_Clip.SwordFrames.Keys.empty()) m_DragKey.Interpolation = 2;
                    m_DragOrigin = grip;
                    m_DragSwordRadius = Vector3::Distance(grip, tip);
                    const auto pressRay = rayAt(m_DragMouse);
                    m_DragSwordFarSide = (tip - grip).Dot(pressRay.Direction) > 0.0f;
                    m_DragSwordStarted = PoseGizmoMath::Sphere(pressRay, grip, m_DragSwordRadius,
                        m_DragSwordDirection, true, m_DragSwordFarSide);
                }
            }
            Vector3 direction;
            if (m_DragSwordStarted && PoseGizmoMath::Sphere(rayAt(mouse), m_DragOrigin,
                    m_DragSwordRadius, direction, true, m_DragSwordFarSide))
            {
                auto rotation = PoseGizmoMath::FromTo(m_DragSwordDirection, direction);
                if (io.KeyShift) rotation = Quaternion::Slerp(Quaternion::Identity, rotation, .1f);
                ApplySwordFrameRotation(Matrix::CreateFromQuaternion(rotation));
            }
        }
        // A short drag may deliver its final move and release in one frame.
        // Apply that final pointer sample before releasing gesture ownership.
        if(ImGui::IsMouseReleased(m_DragButton)){
            if (m_DragAxis == 3 && !m_DragSwordStarted) SelectSwordPoint(m_DragSwordClick);
            m_DragAxis=m_DragJoint=-1;
        }
    }
    UpdateViewportNavigation(hovered);
}

void AnimationEditorScene::UpdateViewportNavigation(bool hovered)
{
    auto& io=ImGui::GetIO();
    if(hovered && !m_ShowDiscardDialog && m_DragAxis<0){
        if(ImGui::IsMouseDragging(ImGuiMouseButton_Right)){
            m_Yaw-=io.MouseDelta.x*.008f;m_Pitch=std::clamp(m_Pitch+io.MouseDelta.y*.008f,-1.4f,1.4f);
        }
        const auto panDrag=ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
        if(panDrag.x!=0 || panDrag.y!=0)
            m_ViewPan+=PoseGizmoMath::ScreenPan(m_View,m_Distance,DirectX::XM_PIDIV4,m_RenderViewportHeight,Vector2(io.MouseDelta.x,io.MouseDelta.y));
        m_Distance=std::clamp(m_Distance*std::pow(.9f,io.MouseWheel),1.f,80.f);
    }
}
