#pragma once
#include <algorithm>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// Shared by ImGui and the read-only MCP catalog. The language model can also
// split a longer request into a short query; this matcher is deterministic.
namespace PlannerSearch {
inline bool ComparisonList(std::string_view query){return query.find("比較一覧")!=std::string_view::npos;}
inline bool ToggleList(std::string_view query){return ComparisonList(query) || query.find("設定一覧")!=std::string_view::npos || query.find("オンオフ一覧")!=std::string_view::npos;}
inline std::string ToggleQuery(std::string query){
    for(const auto* token:{"比較一覧","設定一覧","オンオフ一覧"}){size_t at=0;while((at=query.find(token,at))!=std::string::npos)query.replace(at,std::char_traits<char>::length(token)," ");}
    return query;
}
inline std::string Normalize(std::string text) {
    for(char& c:text)if(c>='A' && c<='Z')c+='a'-'A';
    for(const auto* separator:{"　","の","を","について","したい"}) {
        size_t at=0;while((at=text.find(separator,at))!=std::string::npos){text.replace(at,std::char_traits<char>::length(separator)," ");++at;}
    }
    return text;
}
inline std::string ToggleCategory(std::string_view query){
    if(!ToggleList(query))return {};
    if(ComparisonList(query))return "描画";
    std::istringstream words(Normalize(ToggleQuery(std::string(query))));std::string word;
    while(words>>word)for(const auto* category:{"移動","戦闘","敵","カメラ","描画","サウンド","入力","アニメーション"})if(word==category)return word;
    return {};
}
inline int Score(const std::string& text,std::string_view query) {
    const auto hay=Normalize(text);std::istringstream words(Normalize(std::string(query)));std::string word;int score=0;
    static const std::vector<std::vector<std::string>> aliases{
        {"パリイ","パリィ","parry"},{"硬直","後隙","振り終わり","recovery"},
        {"テカリ","てかり","反射","光沢","roughness"},{"凹凸","でこぼこ","法線","normal"},
        {"リムライト","輪郭光","rim"},{"ため","溜め","チャージ","charge"},
        {"補完","補間","つなぎ","接続","blend"},{"ボス","boss"},
        {"回避","ドッジ","dodge"},{"血","血滴","血痕","blood"},
        {"明るさ","明るい","明るく","照明","ライト","intensity"}
    };
    while(words>>word){
        if(hay.find(word)!=std::string::npos){score+=10;continue;}
        bool matched=false;
        for(const auto& group:aliases)if(std::find(group.begin(),group.end(),word)!=group.end())
            for(const auto& alias:group)if(hay.find(alias)!=std::string::npos){matched=true;break;}
        if(!matched)return -1;
        score+=5;
    }
    return score;
}
}
