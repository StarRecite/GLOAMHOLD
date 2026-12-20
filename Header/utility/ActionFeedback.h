#pragma once
#include <algorithm>
#include <cmath>

// HUD-only state. Never changes input buffering, costs, action clocks or poses.
namespace ActionFeedback {
enum class Action { Attack, Dodge, Counter, RearStrike };
class Notice {
    Action m_Action=Action::Attack;
    float m_Remaining=0;
public:
    void Denied(Action action){m_Action=action;m_Remaining=1.2f;}
    void RearStrike(){m_Action=Action::RearStrike;m_Remaining=1.2f;}
    void Clear(){m_Remaining=0;}
    void Tick(float seconds){if(std::isfinite(seconds)&&seconds>0)m_Remaining=(std::max)(0.f,m_Remaining-seconds);}
    float Remaining()const{return m_Remaining;}
    float Opacity()const{return std::clamp(m_Remaining/.2f,0.f,1.f);}
    const char* Text()const{
        if(m_Remaining<=0)return "";
        switch(m_Action){
        case Action::Dodge:return "スタミナ不足で回避できません";
        case Action::Counter:return "スタミナ不足で反撃できません";
        case Action::RearStrike:return "背後からの奇襲";
        default:return "スタミナ不足で攻撃できません";
        }
    }
};
}
