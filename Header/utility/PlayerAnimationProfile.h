#pragma once
#include <filesystem>
#include <string>
#include <string_view>

// These are existing action identifiers. Extra actions deliberately have no
// historical replacement and remain available in either animation-only mode.
namespace PlayerAnimationProfile {
inline constexpr const char* HistoricalDirectory="assets/animations/PlayerOriginal20261010/Game/";
inline constexpr const char* InheritedDirectory="assets/animations/PlayerInherited20261010/Game/";
inline constexpr const char* RetargetedIdleFile="assets/animations/PlayerInherited20261010/Game/Anim_Idle_MannyRetargeted.fbx";
inline constexpr const char* NeutralIdleFile="assets/animations/PlayerInherited20261010/Game/Anim_Idle_MannyNeutral.fbx";
inline constexpr const char* FullBodyIdleFile="assets/animations/PlayerInherited20261010/Game/Anim_Idle_MannyFullBody.fbx";
inline bool IsRetargetedIdleSource(std::string_view path)
{return path==FullBodyIdleFile || path==NeutralIdleFile || path==RetargetedIdleFile;}
inline constexpr const char* BaseClips[]={"Idle","Walk","Run","Jump","Attack01","Attack02","Attack03",
    "DodgeForward","DodgeBack","DodgeLeft","DodgeRight","Hit","Death"};
inline bool IsBaseClip(const std::string& name){for(auto* n:BaseClips)if(name==n)return true;return false;}
inline std::string OriginalHistoricalFile(const std::string& clip){return std::string(HistoricalDirectory)+"Anim_"+clip+".fbx";}
// The dated debug profile is a frozen reference, never an authoring target.
inline std::string HistoricalFile(const std::string& clip){return OriginalHistoricalFile(clip);}
inline std::string InheritedFile(const std::string& clip){return std::string(InheritedDirectory)+"Anim_"+clip+".fbx";}
inline bool HistoricalReady(){for(auto* name:BaseClips)if(!std::filesystem::exists(OriginalHistoricalFile(name)))return false;return true;}
inline bool InheritedReady(){for(auto* name:BaseClips)if(!std::filesystem::exists(InheritedFile(name)))return false;return true;}
inline bool IsHistoricalSource(const std::string& path){return path.starts_with(HistoricalDirectory);}
inline bool IsInheritedSource(const std::string& path){return path.starts_with(InheritedDirectory);}
inline bool IsOriginalMotionSource(const std::string& path){return IsHistoricalSource(path) || IsInheritedSource(path);}
inline bool IsOriginalMotionAttack(const std::string& clip,const std::string& path){
    return (clip=="Attack01" || clip=="Attack02" || clip=="Attack03") && IsOriginalMotionSource(path);
}
}
