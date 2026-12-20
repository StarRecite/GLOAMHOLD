using QuickParameter=PlannerTuning::Field;
auto& QuickParameters(){return PlannerTuning::Fields();}
std::filesystem::path QuickFavoritesPath();
std::set<std::string>& QuickFavorites();
void DrawSurfaceComparison();

inline bool PlannerMatches(const std::string& text,const char* query)
{
    return PlannerSearch::Score(text,query)>=0;
}

bool DrawPlannerValues(const char* motion,int model,const std::function<void()>& remember,bool bodyAvailable=true)
{
    const bool workshop=motion!=nullptr;
    static char queries[2][128]{};char* query=queries[workshop];
    static int categories[2]{};int& category=categories[workshop];
    static bool details[2]{},changedOnly[2]{},relatedOnly=true,favoritesOnly=false;
    static int selected=-1;static std::string error;
    auto& suggestion=PlannerSuggestion::Current();
    bool changed=false;auto& fields=QuickParameters();const auto& saved=PlannerTuning::Saved();
    ImGui::TextWrapped("適用先: %s",workshop?"本編と同じ設定。モデル別の姿勢・区間保存とは別です":"本編・タイトルは項目名で区別します。詳しい対象は項目を選んで確認できます");
    const bool dirty=PlannerTuning::Dirty(workshop?0:-1);
    ImGui::TextColored(dirty?ImVec4(1,.7f,.3f,1):ImVec4(.5f,.9f,.65f,1),dirty?"共通設定: 未保存（現在の実行に一時反映）":"共通設定: 保存済み");
    if(!workshop){
        ImGui::BeginDisabled(PlannerTuning::Edits().Undo.empty());if(ImGui::Button("元に戻す [Ctrl+Z]"))PlannerTuning::Edits().Back();ImGui::EndDisabled();
        ImGui::SameLine();ImGui::BeginDisabled(PlannerTuning::Edits().Redo.empty());if(ImGui::Button("やり直す [Ctrl+Y]"))PlannerTuning::Edits().Forward();ImGui::EndDisabled();
    }
    if(!workshop && !suggestion.Data.Items.empty()){
        ImGui::SeparatorText("Codexが選んだ調整項目");
        ImGui::TextWrapped("依頼: %s",suggestion.Data.Intent.c_str());
        ImGui::TextWrapped("項目の選定と理由はCodexの提案です。受信だけでは設定値を変更・保存しません。以下の操作は既存の調整へ反映されます。");
        if(ImGui::SmallButton(suggestion.Show?"通常検索に戻る":"Codexの提案を見る"))suggestion.Show=!suggestion.Show;
    }
    if(ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F))ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);if(ImGui::InputTextWithHint("##PlannerQuery","通常検索: 比較一覧 / 設定一覧 / 溜め / 壁 / 補間",query,128) && !workshop)suggestion.Show=false;
    if(ImGui::SmallButton("オン・オフの設定一覧")){std::snprintf(query,128,"%s","設定一覧");if(!workshop)suggestion.Show=false;}
    if(!workshop){ImGui::SameLine();if(ImGui::SmallButton("比較一覧")){std::snprintf(query,128,"%s","比較一覧");suggestion.Show=false;}}
    const bool codexView=!workshop && suggestion.Show && !suggestion.Data.Items.empty();
    const auto proposed=codexView?PlannerSuggestion::Indices():std::vector<int>{};
    static std::uint64_t selectedRevision=0;
    if(codexView && selectedRevision!=suggestion.Revision){selected=-1;selectedRevision=suggestion.Revision;}
    const bool toggleList=codexView?std::all_of(proposed.begin(),proposed.end(),[&](int i){return fields[i].IsToggle();}):PlannerSearch::ToggleList(query);
    const bool comparisonList=!codexView && !workshop && PlannerSearch::ComparisonList(query);
    if(!workshop && !comparisonList){
        auto& scene=PbrTuning::Scene(Game::GetInstance() && Game::GetInstance()->GetCurrentSceneName()==TITLE);
        bool stageExtended=scene.Lighting.w>=.5f;
        if(ImGui::Checkbox("ステージの拡張材質を使う",&stageExtended))scene.Lighting.w=stageExtended?1.f:0.f;
        ImGui::TextWrapped("OFFで松明に照らされる壁・床・天井を従来描画へ。炎・光源と人物のPBRは残ります。");
        StageSurfacePanel::Draw(scene.Options.x>=.5f && stageExtended);
    }
    static bool previousToggleList[2]{};
    if(toggleList && !previousToggleList[workshop]){category=0;changedOnly[workshop]=false;if(!workshop)favoritesOnly=false;}
    if(comparisonList){category=0;changedOnly[workshop]=false;favoritesOnly=false;}
    previousToggleList[workshop]=toggleList;
    const auto filter=toggleList?PlannerSearch::ToggleQuery(query):std::string(query);
    const auto listCategory=PlannerSearch::ToggleCategory(query);
    ImGui::BeginDisabled(codexView || comparisonList);
    if(workshop){ImGui::Checkbox("選んだ動作の関連項目だけ",&relatedOnly);}
    else {ImGui::Combo("分類",&category,"すべて\0移動\0戦闘\0敵\0カメラ\0描画\0サウンド\0入力\0アニメーション\0");}
    ImGui::Checkbox("詳細設定も表示",&details[workshop]);ImGui::SameLine();ImGui::Checkbox("未保存だけ",&changedOnly[workshop]);
    if(!workshop)ImGui::Checkbox("お気に入りだけ（項目の右クリックで登録）",&favoritesOnly);
    ImGui::EndDisabled();
    ImGui::TextWrapped("ドラッグで変更 / Ctrl+クリックで直接入力 / Shiftで粗く、Altで細かく調整");
    const char* groups[]{"すべて","移動","戦闘","敵","カメラ","描画","サウンド","入力","アニメーション"};
    std::vector<int> visible;
    if(codexView){visible=proposed;ImGui::TextWrapped("Codexの提案を表示中です。通常検索の分類・お気に入り・未保存フィルターは適用しません。");}
    else for(int i=0;i<int(fields.size());++i){
        const auto& f=fields[i];
        const bool enemyProfile=f.Key.starts_with("EnemyAttackProfile.");
        const bool bossProfile=f.Key.starts_with("Boss.AttackProfile.");
        const bool actorProfile=enemyProfile || bossProfile;
        if(workshop && actorProfile){
            if(!f.Workshop)continue;
            if(model==EnemyAnimationAssets::PoseModel ? !enemyProfile :
                model==PlayerPoseAnimation::DungeonBossModel ? !bossProfile : true)continue;
            const std::string_view clip=motion;
            const bool matched=clip=="Attack01" ? f.Key.find(".Standard.")!=std::string::npos ||
                f.Key.find(".Delayed.")!=std::string::npos || f.Key.find(".GapCloser.")!=std::string::npos :
                clip==EnemyAnimationAssets::QuickClip ? f.Key.find(".Quick.")!=std::string::npos :
                clip==EnemyAnimationAssets::SweepClip && f.Key.find(".Sweep.")!=std::string::npos;
            if(!matched)continue;
        }
        if(workshop && model==PlayerPoseAnimation::DungeonBossModel && !bossProfile)continue;
        if(workshop && model==EnemyAnimationAssets::PoseModel && !enemyProfile && !f.Key.starts_with("AnimationPhase.Enemy"))continue;
        if(workshop && model!=EnemyAnimationAssets::PoseModel && f.Key.starts_with("AnimationPhase.Enemy"))continue;
        if(workshop && !f.Workshop)continue;
        if(!workshop && category && f.Category!=groups[category])continue;
        if(!workshop && favoritesOnly && !QuickFavorites().contains(f.Key))continue;
        if(!details[workshop] && !f.Basic && !query[0] && !actorProfile)continue;
        if(changedOnly[workshop] && saved[i]==f.Read())continue;
        if(toggleList && !f.IsToggle())continue;
        if(!listCategory.empty() && f.Category!=listCategory)continue;
        if(!PlannerMatches(f.Search,filter.c_str()))continue;
        if(workshop && relatedOnly && !query[0]){
            const std::string clip=motion;
            const bool attack=clip.starts_with("Attack");const bool dodge=clip.starts_with("Dodge");
            if(f.Key.find("Attack")!=std::string::npos && !attack)continue;
            if(f.Key.find("Dodge")!=std::string::npos && !dodge)continue;
            if(f.Key.find("Jump")!=std::string::npos && clip!="Jump")continue;
            if(f.Key.find("Grounding")!=std::string::npos && !attack && !dodge)continue;
        }
        visible.push_back(i);
    }
    ImGui::Text("表示 %zu 項目",visible.size()+(comparisonList?3u:0u));
    if(selected>=0 && selected<int(fields.size())){
        const auto& f=fields[selected];
        ImGui::SeparatorText(f.Label.c_str());ImGui::TextWrapped("%s",f.Help.c_str());
        ImGui::TextWrapped("単位: %s / 範囲 %.4g ～ %.4g / 刻み %.4g",f.Unit.c_str(),f.Minimum,f.Maximum,f.Step);
        ImGui::TextWrapped("対象: %s\n反映: %s",f.Target.c_str(),f.Timing.c_str());
        ImGui::TextWrapped("保存先: %s",PlannerTuning::SaveName(f.Storage));
        if(!f.Disabled.empty())ImGui::TextWrapped("無効の理由: %s",f.Disabled.c_str());
        if(!workshop && f.Workshop && ImGui::Button("この項目をアニメーション工房で開く")){
            AnimationEditorScene::RequestPlannerMotion(f.Key);
            Game::GetInstance()->RequestSceneChange(ANIMATION_EDITOR);
        }
        if(ImGui::TreeNode("内部名・保存値を確認")){ImGui::TextWrapped("%s\n最後の保存値 %.5g / 初期値 %.5g",f.Key.c_str(),saved[selected],f.Default);ImGui::TreePop();}
    }
    if(!error.empty())ImGui::TextWrapped("%s",error.c_str());
    if(ImGui::Button("保存前に変更を確認"))ImGui::OpenPopup("共通設定の変更点");
    ImGui::SameLine();
    if(ImGui::Button("表示中を保存値へ戻す")){if(PlannerTuning::RestoreFields(visible,false,error)){remember();changed=true;}}
    if(ImGui::Button("表示中を初期値へ戻す")){if(PlannerTuning::RestoreFields(visible,true,error)){remember();changed=true;}}
    ImGui::SameLine();if(ImGui::Button("ファイルを再読込")){
        remember();const bool ini=GameTuning::LoadFromFile();
        const bool pbr=!workshop && GameTuning::LoadPbrTuning(),title=!workshop && PresentationTrial::Load();
        if(ini)PlannerTuning::MarkSaved(0);if(pbr)PlannerTuning::MarkSaved(1);if(title)PlannerTuning::MarkSaved(2);
        if(ini && (workshop || pbr && title)){changed=true;error="ファイルの保存値を読み込みました。";}
        else error="再読込に失敗しました。現在の値は保持されています。";
    }
    if(ImGui::BeginPopupModal("共通設定の変更点",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::TextWrapped("保存対象: 未保存の共通設定・描画・タイトル。姿勢・区間・接続ファイル、配置は各編集画面で保存します。");
        ImGui::BeginChild("Changes",ImVec2(540,260),true);
        for(size_t i=0;i<fields.size();++i)if((!workshop || fields[i].Storage==0) && fields[i].Read()!=saved[i])ImGui::TextWrapped("%s: %.5g → %.5g [%s]",fields[i].Label.c_str(),saved[i],fields[i].Read(),PlannerTuning::SaveName(fields[i].Storage));
        if(PlannerTuning::Capture().Materials!=saved.Materials)ImGui::TextWrapped("材質の個別調整も変更されています。保存先: PbrTuning.txt（材質の詳細画面で確認できます）");
        ImGui::EndChild();
        if(ImGui::Button("共通設定を保存")){
            if(PlannerTuning::SaveAll(workshop?0:-1)){error="変更した設定を保存しました。";ImGui::CloseCurrentPopup();}
            else error="保存に失敗しました。旧ファイルと未保存の編集を保持しています。";
        }
        ImGui::SameLine();if(ImGui::Button("編集へ戻る"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }
    if(comparisonList)ImGui::TextWrapped("同じ場所でON/OFFを切り替え、背後のゲーム画面を比較できます。照明条件やカメラ位置を揃えてご覧ください。壁・床・天井の法線マップは表の下にあります。");
    if(toggleList)changed=PlannerTuning::DrawToggleOverview(visible,selected,model,remember,error,codexView)||changed;
    else if(ImGui::BeginTable("PlannerValues",3,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_Resizable)){
        ImGui::TableSetupColumn("項目（選ぶと説明）",ImGuiTableColumnFlags_WidthStretch,1.5f);
        ImGui::TableSetupColumn("現在値",ImGuiTableColumnFlags_WidthStretch,1);
        ImGui::TableSetupColumn("復帰",ImGuiTableColumnFlags_WidthFixed,55);ImGui::TableHeadersRow();
        std::string previousGroup;
        for(int index:visible){
            auto& f=fields[index];
            if(codexView)if(const auto* item=PlannerSuggestion::Find(f.Key);item && item->Group!=previousGroup){ImGui::TableNextRow(ImGuiTableRowFlags_Headers);ImGui::TableSetColumnIndex(0);ImGui::TextWrapped("%s",item->Group.c_str());previousGroup=item->Group;}
            ImGui::PushID(f.Key.c_str());ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
            ImGui::TextWrapped("%s",(f.Label+(f.Read()!=saved[index]?" *":"")).c_str());
            if(ImGui::IsItemClicked())selected=index;
            if(codexView)PlannerSuggestion::DrawReason(f.Key);
            if(ImGui::BeginPopupContextItem("よく使う項目")){
                bool favorite=QuickFavorites().contains(f.Key);
                if(ImGui::MenuItem("お気に入り",nullptr,&favorite)){
                    if(favorite)QuickFavorites().insert(f.Key);else QuickFavorites().erase(f.Key);
                    std::ofstream out(QuickFavoritesPath());for(const auto& key:QuickFavorites())out<<key<<'\n';
                }ImGui::EndPopup();
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s\n単位: %s\n%s",f.Help.c_str(),f.Unit.c_str(),f.Timing.c_str());
            ImGui::TableSetColumnIndex(1);ImGui::SetNextItemWidth(-FLT_MIN);
            std::string disabled=PlannerTuning::DisabledReason(f,model);
            if(!bodyAvailable && (f.Key.find("Attack1Step")!=std::string::npos || f.Key.find("Attack1Hip")!=std::string::npos ||
                f.Key.find("Attack1Pelvis")!=std::string::npos ||
                f.Key.find("Attack1ReleaseTwist")!=std::string::npos || f.Key.find("Attack1LeftSupport")!=std::string::npos))
                disabled="選択した元モーションは全身補正の対象外です。素材の編集済み姿勢を優先します。";
            ImGui::BeginDisabled(!disabled.empty());
            float value=f.Read();bool edit;
            if(f.IsToggle()){bool on=value>=.5f;edit=ImGui::Checkbox("##Value",&on);value=on?1.f:0.f;}
            else edit=ImGui::DragFloat("##Value",&value,f.Step,f.Minimum,f.Maximum,f.Format,ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemActivated())remember();
            if(edit){if(PlannerTuning::Set(f,value,error))changed=true;}
            ImGui::EndDisabled();
            if(!disabled.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s",disabled.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(!f.Disabled.empty());
            if(ImGui::SmallButton("保存値")){remember();if(PlannerTuning::Set(f,saved[index],error))changed=true;}
            if(ImGui::SmallButton("初期値")){remember();if(PlannerTuning::Set(f,f.Default,error))changed=true;}
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if(comparisonList)DrawSurfaceComparison();
    return changed;
}

void DrawSurfaceComparison(){
    ImGui::SeparatorText("法線マップの比較（壁・床・天井）");
    auto& scene=PbrTuning::Scene(Game::GetInstance() && Game::GetInstance()->GetCurrentSceneName()==TITLE);
    bool stageExtended=scene.Lighting.w>=.5f;
    if(ImGui::Checkbox("ステージの拡張材質を使う",&stageExtended))scene.Lighting.w=stageExtended?1.f:0.f;
    ImGui::TextWrapped("各面の法線マップだけを切り替えます。描画の拡張設定またはステージの拡張材質がOFFなら凹凸は表示されません。材質設定は本編・タイトルで共通です。");
    const bool pbrEnabled=scene.Options.x>=.5f && scene.Lighting.w>=.5f;
    constexpr PbrTuning::Surface surfaces[]{PbrTuning::Surface::Wall,PbrTuning::Surface::Floor,PbrTuning::Surface::Ceiling};
    constexpr const char* names[]{"壁の法線マップ","床の法線マップ","天井の法線マップ"};
    if(!ImGui::BeginTable("SurfaceComparison",4,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_Resizable))return;
    ImGui::TableSetupColumn("技術・適用先",ImGuiTableColumnFlags_WidthStretch,1.2f);
    ImGui::TableSetupColumn("現在の設定",ImGuiTableColumnFlags_WidthStretch,.8f);
    ImGui::TableSetupColumn("ONにすると",ImGuiTableColumnFlags_WidthStretch,1.5f);
    ImGui::TableSetupColumn("OFFにすると",ImGuiTableColumnFlags_WidthStretch,1.5f);
    ImGui::TableHeadersRow();
    for(int i=0;i<3;++i){
        ImGui::PushID(i);auto values=PbrTuning::StageValues(surfaces[i]);bool on=values.Maps.y>=.5f;
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextWrapped("%s",names[i]);
        ImGui::TextWrapped("凹凸の強さ: %.2f 倍",values.Shape.w);
        ImGui::TableSetColumnIndex(1);
        if(ImGui::Checkbox(on?"ON###Normal":"OFF###Normal",&on))PbrTuning::SetStageNormalEnabled(surfaces[i],on);
        if(!pbrEnabled)ImGui::TextDisabled("ステージの拡張材質がOFFのため非表示");
        else ImGui::TextUnformatted(PlannerTuning::Dirty(1)?"描画設定に未保存の変更あり":"描画設定は保存済み");
        ImGui::TableSetColumnIndex(2);ImGui::TextWrapped("%sの細かな凹凸を照明と付着した血の反射へ反映します。",i==0?"壁":i==1?"床":"天井");
        ImGui::TableSetColumnIndex(3);ImGui::TextWrapped("%sを平らな面の法線で照らします。他の面は変えません。",i==0?"壁":i==1?"床":"天井");
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void DrawQuickTuningPanel(){
    DrawPlannerValues(nullptr,-1,[]{});
}
std::filesystem::path QuickFavoritesPath()
{return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(GameTuning::GetTuningFilePath()))).parent_path()/"DebugPanelFavorites.txt";}

std::set<std::string>& QuickFavorites()
{
    static auto favorites=[] {
        std::set<std::string> keys{"Action.MaxHp","Action.EnemyMaxHp","Boss.MaxHp",
            "Action.EnemyWalkSpeed","Action.EnemyMoveSpeed","Boss.WalkSpeed","Boss.MoveSpeed","Player.WalkSpeed","Player.RunSpeed",
            "EnemyAttackProfile.Standard.Damage","Boss.AttackProfile.Standard.Damage","Animation.BlendSec"};
        std::ifstream input(QuickFavoritesPath());
        if(input){keys.clear();std::string line;while(std::getline(input,line))if(!line.empty())keys.insert(line);}
        return keys;
    }();
    return favorites;
}
