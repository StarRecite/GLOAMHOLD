#pragma once
#include <filesystem>
#include <string>
#include <algorithm>
#include <cmath>
namespace MainPlayerMotionPaths
{
    // Original 10/10 Walk/Run; directional variants derive from those sources.
    inline constexpr const char* Directory="assets/CharacterOutput/Player_MainMotion_v30/Game/";
    inline constexpr const char* LocomotionDirectory="assets/CharacterOutput/Player_Original1010_Directional_v05/Game/";
    inline constexpr const char* ClearanceDirectory="assets/CharacterOutput/Player_CombatContact_v07/Game/";
    inline constexpr const char* HolyBladeDirectory="assets/CharacterOutput/Player_HolyBlade_OneHand_v02/Game/";
    inline constexpr const char* CurrentAttack12Directory="assets/CharacterOutput/Player_HolyBlade_OneHand_v05/Game/";
    inline bool CurrentAttack12Clip(const std::string& clip)
    {return clip=="Attack01" || clip=="Attack02";}
    inline bool CurrentAttack12Ready()
    {for(const char* clip:{"Attack01","Attack02"})if(!std::filesystem::exists(std::string(CurrentAttack12Directory)+clip+".fbx"))return false;return true;}
    inline bool HolyBladeClip(const std::string& clip)
    {return clip=="Attack01" || clip=="Attack02" || clip=="Attack03";}
    inline bool HolyBladeReady()
    {for(const char* clip:{"Attack01","Attack02","Attack03"})if(!std::filesystem::exists(std::string(HolyBladeDirectory)+clip+".fbx"))return false;return true;}
    // Optional stationary turns are independent of the v20 core profile.
    inline constexpr const char* TurnDirectory="assets/CharacterOutput/Player_MotionPolish_20261013/TurnCandidate/v02/";
    inline constexpr const char* Turns[]={"TurnLeft90","TurnRight90","TurnLeft180","TurnRight180"};
    inline bool TurnClip(const std::string& clip)
    {for(const char* candidate:Turns)if(clip==candidate)return true;return false;}
    inline std::string TurnFile(const std::string& clip){return std::string(TurnDirectory)+clip+".fbx";}
    inline bool TurnsReady()
    {for(const char* clip:Turns)if(!std::filesystem::exists(TurnFile(clip)))return false;return true;}
    // Matches v02's authored support-foot carrier; normalized clip time owns yaw.
    inline float TurnYawProgress(float normalized,int degrees)
    {
        const int rotations=(std::max)(1,(degrees+22)/45),steps=rotations+1;
        const float phase=std::clamp((normalized-.05f)/.90f*steps,0.f,float(steps));
        const int step=(std::min)(int(phase),steps-1);
        const float u=std::clamp((phase-step-.12f)/.76f,0.f,1.f);
        return (float((std::min)(step,rotations))+(step<rotations?u*u*(3-2*u):0.f))/rotations;
    }
    inline constexpr const char* Replacements[]={"Idle","Walk","Run","DodgeBack","DodgeForward","DodgeLeft","DodgeRight","Attack01","Attack02","Attack03","Jump","Hit"};
    // Sideways clips remain on disk for restoration but are not a gameplay profile.
    inline constexpr const char* Extras[]={"GuardEnter","GuardLoop","GuardExit","GuardCounter","JustGuardDeflect","AttackDeflected","BackwardWalk","BackwardRun"};
    inline bool DefenseClip(const std::string& clip){return clip.starts_with("Guard") || clip=="JustGuardDeflect";}
    inline bool ContactClip(const std::string& clip){return clip.starts_with("AttackDeflected");}
    inline std::string ContactFile(const std::string& clip){return "assets/CharacterOutput/Player_ContactMotion_v01/Game/"+clip+".fbx";}
    inline bool Replaces(const std::string& clip)
    {for(const char* candidate:Replacements)if(clip==candidate)return true;return false;}
    inline std::string File(const std::string& clip)
    {
        if(CurrentAttack12Clip(clip) && CurrentAttack12Ready())return std::string(CurrentAttack12Directory)+clip+".fbx";
        if(HolyBladeClip(clip) && HolyBladeReady())return std::string(HolyBladeDirectory)+clip+".fbx";
        if(clip=="Walk" || clip=="Run")
            return "assets/model/PlayerAnimated/Animations/Anim_"+clip+".fbx";
        if(clip=="Attack02" || clip=="Attack03")return "assets/CharacterOutput/Player_CombatContact_v10/Game/"+clip+".fbx";
        if(clip=="Idle")return "assets/CharacterOutput/Player_CombatContact_v08/Game/Idle.fbx";
        if(clip=="Idle" || clip=="Attack01" || clip=="GuardEnter" || clip=="GuardLoop" ||
           clip=="GuardExit" || clip=="GuardCounter" || clip=="JustGuardDeflect" || clip=="DodgeForward" || clip=="Hit")
            return std::string(ClearanceDirectory)+clip+".fbx";
        const std::string stem=clip=="DodgeForward"?"DodgeForward_Roll":
            (clip=="Walk" || clip=="Run" || clip=="DodgeBack" || clip=="DodgeLeft" || clip=="DodgeRight")?clip+"_Polished":clip;
        const bool locomotion=clip=="Walk" || clip=="Run" ||
            clip=="StrafeLeft" || clip=="StrafeRight" ||
            clip=="StrafeRunLeft" || clip=="StrafeRunRight" ||
            clip=="BackwardWalk" || clip=="BackwardRun";
        const char* directory=locomotion?LocomotionDirectory:Directory;
        return std::string(directory)+stem+".fbx";
    }
    inline bool Ready()
    {
        for(const char* clip:Replacements)
            if(!std::filesystem::exists(File(clip)))return false;
        for(const char* clip:{"BackwardWalk","BackwardRun"})
            if(!std::filesystem::exists(File(clip)))return false;
        return true;
    }
}
