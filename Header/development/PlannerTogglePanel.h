#pragma once
#include "PlannerTuning.h"
#include "PlannerSuggestionPanel.h"
#include "imgui/imgui.h"
#include <functional>

namespace PlannerTuning {
inline bool DrawToggleOverview(const std::vector<int>& visible,int& selected,int model,
    const std::function<void()>& remember,std::string& error,bool suggestion=false){
    bool changed=false;
    ImGui::TextWrapped("ON時とOFF時の違いを横に並べています。現在の設定はチェック欄と強調色で表示します。ONでも親機能や対象の条件を満たす必要があります。対象・反映時期も確認してください。");
    ImGui::TextWrapped("切替は現在の実行に反映します。保存は共通の「保存前に変更を確認」から行います。OFFで消えた演出は、ONへ戻しても過去の状態まで復元されません。");
    std::vector<std::string> groups;
    if(suggestion){for(const auto& item:PlannerSuggestion::Current().Data.Items)if(std::find(groups.begin(),groups.end(),item.Group)==groups.end())groups.push_back(item.Group);}
    else groups={"移動","戦闘","敵","カメラ","描画","サウンド","入力","アニメーション"};
    const auto groupFor=[&](int i){const auto& f=Fields()[i];const auto* item=suggestion?PlannerSuggestion::Find(f.Key):nullptr;return item?item->Group:f.Category;};
    for(const auto& category:groups){
        const auto count=std::count_if(visible.begin(),visible.end(),[&](int i){return groupFor(i)==category;});
        if(!count)continue;
        ImGui::SeparatorText(category.c_str());
        ImGui::PushID(category.c_str());
        if(ImGui::BeginTable("ToggleOverview",4,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_Resizable)){
            ImGui::TableSetupColumn("項目・適用先",ImGuiTableColumnFlags_WidthStretch,1.3f);
            ImGui::TableSetupColumn("現在の設定",ImGuiTableColumnFlags_WidthStretch,.8f);
            ImGui::TableSetupColumn("ONにすると",ImGuiTableColumnFlags_WidthStretch,1.5f);
            ImGui::TableSetupColumn("OFFにすると",ImGuiTableColumnFlags_WidthStretch,1.5f);ImGui::TableHeadersRow();
            for(int index:visible){
                auto& f=Fields()[index];if(groupFor(index)!=category)continue;
                ImGui::PushID(f.Key.c_str());ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
                ImGui::TextWrapped("%s%s",f.Label.c_str(),f.Read()!=Saved()[index]?" *":"");
                if(ImGui::IsItemClicked())selected=index;
                if(suggestion)PlannerSuggestion::DrawReason(f.Key);
                ImGui::TextWrapped("対象: %s",f.Target.c_str());ImGui::TextWrapped("反映: %s",f.Timing.c_str());
                if(ImGui::SmallButton("詳細"))selected=index;
                ImGui::BeginDisabled(!f.Disabled.empty());
                if(ImGui::SmallButton("保存値へ戻す")){remember();if(Set(f,Saved()[index],error))changed=true;}
                if(ImGui::SmallButton("初期値へ戻す")){remember();if(Set(f,f.Default,error))changed=true;}
                ImGui::EndDisabled();ImGui::TableSetColumnIndex(1);
                const auto disabled=DisabledReason(f,model);bool on=f.Read()>=.5f;
                ImGui::BeginDisabled(!disabled.empty());
                if(ImGui::Checkbox(on?"ON###Switch":"OFF###Switch",&on)){remember();if(Set(f,on?1.f:0.f,error))changed=true;}
                ImGui::EndDisabled();
                if(!disabled.empty())ImGui::TextWrapped("変更不可: %s",disabled.c_str());
                ImGui::TextUnformatted(f.Read()!=Saved()[index]?"未保存":"保存済み");
                const auto emphasize=[&](bool active,const std::string& text){
                    ImGui::PushStyleColor(ImGuiCol_Text,active?ImVec4(.45f,.92f,.65f,1):ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    ImGui::TextWrapped("%s",text.c_str());ImGui::PopStyleColor();
                };
                ImGui::TableSetColumnIndex(2);emphasize(f.Read()>=.5f,f.OnEffect);
                ImGui::TableSetColumnIndex(3);emphasize(f.Read()<.5f,f.OffEffect);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    }
    return changed;
}
}
