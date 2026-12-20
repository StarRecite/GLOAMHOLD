#pragma once
#include "PlayerCombo.h"
#include <algorithm>
#include <cmath>
#include <string_view>
namespace AnimationTransition {
    inline constexpr int IncomingMotionOffset = 4;
    inline constexpr int WalkAttackQuintic = 5;
    struct Trim
    {
        float SourceEnd=1.0f;
        float TargetStart=0.0f;
        bool operator==(const Trim&) const = default;
    };
    inline Trim ProtectComboFrames(Trim cut, float activeEnd, float startupEnd)
    {
        return {(std::max)(cut.SourceEnd, activeEnd), std::clamp(cut.TargetStart, 0.0f, startupEnd - .001f)};
    }
    inline float ComboBlendSeconds(float seconds, float startupSeconds)
    {
        return std::clamp(seconds, 0.0f, (std::max)(0.0f, startupSeconds));
    }
    inline float AttackPhaseProgress(float progress, float speed)
    {
        const float t = std::clamp(progress, 0.0f, 1.0f);
        return 1.0f - std::pow(1.0f - t, (std::max)(speed, .01f));
    }
    inline float ComboStartupPose(float cut, float end, float elapsed, float seconds, float speed)
    {
        return std::lerp(cut, end, AttackPhaseProgress(elapsed / (std::max)(seconds, .01f), speed));
    }
    inline constexpr bool GroundGait(std::string_view clip)
    {
        return clip=="Idle" || clip=="Walk" || clip=="Run" ||
            clip=="BackwardWalk" || clip=="BackwardRun";
    }
    inline constexpr bool Dodge(std::string_view clip)
    {
        return clip=="DodgeForward" || clip=="DodgeBack" || clip=="DodgeLeft" || clip=="DodgeRight";
    }
    inline constexpr bool AttackToIdle(std::string_view from, std::string_view to)
    {
        return to == "Idle" && PlayerCombo::ClipAttack(from) != 0;
    }
    inline constexpr bool SupportsGameplayTrim(std::string_view from,std::string_view to)
    {
        if(from==to)return false;
        if(PlayerCombo::TransitionAttack(from,to)!=0)return true;
        if(GroundGait(from) || Dodge(from))return GroundGait(to) || to=="Attack01";
        return PlayerCombo::ClipAttack(from)!=0 && GroundGait(to);
    }
    inline constexpr const char* Keys[]={"Locomotion","MoveAttack","Attack12","Attack23","AttackExit","DodgeExit","DefenseCounter"};
    inline bool Locomotion(std::string_view name){return GroundGait(name) || name.starts_with("Strafe");}
    inline constexpr bool ParryFollowUp(std::string_view from,std::string_view to)
    {
        return from=="JustGuardDeflect" && PlayerCombo::ClipAttack(to)==PlayerCombo::ParryAttack;
    }
    inline int Category(std::string_view from,std::string_view to){
        const int comboAttack=PlayerCombo::TransitionAttack(from,to);
        if(comboAttack!=0)return comboAttack; // Keep existing method settings by destination attack.
        if((from=="JustGuardDeflect" && to=="Attack01") || ParryFollowUp(from,to) ||
            ((from=="JustGuardDeflect" || from=="GuardLoop") && to=="GuardCounter"))return 6;
        if(from.starts_with("Dodge") && (Locomotion(to) || to.starts_with("Attack")))return 5;
        if((from.starts_with("Attack") || from=="GuardCounter") && Locomotion(to))return 4;
        if(Locomotion(from) && to.starts_with("Attack"))return 1;
        if(Locomotion(from) && Locomotion(to))return 0;
        return -1;
    }
}
