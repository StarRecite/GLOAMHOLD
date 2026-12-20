#pragma once
#include "CpuSkinnedMesh.h"
#include "GameTuning.h"
#include "MainPlayerMotionPaths.h"
#include "PlayerAnimationProfile.h"
#include "PlayerCombo.h"
#include <algorithm>
#include <filesystem>
#include <exception>
#include <iostream>

// Shared by gameplay and the animation workshop. Clip names are gameplay identifiers.
namespace PlayerModelAssets
{
    inline constexpr const char* Clips[] = {"Idle", "Walk", "Run", "Jump", "Attack01", "Attack02", "Attack03",
        "DodgeForward", "DodgeBack", "DodgeLeft", "DodgeRight", "Hit", "Death",
        "GuardEnter","GuardLoop","GuardExit","GuardCounter","JustGuardDeflect","AttackDeflected","AttackDeflected02","AttackDeflected03","BackwardWalk","BackwardRun",
        "TurnLeft90","TurnRight90","TurnLeft180","TurnRight180"};
    inline constexpr int BaseClipCount=13;
    inline constexpr const char* MainMotionDirectory=MainPlayerMotionPaths::Directory;
    inline bool MainMotionReady()
    {
        return MainPlayerMotionPaths::Ready();
    }
    inline std::string MainMotionFile(const std::string& clip)
    {
        return MainPlayerMotionPaths::File(clip);
    }
    struct CoreProfile
    {
        bool MainSet;
        bool Historical;
        bool Inherited;
    };

    inline CoreProfile ResolveCoreProfile(int model)
    {
        const auto& tuning = GameTuning::Player();
        const bool mainSet = model == 0 && tuning.UseMainMotionSet >= .5f && MainMotionReady();
        const bool historical = model == 0 && tuning.AnimationSourceMode >= .5f && PlayerAnimationProfile::HistoricalReady();
        return {mainSet, historical, model == 0 && !mainSet && !historical && PlayerAnimationProfile::InheritedReady()};
    }

