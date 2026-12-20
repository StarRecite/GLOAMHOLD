// Selection and candidates are transient. Only CommitSwordRange changes m_Clip.
void AnimationEditorScene::CancelSwordRange()
{
    if(m_SwordDisplayVariant!=0){m_Mesh.SetPoseEdit(m_Clip);m_SwordDisplayVariant=0;}
    m_SwordStart=m_SwordEnd=m_SwordHot=-1;m_SwordPreviewReady=false;m_SwordPreviewDirty=true;
    m_SwordCommitTabRequested=false;
    m_SwordPreviewPoints.clear();m_ShowBeforeSword=false;
}

bool AnimationEditorScene::SwordGeometry(SwordTrajectory::Segment& path) const
{
    path={};
    for(int n=0;n<static_cast<int>(m_Mesh.GetNodeCount());++n)if(const auto* info=DescribeJoint(m_Mesh.GetNodeName(n))){
        const std::string kind=info->Mixamo;
        if(kind=="RightHand")path.Hand=m_Mesh.GetNodeName(n);
        if(kind=="RightArm")path.Upper=m_Mesh.GetNodeName(n);
        if(kind=="RightForeArm")path.Lower=m_Mesh.GetNodeName(n);
        if(kind=="RightShoulder")path.Clavicle=m_Mesh.GetNodeName(n);
    }
    if(path.Hand.empty()||path.Upper.empty()||path.Lower.empty())return false;
    if(m_Model!=0){
        if(!m_Mesh.GetEmbeddedSwordGeometry(path.GeometryNode,path.GripLocal,path.TipLocal))return false;
        if(path.GeometryNode==path.Hand)path.GeometryNode.clear();
        return true;
    }
    Vector3 grip,tip;Matrix hand;
    if(!m_Weapon.GetGripAndTip(m_Mesh,Matrix::Identity,grip,tip)||!m_Mesh.GetBoneModelTransform(path.Hand,hand))return false;
    path.GripLocal=Vector3::Transform(grip,hand.Invert());path.TipLocal=Vector3::Transform(tip,hand.Invert());return true;
}

std::vector<AnimationEditorScene::SwordPoint> AnimationEditorScene::SampleSwordPoints(const Pose::Clip& clip)
{
    std::vector<SwordPoint> points;SwordTrajectory::Segment geometry;
    if(!SwordGeometry(geometry)||!m_CompareMesh.SetPoseEdit(clip))return points;
    auto find=[&](const std::string& name){for(int n=0;n<static_cast<int>(m_CompareMesh.GetNodeCount());++n)if(m_CompareMesh.GetNodeName(n)==name)return n;return -1;};
    const int hand=find(geometry.Hand),upper=find(geometry.Upper),lower=find(geometry.Lower);
    const int reference=find(geometry.GeometryNode.empty()?geometry.Hand:geometry.GeometryNode);
    if(hand<0||upper<0||lower<0||reference<0)return points;
    m_CompareMesh.ResetTransitionHistory();
    m_CompareMesh.SetPoseEditsEnabled(true);m_CompareMesh.SetWeaponCarryPoseEnabled(CanPreviewWeaponCarry());
    m_CompareMesh.Play(clip.Name,false,0.f,true);
    // One full sample establishes drawability; subsequent samples only evaluate bones.
    m_CompareMesh.SetEditedNormalizedTime(0);m_CompareMesh.Update(0,m_Model==2?0:static_cast<int>(GameTuning::Player().SkinningMatrixMode));
    const float duration=m_CompareMesh.GetEditedClipDurationSeconds(clip.Name);
    const int last=static_cast<int>(std::ceil(duration*m_TimelineFPS-1e-4f));
    if(last<0 || last>20000){m_Status="コマ数が多すぎるため剣先ポイントを作成できません。";return points;}
    const auto map=m_CompareMesh.GetClipTimeMap(clip.Name);
    for(int frame=0;frame<=last;++frame){
        SwordPoint point;point.Seconds=(std::min)(frame/m_TimelineFPS,duration);
        point.Source=static_cast<float>(map.SourceAtFloatNormalized(point.Seconds/(std::max)(.001f,duration)));
        m_CompareMesh.SampleWorkshopPose(point.Seconds/(std::max)(.001f,duration),m_Model==2?0:static_cast<int>(GameTuning::Player().SkinningMatrixMode));
        Matrix transform;if(!m_CompareMesh.GetNodeModelTransform(reference,transform)){points.clear();return points;}
        point.Grip=Vector3::Transform(geometry.GripLocal,transform);point.Tip=Vector3::Transform(geometry.TipLocal,transform);
        point.Length=Vector3::Distance(point.Grip,point.Tip);point.Direction=SwordTrajectory::Unit(point.Tip-point.Grip);
        point.Elbow=m_CompareMesh.GetNodeModelPosition(lower);
        const Vector3 shoulder=m_CompareMesh.GetNodeModelPosition(upper),wrist=m_CompareMesh.GetNodeModelPosition(hand);
        point.Pole=SwordTrajectory::Perpendicular(SwordTrajectory::Unit(wrist-shoulder),point.Elbow-shoulder);
        point.Target=point.Tip;
        if(!m_CompareMesh.ReadSwordArmChain(geometry,point.Arm)){points.clear();return points;}
        const auto& results=m_CompareMesh.GetSwordPathResults();
        if(!results.empty()){
            const auto& r=results.back();point.Target=r.Target;point.Error=r.Error;point.GripError=r.GripError;point.Limited=r.Limited;
        }
        points.push_back(point);
    }
    return points;
}

