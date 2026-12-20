#pragma once
#include "PlannerSuggestion.h"
#include "PlannerTuning.h"
#include "imgui/imgui.h"
#include <deque>
#include <filesystem>
#include <Windows.h>
namespace PlannerSuggestion {
inline std::vector<int> Indices(){
    std::vector<int> indices;for(const auto& item:Current().Data.Items)if(auto* field=PlannerTuning::Find(item.Key))indices.push_back(static_cast<int>(PlannerTuning::Index(*field)));return indices;
}
// Called before ImGui::NewFrame. Add only missing glyphs for model-generated
// Japanese text, retaining range storage for all subsequent atlas rebuilds.
inline bool PrepareGlyphs(){
    static std::uint64_t prepared=0;auto& view=Current();if(view.Revision==prepared)return false;prepared=view.Revision;
    std::string text=view.Data.Intent;for(const auto& item:view.Data.Items)text+=item.Reason+item.Group;
    const int count=MultiByteToWideChar(CP_UTF8,0,text.c_str(),int(text.size()),nullptr,0);std::wstring wide(count,L' ');
    MultiByteToWideChar(CP_UTF8,0,text.c_str(),int(text.size()),wide.data(),count);
    auto* atlas=ImGui::GetIO().Fonts;if(atlas->Fonts.empty())return false;auto* font=atlas->Fonts[0];
    ImFontGlyphRangesBuilder builder;bool missing=false;
    for(wchar_t c:wide)if(c>=32 && !font->FindGlyphNoFallback(c)){builder.AddChar(c);missing=true;}
    if(!missing)return false;
    std::error_code fontError;if(!std::filesystem::exists("C:/Windows/Fonts/meiryo.ttc",fontError) || fontError)return false;
    static std::deque<ImVector<ImWchar>> ranges;ranges.emplace_back();builder.BuildRanges(&ranges.back());
    ImFontConfig config;config.MergeMode=true;config.DstFont=font;
    if(!atlas->AddFontFromFileTTF("C:/Windows/Fonts/meiryo.ttc",font->FontSize,&config,ranges.back().Data))return false;
    atlas->Build();return true;
}
inline void DrawReason(const std::string& key){
    if(const auto* item=Find(key)){ImGui::TextWrapped("選んだ理由: %s",item->Reason.c_str());}
}
}
