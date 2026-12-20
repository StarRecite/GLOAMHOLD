#pragma once
#include "CpuSkinnedMesh.h"
#include "EnemyAnimationAssets.h"
#include "EnemyTransition.h"
#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

// Offline-converted asset only. Never import the 500K-triangle source at runtime.
namespace DungeonBossAssets
{
    inline constexpr int PoseModel=PlayerPoseAnimation::DungeonBossModel;
    inline constexpr const char* Directory = "assets/CharacterOutput/DungeonBoss_Bento_v01/Game/";
    inline constexpr const char* MotionDirectory = "assets/CharacterOutput/DungeonBoss_PlayerMotion_v01/Game/";
    inline constexpr std::array Clips{"Idle", "Walk", "Run", "Attack01", "Attack02", "Attack03", "Hit", "Death", "Kneel"};
    inline constexpr std::size_t MaxVertices = 60000, MaxTriangles = 45000;
    inline std::string File(std::string_view clip) { return std::string(MotionDirectory) + std::string(clip) + ".fbx"; }
    // Source positions of the inherited player strikes at conversion time.
    // Boss timing remains independent from subsequent player tuning changes.
    inline EnemyAnimationAssets::AttackRange GetAttackRange(std::string_view clip)
    {
        if (clip == "Attack03") return {.42f, .64f};
        if (clip == "Attack02") return {.35f, .55f};
        return {.30f, .50f};
    }

    inline bool Load(CpuSkinnedMesh& mesh, bool workshop=false)
    {
        // Precompiled indexed mesh: no FBX parser/vertex welding in gameplay.
        if (!mesh.Load(std::string(Directory) + "Boss.assbin", Directory, true)) return false;
        if (mesh.GetVertexCount() > MaxVertices || mesh.GetIndexCount() / 3 > MaxTriangles || mesh.GetSubsetCount() != 1)
            throw std::runtime_error("Dungeon boss exceeds converted asset budget");
        constexpr const char* required[]{"root", "pelvis", "hand_r", "weapon_r", "foot_l", "foot_r", "pauldron_l", "fauld_fl"};
        for (const char* clip : Clips)
            if (!mesh.AddAnimationClip(clip, File(clip), true, false, false, required))
                throw std::runtime_error(std::string("Incompatible boss clip: ") + clip);
        mesh.LoadPlayerPoseEdits(PoseModel,false,workshop);
        EnemyTransition::LoadBossPairs(mesh,Clips);
        mesh.Play("Idle", true, 1, true);
        mesh.Update(0, 0);
        if (!mesh.IsLastPoseDrawable() || mesh.DidUseBasePoseFallback())
            throw std::runtime_error("Invalid boss bind/Idle pose: base=" + std::to_string(mesh.GetLastBaseDiagonal()) +
                " posed=" + std::to_string(mesh.GetLastSkinnedDiagonal()) + " moved=" + std::to_string(mesh.GetLastCenterMove()));
        return true;
    }

    inline std::unique_ptr<CpuSkinnedMesh> Prepare()
    {
        auto mesh = std::make_unique<CpuSkinnedMesh>();
        if (!Load(*mesh)) throw std::runtime_error("Dungeon boss model/animation preparation failed");
        return mesh;
    }
}