void AnimationEditorScene::RefreshSwordPoints()
{
    if(!m_SwordPointsDirty || (m_DragAxis == 3 && m_DragChanged))return;
    m_SwordPointsDirty=false;m_SwordPreviewDirty=true;
    m_SwordPoints=SampleSwordPoints(m_Clip);
    if(m_SwordPoints.empty())m_Status="実際の剣寸法または右腕の骨格を取得できません。軌道補正は無効です。";
}

int AnimationEditorScene::CurrentSwordPoint() const
{
    if(m_SwordPoints.empty())return -1;
    const auto next=std::lower_bound(m_SwordPoints.begin(),m_SwordPoints.end(),m_Time,[](const SwordPoint& p,float t){return p.Seconds<t;});
    if(next==m_SwordPoints.end())return static_cast<int>(m_SwordPoints.size())-1;
    int i=static_cast<int>(next-m_SwordPoints.begin());
    if(i>0 && m_Time-m_SwordPoints[i-1].Seconds<next->Seconds-m_Time)--i;return i;
}

void AnimationEditorScene::SelectSwordPoint(int frame)
{
    if(frame<0||frame>=static_cast<int>(m_SwordPoints.size()))return;
    m_Time=m_SwordPoints[frame].Seconds;m_Playing=false;
}

void AnimationEditorScene::MarkSwordRange()
{
    RefreshSwordPoints();const int frame=CurrentSwordPoint();if(frame<0)return;
    SelectSwordPoint(frame);
    if(m_SwordStart<0 || m_SwordEnd>=0){
        CancelSwordRange();m_SwordStart=frame;m_Status="始点を設定しました。別のコマを選び、Lで終点を設定します。";
    }else{
        m_SwordEnd=frame;m_SwordPreviewDirty=true;BuildSwordPreview();
        m_SwordCommitTabRequested=true;
        m_Status=std::abs(m_SwordEnd-m_SwordStart)<=1?"同一コマ、または間のコマがないため変更は発生しません。":
            "軌道と腕の補正をプレビュー中です。「決定」タブで区間へ適用、Escで取消。";
    }
}