    inline std::string SelectCoreClipFile(int model, const std::string& clip,
        bool mainSet, bool historical, bool inherited)
    {
        if (model == 2)
        {
            std::string stem = clip;
            if (stem == "Attack01") stem = "Attack1";
            if (stem == "Attack02") stem = "Attack2";
            if (stem == "Attack03") stem = "Attack3";
            return "assets/CharacterOutput/Hunter_MotionPolish_v02/After/Game/" + stem + ".fbx";
        }
        if (historical) return PlayerAnimationProfile::HistoricalFile(clip);
        if (inherited) return PlayerAnimationProfile::InheritedFile(clip);
        if ((mainSet && MainPlayerMotionPaths::Replaces(clip)) ||
            (model == 0 && MainPlayerMotionPaths::HolyBladeClip(clip) && MainPlayerMotionPaths::HolyBladeReady()))
            return MainMotionFile(clip);
        return model == 1 && clip == "Idle" ? "assets/model/PlayerTemporary/Animations/Anim_Idle.fbx" :
            "assets/model/PlayerAnimated/Animations/Anim_" + clip + ".fbx";
    }
    inline bool UsesMainMotionProfile(const CpuSkinnedMesh& mesh,int model)
    {
        const bool historical=GameTuning::Player().AnimationSourceMode>=.5f && PlayerAnimationProfile::HistoricalReady();
        return model==0 && mesh.IsLoaded() && GameTuning::Player().UseMainMotionSet>=.5f &&
            mesh.GetClipSourcePath("Walk")== (historical?PlayerAnimationProfile::HistoricalFile("Walk"):MainMotionFile("Walk")) &&
            mesh.GetClipSourcePath("Attack01")== (historical?PlayerAnimationProfile::HistoricalFile("Attack01"):MainMotionFile("Attack01"));
    }
    // Load only when entering the experimental preview or enabling its gameplay trial.
    inline void LoadBlendSpaceSamples(CpuSkinnedMesh& mesh, int model)
    {
        if (model != 0 || !mesh.IsLoaded()) return;
        for (const auto& site : LocomotionBlendSpace::Sites)
        {
            if (site.Direction == 0.0f || mesh.HasAnimationClip(site.Clip)) continue;
            const std::string file = MainMotionFile(site.Clip);
            std::error_code error;
            if (std::filesystem::exists(file, error)) mesh.AddAnimationClip(site.Clip, file, true, true);
        }
    }
    inline bool TryLoadRetargetedIdle(CpuSkinnedMesh& mesh, const char* file) try
    {
        constexpr const char* required[] = {"mixamorig:Hips", "mixamorig:Spine", "mixamorig:Spine1",
            "mixamorig:Spine2", "mixamorig:Neck", "mixamorig:Head",
            "mixamorig:LeftArm", "mixamorig:LeftForeArm", "mixamorig:LeftHand",
            "mixamorig:RightArm", "mixamorig:RightForeArm", "mixamorig:RightHand",
            "mixamorig:LeftUpLeg", "mixamorig:LeftLeg", "mixamorig:LeftFoot",
            "mixamorig:RightUpLeg", "mixamorig:RightLeg", "mixamorig:RightFoot"};
        if (!std::filesystem::exists(file)) return false;
        if (mesh.AddAnimationClip("Idle", file, true, true, false, required)) return true;
        std::cout << "[PlayerAnimationSource] Retargeted Idle has incompatible channels: " << file << '\n';
        return false;
    }
    catch (const std::exception& error)
    {
        std::cout << "[PlayerAnimationSource] Retargeted Idle fallback: " << error.what() << '\n';
        return false;
    }
    inline bool Load(CpuSkinnedMesh& mesh, int model, std::span<const char* const> groundedClips = {},
        std::string_view bodyOverride = {}) try
    {
        const bool hunter = model == 2;
        const std::string directory = hunter ? "assets/CharacterOutput/Hunter_MotionPolish_v02/After/Game/" :
            model == 1 ? "assets/model/PlayerTemporary/Model/" : "assets/model/PlayerAnimated/Model/";
        const std::string bodyFile = bodyOverride.empty() ? directory + (hunter ? "Hunter_BindPose.fbx" : "Character.fbx") : std::string(bodyOverride);
        const std::string textures = bodyOverride.empty() ? (hunter ? directory + "Hunter_BindPose.fbm" : directory) :
            std::filesystem::path(bodyFile).parent_path().string();
        if (!mesh.Load(bodyFile, textures, !groundedClips.empty())) return false;
        bool complete = true;
        const auto [mainSet, historical, inherited] = ResolveCoreProfile(model);
        const bool fullBodyIdle = model == 0 && !historical &&
            TryLoadRetargetedIdle(mesh, PlayerAnimationProfile::FullBodyIdleFile);
        const bool turns=model==0 && GameTuning::Player().UseMainTurnMotions>=.5f && MainPlayerMotionPaths::TurnsReady();
        for (int index=0;index<static_cast<int>(std::size(Clips));++index)
        {
            const char* name=Clips[index];
            if (!groundedClips.empty() && std::none_of(groundedClips.begin(), groundedClips.end(),
                [name](std::string_view clip) { return clip == name; })) continue;
            if (fullBodyIdle && std::string_view(name) == "Idle")
            {
                std::cout << "[PlayerAnimationSource] model=0 clip=Idle file=" << mesh.GetClipSourcePath("Idle") << '\n';
                continue;
            }
            if(MainPlayerMotionPaths::TurnClip(name))
            {
                if(turns)mesh.AddAnimationClip(name,MainPlayerMotionPaths::TurnFile(name),true,true);
                else mesh.DiscardUnusedAnimationClip(name);
                continue; // Missing optional turns never invalidate the core model/profile.
            }
            if(index>=BaseClipCount)
            {
                const bool contactArt=model==0 && MainPlayerMotionPaths::ContactClip(name);
                const bool defenseArt=model==0 && MainPlayerMotionPaths::DefenseClip(name);
                const bool backwardArt=model==0 && (std::string(name)=="BackwardWalk" || std::string(name)=="BackwardRun");
                const std::string contactFile=MainPlayerMotionPaths::ContactFile(name);
                if(contactArt && std::filesystem::exists(contactFile)){
                    mesh.AddAnimationClip(name,contactFile,true,true);
                    continue;
                }
                // A profile may be switched OFF while the loading worker is
                // finishing. Remove only our unused prewarmed extra clips.
                if(!mainSet && !contactArt && !defenseArt && mesh.GetClipSourcePath(name).find("Player_MainMotion_v")!=std::string::npos)
                    mesh.DiscardUnusedAnimationClip(name);
                if((mainSet || contactArt || defenseArt || backwardArt) && std::filesystem::exists(MainMotionFile(name)))
                    mesh.AddAnimationClip(name,MainMotionFile(name),true,true);
                continue; // Optional guard art is not a completed defense rule.
            }
            const std::string file = SelectCoreClipFile(model, name, mainSet, historical, inherited);
            std::cout<<"[PlayerAnimationSource] model="<<model<<" clip="<<name<<" file="<<file<<'\n';
            complete = mesh.AddAnimationClip(name, file, true, !hunter, !groundedClips.empty()) && complete;
        }
        if (!complete) { mesh.Uninit(); return false; }
        if (groundedClips.empty()) for(const char* logical:{"Attack01","Attack02","Attack03","GuardCounter"}){
            const std::string alias="Wall"+std::string(logical);
            const bool currentParryChain = model == 0 && !historical &&
                (PlayerCombo::ClipAttack(logical) == PlayerCombo::ParryAttack ||
                 PlayerCombo::ClipAttack(logical) == PlayerCombo::Order.back());
            if((!mainSet && !currentParryChain) || (historical && std::string(logical)!="GuardCounter")){
                mesh.DiscardUnusedAnimationClip(alias);continue;
            }
            const std::string file=(logical==std::string("Attack01") ?
                std::string(MainPlayerMotionPaths::ClearanceDirectory) :
                std::string("assets/CharacterOutput/Player_WallCompact_v12/Game/"))+alias+".fbx";
            if(std::filesystem::exists(file))mesh.AddAnimationClip(alias,file,true,true);
        }
        // The combat-ready Idle has its own clearance pose. Keep locomotion's
        // 10/10 weapon carry calibrated to the original Idle arm rotations.
        if(mainSet && !fullBodyIdle)mesh.AddAnimationClip("LocomotionCarryReference",
            "assets/model/PlayerAnimated/Animations/Anim_Idle.fbx",true,true);
        if (inherited && !fullBodyIdle && (TryLoadRetargetedIdle(mesh, PlayerAnimationProfile::NeutralIdleFile) ||
            TryLoadRetargetedIdle(mesh, PlayerAnimationProfile::RetargetedIdleFile)))
        {
            mesh.AddAnimationClip("LocomotionCarryReference", PlayerAnimationProfile::InheritedFile("Idle"), true, true);
            std::cout << "[PlayerAnimationSource] model=0 clip=Idle file=" << mesh.GetClipSourcePath("Idle") << '\n';
        }
        mesh.Play("Idle", true, 1.0f, true);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cout << "[PlayerModel] " << error.what() << '\n';
        mesh.Uninit();
        return false;
    }
}









