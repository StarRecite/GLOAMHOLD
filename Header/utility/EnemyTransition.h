#pragma once
#include "GameTuning.h"
#include "CpuSkinnedMesh.h"
#include "PlayerPoseAnimation.h"
#include <fstream>
#include <map>
#include <string_view>

namespace EnemyTransition
{
    // Loaded at scene/model preparation only; no file access during enemy updates.
    inline std::map<std::pair<std::string,std::string>,float> BossPairs;
    inline void LoadBossPairs(const CpuSkinnedMesh& mesh, std::span<const char* const> clips)
    {
        BossPairs.clear();
        for (const char* from : clips)
        {
            const auto path=PlayerPoseAnimation::Path(PlayerPoseAnimation::DungeonBossModel,from,false,false,mesh.GetClipSourcePath(from));
            std::ifstream in(PlayerPoseAnimation::FilePath(path+".pair"));
            std::map<std::string,PlayerPoseAnimation::PairSettings> pairs;
            std::string selected;
            if (!PlayerPoseAnimation::ReadPairs(in,PlayerPoseAnimation::DungeonBossModel,mesh.GetSkeletonSignature(),clips,selected,pairs)) continue;
            for (const auto& [to,value] : pairs)
                // Boss connections blend complete clips. Never cut attack events.
                if (value.End==1.f && value.Start==0.f && value.Blend<=.5f)
                    BossPairs[{from,to}]=value.Blend;
        }
    }
    inline int BossMethod(std::string_view from, std::string_view to, const AnimationTuning& settings)
    {
        // Same skeletal solvers as Player; no Mixamo-specific foot/arm offsets.
        if (from == "Walk" && to == "Attack01") return AnimationTransition::WalkAttackQuintic;
        return AnimationTransition::IncomingMotionOffset;
    }
    inline float BossDefaultSeconds(std::string_view from, std::string_view to)
    {
        if (to == "Hit") return .05f;
        if (to == "Kneel") return .06f;
        if (to == "Death") return .16f;
        if (AnimationTransition::Locomotion(from) && AnimationTransition::Locomotion(to))
            return .20f;
        if (PlayerCombo::ClipAttack(to))
            return from=="Run" ? .14f : from=="Walk" ? .18f : .16f;
        if (PlayerCombo::ClipAttack(from) && AnimationTransition::Locomotion(to))
            return .24f;
        return .16f;
    }
    inline float BossSeconds(std::string_view from, std::string_view to,
        const AnimationTuning&, const PlayerActionTuning&, float)
    {
        if (const auto saved=BossPairs.find({std::string(from),std::string(to)});saved!=BossPairs.end()) return saved->second;
        return BossDefaultSeconds(from,to);
    }
}
