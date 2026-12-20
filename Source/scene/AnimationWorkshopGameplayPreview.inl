// Uses Player's existing side-effect-free attack preview and its event-time mapping.
void AnimationEditorScene::StartGameplayPreview()
{
    if(m_Model>=3 || !PlayerCombo::ClipAttack(m_Clip.Name))return;
    if(!m_GamePreview){m_GamePreview=std::make_unique<Player>();m_GamePreview->InitWorkshopPreview(m_Model,m_Clip);}
    m_Playing=m_PairPlaying=m_CompareMode=m_LocomotionPreview=false;
    m_GamePreviewMode=true;m_GamePreviewPlaying=false;m_GamePreviewTime=0;
    EvaluateGameplayPreview(0);
}

void AnimationEditorScene::EvaluateGameplayPreview(float dt)
{
    if(!m_GamePreview)return;
    struct ScopedComparison{
        PlannerTuning::Snapshot Current;
        explicit ScopedComparison(bool saved):Current(PlannerTuning::Capture()){if(saved)PlannerTuning::Restore(PlannerTuning::Saved());}
        ~ScopedComparison(){PlannerTuning::Restore(Current);}
    } comparison(m_GamePreviewSaved);
    auto* mesh=m_GamePreview->GetBloodMesh();
    if(mesh){
        mesh->SetNeutralPreview(m_NeutralPreview);mesh->SetEmbeddedWeaponVisible(m_ShowSword);
        const auto& clip=m_GamePreviewSaved?m_SavedClip:m_Clip;
        const auto* applied=mesh->GetPoseEdit(clip.Name);
        if(!applied || !SameEdit(*applied,clip))mesh->SetPoseEdit(clip);
    }
    const int step=PlayerCombo::ClipAttack(m_Clip.Name);
    const float total=m_GamePreview->GetAttackPreviewStartupSeconds(step,m_GamePreviewCharged,m_GamePreviewRelease)+
        m_GamePreview->GetEffectiveAttackSwingSeconds(step)+m_GamePreview->GetAttackPreviewRecoverySeconds(step,m_GamePreviewCharged,m_GamePreviewRelease);
    if(m_GamePreviewPlaying)m_GamePreviewTime+=dt*m_GamePreviewSpeed;
    if(m_GamePreviewTime>total){if(m_Loop)m_GamePreviewTime=std::fmod(m_GamePreviewTime,total);else{m_GamePreviewTime=total;m_GamePreviewPlaying=false;}}
    m_GamePreviewTime=std::clamp(m_GamePreviewTime,0.f,total);
    m_GamePreview->SetAttackAnimationPreview(true,step,m_GamePreviewCharged,m_GamePreviewTime,m_GamePreviewRelease);
    m_GamePreview->Update();
}