void AnimationEditorScene::BuildSwordPreview()
{
    if(!m_SwordPreviewDirty)return;
    m_SwordPreviewDirty=false;m_SwordPreviewReady=false;m_SwordPreviewPoints.clear();
    m_SwordPreviewRenderDirty=true;
    const int first=(std::min)(m_SwordStart,m_SwordEnd),last=(std::max)(m_SwordStart,m_SwordEnd);
    if(first<0||last>=static_cast<int>(m_SwordPoints.size())||last-first<=1||m_Clip.SwordPaths.size()>=128)return;
    if(!SwordGeometry(m_SwordDraft))return;
    const auto& a=m_SwordPoints[first];const auto& b=m_SwordPoints[last];
    if(b.Source-a.Source<1e-6f)return;
    m_SwordDraft.Begin=a.Source;m_SwordDraft.End=b.Source;
    m_SwordDraft.From=a.Direction;m_SwordDraft.To=b.Direction;
    m_SwordDraft.PoleFrom=a.Pole;m_SwordDraft.PoleTo=b.Pole;
    m_SwordDraft.ArcNormal=SwordTrajectory::Normal(a.Direction,b.Direction,a.Pole);
    m_SwordDraft.Limits=m_SwordSettings;
    m_SwordPreviewClip=m_Clip;m_SwordPreviewClip.SwordPaths.push_back(m_SwordDraft);
    m_SwordPreviewPoints=SampleSwordPoints(m_SwordPreviewClip);
    if(m_SwordPreviewPoints.size()==m_SwordPoints.size()){
        std::vector<SwordTrajectory::Chain> sources;
        auto& samples=m_SwordPreviewClip.SwordPaths.back().Samples;
        for(int f=first;f<=last;++f){
            SwordTrajectory::Sample sample;sample.Time=(m_SwordPoints[f].Seconds-a.Seconds)/(b.Seconds-a.Seconds);
            auto sourceArm=m_SwordPoints[f].Arm;
            for(int j=0;j<4;++j){
                auto source=sourceArm.Joints[j].Rotation,desired=m_SwordPreviewPoints[f].Arm.Joints[j].Rotation;
                if(j==3 && m_Clip.SwordFrames.Hand==m_SwordDraft.Hand && !m_Clip.SwordFrames.Keys.empty()){
                    // The frame edit runs after the range and must stay outside the baked offset.
                    const auto manual=Pose::Evaluate(m_Clip.SwordFrames.Keys,m_SwordPoints[f].Source).Rotation;
                    const auto inverse=Matrix::CreateFromQuaternion(manual).Transpose();
                    source=Quaternion::CreateFromRotationMatrix(inverse*Matrix::CreateFromQuaternion(source));
                    desired=Quaternion::CreateFromRotationMatrix(inverse*Matrix::CreateFromQuaternion(desired));
                    source.Normalize();desired.Normalize();sourceArm.Joints[j].Rotation=source;
                }
                sample.Offsets[j]=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(desired)*Matrix::CreateFromQuaternion(source).Transpose());
                sample.Offsets[j].Normalize();
            }
            samples.push_back(sample);sources.push_back(sourceArm);
        }
        SwordTrajectory::Stabilize(samples,sources,b.Seconds-a.Seconds,m_SwordSettings);
        m_SwordDraft=m_SwordPreviewClip.SwordPaths.back();
        m_SwordPreviewPoints=SampleSwordPoints(m_SwordPreviewClip);
    }
    m_SwordPreviewReady=m_SwordPreviewPoints.size()==m_SwordPoints.size();
    if(m_SwordPreviewReady){
        // Existing layers can have their own residual at either endpoint.
        // The new interval preserves those poses, so its endpoint residual is zero.
        for(int f:{first,last}){
            auto& point=m_SwordPreviewPoints[f];point.Target=point.Tip;
            point.Error=point.GripError=0;point.Limited=false;
        }
    }
}

bool AnimationEditorScene::CommitSwordRange()
{
    BuildSwordPreview();if(!m_SwordPreviewReady)return false;
    bool different=false;
    for(size_t i=0;i<m_SwordPoints.size();++i)if(Vector3::DistanceSquared(m_SwordPoints[i].Tip,m_SwordPreviewPoints[i].Tip)>1e-10f ||
        Vector3::DistanceSquared(m_SwordPoints[i].Elbow,m_SwordPreviewPoints[i].Elbow)>1e-10f){different=true;break;}
    if(!different){m_Status="補正前と同じ姿勢のため変更は発生しません。";return false;}
    const Pose::Clip before=m_Clip,candidate=m_SwordPreviewClip;
    if(!m_Mesh.SetPoseEdit(candidate)){m_Status="骨格または補正設定が一致しないため決定できません。";return false;}
    Remember();m_Clip=candidate;Changed();m_SwordBeforeClip=before;m_HasSwordBefore=true;
    m_Status="区間の腕全体の補正を決定しました。Ctrl+Z一回で全体を復元できます。";return true;
}

