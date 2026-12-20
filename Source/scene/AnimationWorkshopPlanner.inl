// Navigation changes preview state only. All values/save formats remain owned by the existing editors.
void AnimationEditorScene::SelectPlannerPage(int page)
{
    page=std::clamp(page,0,3);
    if(m_LocomotionPreview)SetLocomotionPreview(false);
    m_GamePreviewMode=false;m_GamePreviewPlaying=false;
    m_Playing=m_PairPlaying=false;
    m_PlannerPage=page;m_CompareMode=page==3;
    m_DragAxis=m_DragJoint=-1;m_FocusJoint=false;
    if(m_CompareMode)m_PairTime=0;
}

bool AnimationEditorScene::MatchesMotionSearch(int index) const
{
    const std::string_view clip=PlayerModelAssets::Clips[index];
    std::string text=std::string(ClipLabel(index))+" "+std::string(clip);
    if(clip.starts_with("Attack"))text+=" 攻撃 溜め コンボ 振り";
    if(clip.starts_with("Dodge"))text+=" 回避 ローリング";
    if(clip.starts_with("Guard") || clip=="JustGuardDeflect")text+=" 防御 ガード パリィ パリイ";
    if(clip=="Idle")text+=" 待機 戻り 立ち";
    if(clip.find("Walk")!=std::string::npos || clip.find("Run")!=std::string::npos || clip.find("Strafe")!=std::string::npos)text+=" 移動 歩行 走行";
    const auto lower=[](std::string s){for(char& c:s)if(c>='A' && c<='Z')c+='a'-'A';return s;};
    const auto haystack=lower(text);std::istringstream words(lower(m_MotionSearch));std::string word;
    while(words>>word)if(haystack.find(word)==std::string::npos)return false;
    return true;
}

void AnimationEditorScene::PreparePoseForGameplayTest()
{
    // A connection/time-settings task must never opt a separate pose draft into gameplay.
    if((m_PlannerPage==1 || m_PlannerPage==2) && !m_Clip.EnabledInGame){
        Remember();m_Clip.EnabledInGame=true;Changed();
    }
}

void AnimationEditorScene::DrawPlannerNavigation()
{
    ImGui::TextUnformatted("1. 調整する対象を選ぶ");
    int model=m_Model;
    ImGui::SetNextItemWidth(-1);
    if(ImGui::Combo("##PoseModel",&model,ModelLabels,static_cast<int>(std::size(ModelLabels))))Request(ChangeModel,model);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##MotionSearch","動作を検索: 攻撃 / 回避 / パリィ / Idle",m_MotionSearch,std::size(m_MotionSearch));
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##PoseClip",ClipLabel(m_ClipIndex),ImGuiComboFlags_HeightLarge)){
        int count=0;
        for(int i=0;i<ClipCount;++i){
            const bool available=!m_Mesh.GetClipSourcePath(PlayerModelAssets::Clips[i]).empty();
            if((!available && !m_ShowUnavailableMotions) || !MatchesMotionSearch(i))continue;
            ++count;ImGui::BeginDisabled(!available);
            if(ImGui::Selectable(ClipLabel(i),i==m_ClipIndex))Request(ChangeClip,i);
            ImGui::EndDisabled();
            if(!available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("このモデルには対応するモーション素材がありません。");
        }
        if(!count)ImGui::TextWrapped("一致する動作がありません。検索語を短くするか、検索を消してください。");
        ImGui::EndCombo();
    }
    if(m_MotionSearch[0] && ImGui::SmallButton("検索を消して全動作を見る"))m_MotionSearch[0]=0;
    ImGui::TextUnformatted("2. 調整したいことを選ぶ");
    int page=m_PlannerPage;ImGui::SetNextItemWidth(-1);
    if(ImGui::Combo("##PlannerTask",&page,
        "攻撃の時間・入力の受け付けを調整\0身体や剣の姿勢を直す\0区間ごとの速さ・長さを変える\0前後の動作をなめらかにつなぐ\0"))SelectPlannerPage(page);
    constexpr const char* guides[]{
        "項目名を選ぶと説明が出ます。攻撃を選び、溜め・振り・次段の受け付けを調整します。",
        "下で時刻を選ぶ → 左で部位を選ぶ → 角度や位置を変更。前後のキーの間は補間されます。",
        "下で動きを確認 → 左で変更区間を追加 → 区間の秒数を調整。長くするとゆっくり動きます。",
        "下で「次の動作」を選ぶ → 接続時間や接地を調整 →「前後を連続再生」で確認します。"};
    ImGui::TextWrapped("%s",guides[m_PlannerPage]);
    if(m_ShowOriginal){
        ImGui::TextWrapped("現在は保存編集なしの比較表示です。編集結果を見るときは切り替えてください。");
        if(ImGui::SmallButton("編集後の動きを表示"))m_ShowOriginal=false;
    }
}

void AnimationEditorScene::DrawPlannerSaveSummary()
{
    if(!ImGui::CollapsingHeader("3. 保存される内容・適用先を確認"))return;
    ImGui::TextWrapped("姿勢・区間: %s / 対象 %s・%s",m_Dirty?"未保存":"変更なし",ModelLabels[m_Model],ClipLabel(m_ClipIndex));
    ImGui::TextWrapped("姿勢の本編適用: %s。オフでも工房でのプレビューはできます。",m_Clip.EnabledInGame?"オン（保存後、次のステージから）":"オフ（工房のみ）");
    ImGui::TextWrapped("接続: %s / 接続元 %s の組合せ一式",m_PairDirty || m_ConnectionDirty || m_MotionDirty?"未保存":"変更なし",ClipLabel(m_ClipIndex));
    ImGui::TextWrapped(m_Model==EnemyAnimationAssets::PoseModel?
        "通常敵の比較用pairは工房のみ。本編への対応は各接続欄の説明を確認してください。":
        m_Model==DungeonBossAssets::PoseModel?"ボスの接続保存は次のステージから反映します。姿勢の適用チェックとは独立しています。":
        "接続は各欄の「本編に反映」の説明が適用範囲です。比較専用の組合せもあります。");
    const auto current=PlannerTuning::Capture();const auto& saved=PlannerTuning::Saved();
    int commonCount=0;
    for(size_t i=0;i<current.size();++i)if(PlannerTuning::Fields()[i].Storage==0 && current[i]!=saved[i])++commonCount;
    ImGui::Text("本編の共通設定: 未保存 %d 項目",commonCount);
    if(PlannerTuning::Dirty(0))ImGui::TextWrapped("保存は他のモデルで変更した共通設定も含みます。「攻撃の時間・入力」の「保存前に変更を確認」で差分を確認できます。");
    if(ImGui::TreeNode("保存先・内部情報")){
        ImGui::TextWrapped("姿勢・速度: %s",PosePath(m_Clip.Name).c_str());
        ImGui::TextWrapped("比較・ボス接続: %s.pair",PosePath(m_Clip.Name).c_str());
        ImGui::TextWrapped("本編の共通設定: %s",PlannerTuning::SaveName(0));
        ImGui::TextWrapped("足・接続の詳細設定は各接続欄で保存先を確認できます。元のFBXを上書きしません。");
        ImGui::TreePop();
    }
}
