#pragma once
#include "PbrTuning.h"
#include "imgui/imgui.h"
namespace StageSurfacePanel {
inline constexpr const char* Labels[]={"壁の凹凸（法線マップ）を使う","床の凹凸（法線マップ）を使う","天井の凹凸（法線マップ）を使う"};
inline constexpr const char* StrengthLabels[]={"壁の凹凸の強さ","床の凹凸の強さ","天井の凹凸の強さ"};
inline constexpr const char* StrengthHelp="0倍で平坦、1倍で元の法線マップの強さ、3倍で強い凹凸です。大きくすると照明や付着した血へ伝わる起伏が強くなります。形状や衝突判定は変えません。Ctrl+クリックで数値を直接入力できます。";
inline constexpr const char* Help="ON: 選んだ面の細かな凹凸を照明・付着した血の反射へ反映。OFF: 凹凸を省き、平らな面の法線で照明を計算します。他の面は変えません。";
inline constexpr const char* Scope="壁・床・天井は個別の材質設定です。同じ材質を使う画面では共通です。保存・再読込は描画設定を使います。";
inline bool Draw(bool pbrEnabled){
    bool changed=false;
    constexpr PbrTuning::Surface surfaces[]={PbrTuning::Surface::Wall,PbrTuning::Surface::Floor,PbrTuning::Surface::Ceiling};
    for(size_t i=0;i<3;++i){
        ImGui::PushID(static_cast<int>(i));
        bool enabled=PbrTuning::StageValues(surfaces[i]).Maps.y>=.5f;
        if(ImGui::Checkbox(Labels[i],&enabled)){PbrTuning::SetStageNormalEnabled(surfaces[i],enabled);changed=true;}
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s\n%s",Help,Scope);
        ImGui::BeginDisabled(!enabled || !pbrEnabled);
        float strength=PbrTuning::StageValues(surfaces[i]).Shape.w;
        if(ImGui::SliderFloat(StrengthLabels[i],&strength,0.f,3.f,"%.2f 倍",ImGuiSliderFlags_AlwaysClamp)){
            PbrTuning::SetStageNormalStrength(surfaces[i],strength);changed=true;
        }
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s\n%s",StrengthHelp,!enabled?"法線マップをONにすると調整できます。":!pbrEnabled?"描画の拡張設定とステージの拡張材質をONにすると調整できます。":"変更は即時反映されます。");
        if(ImGui::SmallButton("強さを初期値へ")){PbrTuning::SetStageNormalStrength(surfaces[i],PbrTuning::StageMaterial(surfaces[i]).Defaults.Shape.w);changed=true;}
        ImGui::EndDisabled();ImGui::PopID();
    }
    if(!pbrEnabled)ImGui::TextWrapped("描画の拡張設定またはステージの拡張材質がOFFのため、法線マップの凹凸は表示されません。");
    return changed;
}
}
