// Included by the Debug overlay, where the game input capture is already active.
namespace
{
    namespace PbrUi
    {
        using namespace PbrTuning;

        void Help(const char* description)
        {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
                ImGui::TextUnformatted(description);
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }

        template<class T>
        bool Edit(const Field<T>& field, T& values, bool compact=false)
        {
            auto* value = &(values.*field.Row).x + field.Component;
            std::string japaneseLabel=field.Label;
            if(const auto english=japaneseLabel.find(" (");english!=std::string::npos)japaneseLabel.erase(english);
            const char* label = compact ? "##Value" : japaneseLabel.c_str();
            bool changed = false;
            const auto combo = [&](const char* const* items, int count)
            {
                int selection = std::clamp(static_cast<int>(*value + .5f), 0, count - 1);
                if (!ImGui::Combo(label, &selection, items, count)) return false;
                *value = static_cast<float>(selection);
                return true;
            };
            switch (field.Widget)
            {
            case Control::Toggle:
            case Control::MapToggle:
            {
                bool enabled = *value >= .5f;
                if (ImGui::Checkbox(label, &enabled))
                {
                    changed = true;
                    *value = enabled ? 1.0f : 0.0f;
                }
                break;
            }
            case Control::MapBlend:
            {
                const char* items[] = {"固定値", "マップ×係数"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::Model:
            {
                const char* items[] = {"標準 (Standard)", "布 (Cloth)", "表面下散乱 (Subsurface)", "照明なし (Unlit)"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::Alpha:
            {
                const char* items[] = {"不透明 (Opaque)", "切り抜き (Cutout)", "半透明 (Blend)"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::ToneMap:
            {
                const char* items[] = {"クリップ (Clamp)", "Reinhard", "ACES近似 (ACES Fit)"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::Environment:
            {
                const char* items[] = {"なし (Off)", "白色スタジオ (Studio)", "暖色の洞窟 (Cavern)"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::Bloom:
            {
                const char* items[] = {"既存の松明設定 (Inherit)", "無効 (Off)", "有効 (On)"};
                changed = combo(items, IM_ARRAYSIZE(items));
                break;
            }
            case Control::Color:
                changed = ImGui::ColorEdit3(label, value,ImGuiColorEditFlags_Float);
                break;
            case Control::Vector:
                changed = ImGui::DragFloat3(label, value, (field.Max - field.Min) * .005f,
                    field.Min, field.Max, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                break;
            default:
                changed = ImGui::DragFloat(label, value, (field.Max - field.Min) * .005f,
                    field.Min, field.Max, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                break;
            }
            Help(field.Help);
            return changed;
        }

        const DrawnMaterial* SelectMaterial(Scope& scope)
        {
            static std::string modelKey, sharedKey;
            static int editScope = static_cast<int>(Scope::Role);
            std::map<std::string, std::string> models;
            std::map<std::string, const DrawnMaterial*> materials;
            std::map<std::string, const DrawnMaterial*> instances;
            const auto model = [](const DrawnMaterial& entry) { return entry.Scope + " / " + entry.Source.Asset; };
            const auto& drawn = DrawnMaterials();
            for (const auto& [id, entry] : drawn)
            {
                if (entry.Seen != Frame()) continue;
                const auto label = model(entry);
                models.emplace(label, label);
            }
            if (models.empty())
            {
                ImGui::TextUnformatted("ゲーム画面で描画されているモデルを選べます。");
                return nullptr;
            }
            if (!models.contains(modelKey)) modelKey = models.begin()->first;
            if (ImGui::BeginCombo("モデル (Model)", modelKey.c_str()))
            {
                for (const auto& [id, label] : models)
                    if (ImGui::Selectable(label.c_str(), id == modelKey)) modelKey = id;
                ImGui::EndCombo();
            }
            for (const auto& [id, entry] : drawn)
                if (entry.Seen == Frame() && model(entry) == modelKey) materials.try_emplace(entry.SharedKey, &entry);
            if (!materials.contains(sharedKey)) sharedKey = materials.begin()->first;
            if (ImGui::BeginCombo("材質 (Material)", materials.at(sharedKey)->Source.Name.c_str()))
            {
                for (const auto& [id, entry] : materials)
                {
                    ImGui::PushID(id.c_str());
                    if (ImGui::Selectable(entry->Source.Name.c_str(), id == sharedKey)) sharedKey = id;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            const DrawnMaterial* selected = materials.at(sharedKey);
            for (const auto& [id, entry] : drawn)
                if (entry.Seen == Frame() && entry.SharedKey == sharedKey && !entry.Instance.empty())
                    instances.emplace(entry.Instance, &entry);
            static std::string instance;
            const char* scopes[] = {"アセットを使う全対象 (Asset)", "同じ役割の共有材質 (Role)", "選択中の個体 (Instance)"};
            if (instances.empty() && editScope == static_cast<int>(Scope::Instance)) editScope = static_cast<int>(Scope::Role);
            ImGui::Combo("適用範囲 (Scope)", &editScope, scopes, instances.empty() ? 2 : 3);
            scope = static_cast<Scope>(editScope);
            Help("同じ項目に設定がある場合は、個体、役割、アセットの順で優先します。");
            if (scope == Scope::Instance)
            {
                if (!instances.contains(instance)) instance = instances.begin()->first;
                if (ImGui::BeginCombo("個体 (Instance)", instance.c_str()))
                {
                    for (const auto& [id, entry] : instances)
                        if (ImGui::Selectable(id.c_str(), id == instance)) instance = id;
                    ImGui::EndCombo();
                }
                selected = instances.at(instance);
            }
            const char* appliesTo = scope == Scope::Instance ? selected->Instance.c_str() : scopes[editScope];
            ImGui::TextWrapped("%s / %s", selected->Source.Name.c_str(), appliesTo);
            ImGui::TextDisabled("%s", selected->Source.Asset.c_str());
            return selected;
        }

        const char* MaterialDependency(const Field<MaterialValues>& field, const MaterialValues& v, bool hasMap)
        {
            if (!hasMap) return "対応するマップが見つかりません。";
            if (field.Key == "AlphaCutoff" && (v.Modes.y < .5f || v.Modes.y > 1.5f))
                return "描画モードで「切り抜き」を選ぶと使えます。";
            if (field.Key == "Opacity" && v.Modes.y < .5f) return "切り抜きか半透明を選ぶと使えます。";
            const bool refractive = v.Modes.x < .5f && v.Modes.y > 1.5f;
            if (field.Key == "Reflectance" && refractive && v.Transmission.x > 0)
                return "透過が有効な間は、IORから界面の正面反射率を求めます。";
            if (field.Key == "Transmission" || field.Key == "IOR" || field.Key == "Thickness" ||
                field.Key == "MicroThickness" || field.Key == "Absorption" || field.Key == "Dispersion")
                if (!refractive) return "標準材質の描画モードで「半透明」を選ぶと使えます。";
            if (field.Key.starts_with("Subsurface") && (v.Modes.x < 1.5f || v.Modes.x > 2.5f))
                return "材質モデルで「表面下散乱」を選ぶと使えます。";
            if (v.Modes.x > 2.5f && (field.Tab == Page::Coating || field.Row == &MaterialValues::Shape ||
                field.Key == "DiffuseTransmission" || field.Key == "DiffuseTransmissionColor"))
                return "照明を受ける材質モデルで使えます。";
            return nullptr;
        }

        void DrawMaterialFields(Page page, const DrawnMaterial& selected, Scope scope)
        {
            const auto key = EditKey(selected, scope);
            auto values = EditValues(selected, scope);
            const auto fields = MaterialFields();
            for (size_t i = 0; i < fields.size(); ++i)
            {
                const auto& field = fields[i];
                if (field.Tab != page) continue;
                const bool hasMap = field.Texture == Map::Count ||
                    (selected.Source.AvailableMaps & (1u << static_cast<unsigned>(field.Texture))) != 0;
                const char* dependency = MaterialDependency(field, values, hasMap);
                ImGui::PushID(static_cast<int>(i));
                ImGui::BeginDisabled(dependency != nullptr);
                if (Edit(field, values)) SetField(key, i, values);
                if (dependency) Help(dependency);
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::SmallButton("初期値")) ResetField(key, i);
                if (field.Widget == Control::MapBlend || field.Widget == Control::MapToggle)
                {
                    const char* texture = hasMap ? selected.Source.Textures[static_cast<size_t>(field.Texture)].c_str()
                                                 : "対応するマップがありません";
                    ImGui::TextDisabled("%s", texture);
                }
                ImGui::PopID();
            }
        }

        void DrawSceneFields(Page page, int lightGroup=0)
        {
            auto& values = PbrTuning::Scene();
            const bool title=&PbrTuning::Scene()==&PbrTuning::Scene(true);
            const auto defaults = SceneDefaults(title);
            if(!ImGui::BeginTable("RenderValues",3,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_RowBg))return;
            ImGui::TableSetupColumn("項目",ImGuiTableColumnFlags_WidthStretch,1.6f);
            ImGui::TableSetupColumn("値",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupColumn("戻す",ImGuiTableColumnFlags_WidthFixed,52.f);
            for (const auto& field : SceneFields())
            {
                if (field.Tab != page || field.Key == "Enabled") continue;
                if(title && (field.Key.starts_with("RimEnemy") || field.Key.starts_with("EnemyFill") || field.Key=="Shadow"))continue;
                if(page==Page::Lights && lightGroup==1 && !field.Key.starts_with("Rim"))continue;
                if(page==Page::Lights && lightGroup==2 && field.Key.starts_with("Rim"))continue;
                ImGui::PushID(field.Key.data(), field.Key.data() + field.Key.size());
                ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
                std::string label=field.Label;if(auto pos=label.find(" (");pos!=std::string::npos)label.erase(pos);
                ImGui::TextWrapped("%s",label.c_str());Help(field.Help);
                ImGui::TableSetColumnIndex(1);ImGui::SetNextItemWidth(-FLT_MIN);
                const char* dependency = nullptr;
                if (values.Lighting.x < .5f && (field.Row == &SceneValues::Direction ||
                    field.Row == &SceneValues::DirectionalColor || field.Row == &SceneValues::Ambient ||
                    (field.Row == &SceneValues::Lighting && field.Component > 0)))
                    dependency = "既存ライトの上書きを有効にすると反映されます。";
                else if (values.Environment.x < .5f &&
                    ((field.Row == &SceneValues::Environment && field.Component > 0) ||
                     field.Row == &SceneValues::EnvironmentMix))
                    dependency = "反射環境マップを選ぶと使えます。";
                else if (values.RimControl.x < .5f &&
                    ((field.Row == &SceneValues::RimControl && field.Component > 0) ||
                     field.Row == &SceneValues::RimPlayer || field.Row == &SceneValues::RimEnemy ||
                     field.Row == &SceneValues::RimSword || field.Row == &SceneValues::RimRoles ||
                     field.Row == &SceneValues::RimWidthScale))
                    dependency = "キャラクターの輪郭光を有効にすると使えます。";
                else if (values.EnemyFill.w <= 0 && field.Row == &SceneValues::EnemyFillControl)
                    dependency = "敵の暗部補助強度を上げると使えます。";
                else if ((field.Row == &SceneValues::Grade || (field.Row == &SceneValues::WhiteBalanceBloom && field.Component < 2))
                    && values.Options.w < .5f)
                    dependency = "露出と色調を有効にすると反映されます。";
                else if (field.Key == "BloomIntensity" && values.WhiteBalanceBloom.z < 1.5f)
                    dependency = "光のにじみを「有効」にすると使えます。";
                else if ((field.Row == &SceneValues::Reflections && field.Component > 0 && values.Reflections.x < .5f) ||
                    (field.Row == &SceneValues::Fog && field.Component > 0 && values.Fog.x < .5f) ||
                    (field.Row == &SceneValues::FogColor && values.Fog.x < .5f))
                    dependency = "対応する画面効果を有効にすると使えます。";
                ImGui::BeginDisabled(dependency != nullptr);
                Edit(field, values,true);
                if (dependency) Help(dependency);
                ImGui::EndDisabled();
                ImGui::TableSetColumnIndex(2);
                if (ImGui::SmallButton("初期値"))
                {
                    auto* destination = &(values.*field.Row).x + field.Component;
                    const auto* source = &(defaults.*field.Row).x + field.Component;
                    const int count = field.Widget == Control::Color || field.Widget == Control::Vector ? 3 : 1;
                    for (int i = 0; i < count; ++i) destination[i] = source[i];
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
            if (page == Page::Lights && *PbrEnvironment::Status())
                ImGui::TextWrapped("%s", PbrEnvironment::Status());
        }
    }

    void DrawPbrTuningPanel()
    {
        using namespace PbrTuning;
        static int target=Game::GetInstance() && Game::GetInstance()->GetCurrentSceneName()==TITLE?1:0;
        const char* targets[]={"本編だけ","タイトルだけ"};
        ImGui::Combo("照明・画面効果の適用先",&target,targets,IM_ARRAYSIZE(targets));
        const PbrTuning::SceneScope editingScene(target==1);
        ImGui::TextWrapped("適用先：%s。別の画面の明るさは変えません。タイトルのモデル照明は「タイトル・リザルト」からも調整できます。",targets[target]);
        ImGui::TextWrapped("変更は即時反映。Ctrl＋クリックで直接入力し、各行の「初期値」で戻せます。");
        bool live=PbrTuning::Scene().Options.x>=.5f;
        if(ImGui::Checkbox("描画の拡張設定を有効にする",&live))PbrTuning::Scene().Options.x=live?1.f:0.f;
        bool stageExtended=PbrTuning::Scene().Lighting.w>=.5f;
        if(ImGui::Checkbox("ステージの拡張材質を使う",&stageExtended))PbrTuning::Scene().Lighting.w=stageExtended?1.f:0.f;
        ImGui::TextWrapped("OFF: 壁・床・天井は従来の描画。松明の炎・光源はそのまま使います。プレイヤー・敵・剣のPBRは維持します。初期値は本編OFF、タイトルONです。");
        if(ImGui::CollapsingHeader("見た目の技術を個別に比較",ImGuiTreeNodeFlags_DefaultOpen)){
            auto& scene=PbrTuning::Scene();
            ImGui::TextWrapped("技術名ごとに今の画面でON/OFFを比較します。値はすぐ反映。保存は下の「描画設定を保存」。本編とタイトルは上の適用先で切り替えます。");
            const auto toggle=[](const char* label,float& value,const char* explanation,const char* dependency=nullptr){
                bool on=value>=.5f;
                if(ImGui::Checkbox(label,&on))value=on?1.f:0.f;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s%s%s",explanation,dependency?"\n":"",dependency?dependency:"");
            };
            ImGui::TextDisabled("地形の追加描画");
            ImGui::TextWrapped("法線マップ（Normal Mapping）は面の細かな凹凸を光へ反映します。壁・床・天井を個別に切り替え、下の強さで差を確認できます。");
            StageSurfacePanel::Draw(live && stageExtended);
            ImGui::TextDisabled("その他の現在の描画");
            toggle("リムライト（輪郭光）",scene.RimControl.x,"ON: プレイヤー・敵・剣の縁に光を加えます。OFF: 輪郭光を外します。",
                !live?"拡張PBRがOFFの間は画面へ反映されません。":nullptr);
            toggle("SSR（画面空間反射）",scene.Reflections.x,"ON: 画面に映る不透明物を反射に使います。OFF: SSRを外します。",
                !live?"拡張PBRがOFFの間は画面へ反映されません。":nullptr);
            toggle("カラーグレーディング（露出・トーンマップ）",scene.Options.w,"ON: 露出・色調補正を適用します。OFF: 補正を外します。");
            toggle("フォグ（距離の霧）",scene.Fog.x,"ON: 遠景を霧色に寄せます。OFF: 距離の霧を外します。");
            int ibl=std::clamp(static_cast<int>(scene.Environment.x+.5f),0,2);
            const char* iblModes[]={"OFF","白色スタジオ","暖色の洞窟"};
            if(ImGui::Combo("IBL（環境マップ照明・反射）",&ibl,iblModes,IM_ARRAYSIZE(iblModes)))scene.Environment.x=static_cast<float>(ibl);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("OFFで環境マップの拡散光と反射を外します。選んだ環境で鎧・剣の光沢と暗部の明るさが変わります。");
            int bloom=std::clamp(static_cast<int>(scene.WhiteBalanceBloom.z+.5f),0,2);
            const char* bloomModes[]={"既存の松明設定に従う","OFF","ON"};
            if(ImGui::Combo("ブルーム（光のにじみ）",&bloom,bloomModes,IM_ARRAYSIZE(bloomModes)))scene.WhiteBalanceBloom.z=static_cast<float>(bloom);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("ONで明るい部分のにじみを加えます。既存設定に従う場合は松明の設定も確認してください。");
            ImGui::TextWrapped("戦闘通知・所有管理は描画効果ではありません。血の反射は血と地形材質のPBR値で決まり、単独の技術スイッチはありません。");
        }
        if(ImGui::Button("描画設定を保存")){if(GameTuning::SavePbrTuning())PlannerTuning::MarkSaved(1);}
        ImGui::SameLine();if(ImGui::Button("描画設定を再読込")){if(GameTuning::LoadPbrTuning())PlannerTuning::MarkSaved(1);}
        ImGui::TextWrapped("%s",GameTuning::GetPbrTuningFilePath());
        ImGui::TextWrapped("%s",FileMessage());
        static int section=0;
        const char* sections[]={"輪郭光（リムライト）","照明・環境光・敵の補助光","露出・ブルーム・反射・霧","基本材質","コーティング・反射","透過・布・表面下散乱","描画の比較・診断"};
        ImGui::Combo("描画を調整する項目",&section,sections,IM_ARRAYSIZE(sections));
        ImGui::Separator();
        if(section==0){
            ImGui::TextWrapped("鎧・敵・剣の外形だけを照らします。幅は小さいほど細く、強度は大きいほど明るくなります。色はRGBの0～1、幅と強度は相対値です。");
            PbrUi::DrawSceneFields(Page::Lights,1);
        }else if(section==1){
            ImGui::TextWrapped("方向光・環境光・追加ライトを調整します。距離はゲーム内の単位、明るさは倍率です。各項目にマウスを重ねると説明を表示します。");
            PbrUi::DrawSceneFields(Page::Lights,2);
        }else if(section==2){
            ImGui::TextWrapped("露出はEV（+1で線形輝度2倍）。ブルームは強い光のにじみを調整します。");
            PbrUi::DrawSceneFields(Page::Post);
        }else if(section<6){
            Scope scope=Scope::Role;
            if(const auto* material=PbrUi::SelectMaterial(scope)){
                ImGui::TextWrapped("材質の適用先：選択したアセット／役割／個体。ライトの設定とは別に適用します。");
                const Page pages[]={Page::Basic,Page::Coating,Page::Transmission};
                PbrUi::DrawMaterialFields(pages[section-3],*material,scope);
                if(ImGui::Button("選択材質を初期値へ戻す"))ResetMaterial(EditKey(*material,scope));
            }
        }else{
            ImGui::Checkbox("固定照明・固定露出で比較",&FixedComparison());
            const char* modes[]={"完成画面","基本色","粗さ","金属度","法線","環境遮蔽"};
            ImGui::Combo("一時的な確認表示",&DiagnosticView(),modes,IM_ARRAYSIZE(modes));
            ImGui::TextWrapped("診断後は「完成画面」に戻してください。確認表示は通常設定とは別です。");
        }
    }
}