void AnimationEditorScene::DrawSwordRangeEditor()
{
    RefreshSwordPoints();BuildSwordPreview();
    ImGui::SeparatorText("剣先の区間と腕全体の補正");
    ImGui::Checkbox("剣先ポイントと球体を表示",&m_ShowSwordSphere);
    ImGui::TextWrapped("剣方向 [R] でコマを選び、黄色い剣先を左ドラッグするとそのコマの向きを記録します。");
    if (m_ShowOriginal || m_SwordDisplayVariant != 0)
        ImGui::TextDisabled("比較・未確定プレビューを解除するとコマを編集できます。");
    ImGui::TextWrapped("区間補正は、ポイントをクリック → Lで始点 → 別のコマでL →「決定」。");
    if(ImGui::BeginTabBar("##SwordRangeTabs")){
        if(ImGui::BeginTabItem("区間・調整")){
            const std::string start=m_SwordStart<0?"未指定":std::to_string(m_SwordStart),end=m_SwordEnd<0?"未指定":std::to_string(m_SwordEnd);
            ImGui::Text("選択 %d / 始点 %s / 終点 %s",CurrentSwordPoint(),start.c_str(),end.c_str());
            ImGui::BeginDisabled(m_Playing||m_SwordPoints.empty());
            if(ImGui::Button("このコマを指定 [L]"))MarkSwordRange();
            ImGui::EndDisabled();ImGui::SameLine();if(ImGui::Button("取消 [Esc]"))CancelSwordRange();
            if(m_SwordEnd>=0 && std::abs(m_SwordStart-m_SwordEnd)<=1)ImGui::TextWrapped("間のコマがないため変更は発生しません。");
            bool edited=false;
            edited|=ImGui::SliderFloat("補正量",&m_SwordSettings.Strength,0,1,"%.2f");
            edited|=ImGui::SliderFloat("補正の入り",&m_SwordSettings.EaseIn,0,.5f,"区間の %.2f");
            edited|=ImGui::SliderFloat("補正の抜け",&m_SwordSettings.EaseOut,0,.5f,"区間の %.2f");
            edited|=ImGui::SliderFloat("肘ガイドの回転",&m_SwordSettings.PoleDegrees,-75,75,"%.1f 度");
            Hint("元モーションの肘方向が0度。肩から手へ向く軸の周りで調整します。緑の線がガイドです。");
            edited|=ImGui::SliderFloat("補正の変化速度",&m_SwordSettings.CorrectionSpeed,60,720,"%.0f 度/秒");
            if(ImGui::TreeNode("関節の補正制限 [度]")){
                edited|=ImGui::SliderFloat("鎖骨",&m_SwordSettings.Clavicle,0,20,"%.1f");
                edited|=ImGui::SliderFloat("肩の振り",&m_SwordSettings.ShoulderSwing,0,90,"%.1f");
                edited|=ImGui::SliderFloat("肩のねじり",&m_SwordSettings.ShoulderTwist,0,75,"%.1f");
                edited|=ImGui::SliderFloat("肘の最小曲げ",&m_SwordSettings.ElbowMin,0,60,"%.1f");
                edited|=ImGui::SliderFloat("肘の最大曲げ",&m_SwordSettings.ElbowMax,90,170,"%.1f");
                edited|=ImGui::SliderFloat("肘の補正幅",&m_SwordSettings.ElbowChange,0,120,"%.1f");
                edited|=ImGui::SliderFloat("前腕のひねり",&m_SwordSettings.ForearmTwist,0,90,"%.1f");
                edited|=ImGui::SliderFloat("手首の曲げ",&m_SwordSettings.WristSwing,0,60,"%.1f");
                edited|=ImGui::SliderFloat("手首のひねり",&m_SwordSettings.WristTwist,0,75,"%.1f");
                ImGui::TextWrapped("肘角以外は元姿勢からの補正上限。骨の実軸で振り・ひねりを分離します。胴体は回しません。");ImGui::TreePop();
            }
            if(edited){m_SwordPreviewDirty=true;BuildSwordPreview();}
            ImGui::EndTabItem();
        }
        const bool chooseCommit=m_SwordCommitTabRequested;m_SwordCommitTabRequested=false;
        if(ImGui::BeginTabItem("決定",nullptr,chooseCommit?ImGuiTabItemFlags_SetSelected:0)){
            if(m_SwordStart>=0&&m_SwordEnd>=0)ImGui::Text("%d → %d コマ / 中間 %d コマ",m_SwordStart,m_SwordEnd,(std::max)(0,std::abs(m_SwordEnd-m_SwordStart)-1));
            ImGui::Checkbox("未確定の補正を表示",&m_ShowSwordPreview);
            if(m_HasSwordBefore)ImGui::Checkbox("直前の決定前と比較",&m_ShowBeforeSword);
            if(m_SwordPreviewReady){
                int limited=0;float maximum=0;
                const int first=(std::min)(m_SwordStart,m_SwordEnd),last=(std::max)(m_SwordStart,m_SwordEnd);
                for(int f=first+1;f<last;++f){const auto& p=m_SwordPreviewPoints[f];if(p.Limited){++limited;maximum=(std::max)(maximum,p.Error*ModelScale());}}
                ImGui::TextWrapped("制限・目標との差があるコマ: %d / 最大距離 %.3f",limited,maximum);
                const int frame=CurrentSwordPoint();if(frame>=first&&frame<=last){const auto& p=m_SwordPreviewPoints[frame];ImGui::Text("現在の剣先差 %.3f / 握り移動 %.3f",p.Error*ModelScale(),p.GripError*ModelScale());}
            }else ImGui::TextWrapped("Lで始点・終点を選んでください。同一コマ・隣接コマは変更しません。");
            ImGui::BeginDisabled(!m_SwordPreviewReady||m_Playing);
            if(ImGui::Button("決定：区間全体へ適用",ImVec2(-1,0)))CommitSwordRange();
            ImGui::EndDisabled();
            ImGui::TextWrapped("決定後は既存の保存を使います。橙色のコマは関節制限などで目標に届きません。目標と実際の差を確認してください。");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}