void AnimationEditorScene::DrawGameplayPreview()
{
    if(!m_GamePreview){m_GamePreviewMode=false;return;}
    const int step=PlayerCombo::ClipAttack(m_Clip.Name);
    ImGui::Text("本編の秒数で確認 / %s / %s",ModelLabels[m_Model],ClipLabel(m_ClipIndex));
    if(ImGui::Button("姿勢・区間編集へ戻る")){m_GamePreviewMode=false;return;}
    ImGui::SameLine();if(ImGui::Button(m_GamePreviewPlaying?"停止":"再生"))m_GamePreviewPlaying=!m_GamePreviewPlaying;
    ImGui::SameLine();if(ImGui::Button("先頭から同条件で再生")){m_GamePreviewTime=0;m_GamePreviewPlaying=true;}
    ImGui::SameLine();ImGui::Checkbox("ループ",&m_Loop);
    bool charged=m_GamePreviewCharged;
    ImGui::BeginDisabled(step!=1);if(ImGui::Checkbox("溜めて解放する",&charged)){m_GamePreviewCharged=charged;m_GamePreviewTime=0;}
    ImGui::SameLine();ImGui::SetNextItemWidth(110);ImGui::DragFloat("解放する秒（確認用）",&m_GamePreviewRelease,.005f,0,3,"%.3f");ImGui::EndDisabled();
    ImGui::Checkbox("最後の保存時と比較（保存値は変更しない）",&m_GamePreviewSaved);
    const auto current=PlannerTuning::Capture();
    if(m_GamePreviewSaved)PlannerTuning::Restore(PlannerTuning::Saved());
    const float startup=m_GamePreview->GetAttackPreviewStartupSeconds(step,m_GamePreviewCharged,m_GamePreviewRelease);
    const float swing=m_GamePreview->GetEffectiveAttackSwingSeconds(step);
    const float recovery=m_GamePreview->GetAttackPreviewRecoverySeconds(step,m_GamePreviewCharged,m_GamePreviewRelease);
    const float total=startup+swing+recovery;
    float hitBegin=0,hitEnd=0;m_GamePreview->GetAttackPreviewHitWindowSeconds(step,m_GamePreviewCharged,m_GamePreviewRelease,hitBegin,hitEnd);
    const auto& a=GameTuning::Action();
    const auto event=[&](float rate){return m_GamePreview->GetAttackPreviewEventSeconds(step,m_GamePreviewCharged,m_GamePreviewRelease,rate);};
    const float comboBegin=event(step==2?a.Combo2InputStartRate:a.ComboInputStartRate);
    const float comboEnd=event(step==2?a.Combo2InputEndRate:a.ComboInputEndRate);
    const int response=m_GamePreviewCharged && m_GamePreviewRelease>a.Attack1ChargeThresholdSec?3:step-1;
    const float dodge=startup+swing+recovery*a.Response[response].DodgeRecoveryOpen;
    PlannerTuning::Restore(current);
    ImGui::SetNextItemWidth(-1);if(ImGui::SliderFloat("##GameplayTime",&m_GamePreviewTime,0,total,"本編 %.3f 秒"))m_GamePreviewPlaying=false;
    if(ImGui::Button("< 1コマ（60fps）")){m_GamePreviewTime=(std::max)(0.f,m_GamePreviewTime-1.f/60);m_GamePreviewPlaying=false;}
    ImGui::SameLine();if(ImGui::Button("1コマ >（60fps）")){m_GamePreviewTime=(std::min)(total,m_GamePreviewTime+1.f/60);m_GamePreviewPlaying=false;}
    ImGui::SameLine();ImGui::SetNextItemWidth(100);ImGui::SliderFloat("確認倍率（保存しない）",&m_GamePreviewSpeed,.1f,2,"%.2f倍");
    ImGui::Text("予備 %.3f秒 / 振る %.3f秒 / 終了 %.3f秒 / 合計 %.3f秒",startup,swing,recovery,total);
    const auto lane=[&](const char* label,float from,float to,ImU32 color){
        ImGui::TextUnformatted(label);ImGui::SameLine(115);
        const ImVec2 origin=ImGui::GetCursorScreenPos();const float width=(std::max)(20.f,ImGui::GetContentRegionAvail().x);
        ImGui::InvisibleButton(label,ImVec2(width,15));auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin,ImVec2(origin.x+width,origin.y+13),IM_COL32(30,35,45,255));
        draw->AddRectFilled(ImVec2(origin.x+width*std::clamp(from/total,0.f,1.f),origin.y),ImVec2(origin.x+width*std::clamp(to/total,0.f,1.f),origin.y+13),color);
        const float x=origin.x+width*m_GamePreviewTime/total;draw->AddLine(ImVec2(x,origin.y),ImVec2(x,origin.y+13),IM_COL32_WHITE);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("読み取り専用: %.3f～%.3f秒。左の共通設定で調整します。",from,to);
    };
    lane("予備動作",0,startup,IM_COL32(220,180,70,255));lane("攻撃判定",hitBegin,hitEnd,IM_COL32(230,85,75,255));
    lane("剣を振る効果音",startup,(std::min)(total,startup+.01f),IM_COL32(220,145,240,255));
    if(PlayerCombo::NextAttack(step))lane("次段の入力受付",comboBegin,comboEnd,IM_COL32(100,195,130,255));
    lane("回避へ抜ける",dodge,total,IM_COL32(90,170,230,255));
    ImGui::TextDisabled("表示は本編と同じPlayerの時間マッピングです。命中・移動・SE・消費はプレビュー中に発生させません。");
    if(!m_Clip.EnabledInGame)ImGui::TextWrapped("この姿勢編集の本編適用はオフです。区間速度を本編でも使う場合は、保存欄の本編適用をオンにしてください。");
}
