#pragma once

#include "GameTuning.h"
#include "PlayerCombo.h"
#include "PlayerPoseAnimation.h"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>

class CpuSkinnedMesh;

namespace EnemyAnimationAssets
{
    inline constexpr int PoseModel = 3;
    inline constexpr const char* QuickClip = PlayerCombo::ClipName(PlayerCombo::Order[1]);
    inline constexpr const char* SweepClip = PlayerCombo::ClipName(PlayerCombo::Order.back());
    inline constexpr std::array BaseClips{"Idle", "Walk", "Run", "Attack01", QuickClip, SweepClip, "Hit", "Death", "Kneel",
        "BackwardWalk", "BackwardRun", "StrafeLeft", "StrafeRight", "StrafeRunLeft", "StrafeRunRight"};
    inline constexpr std::array NoticeTurns{"NoticeLeft30", "NoticeRight30", "NoticeLeft45", "NoticeRight45"};
    inline constexpr const char* NoticeTurnDirectory="assets/CharacterOutput/Enemy_NoticeTurn/v01/";
    inline std::string NoticeTurnFile(std::string_view clip)
    { return std::string(NoticeTurnDirectory)+std::string(clip)+".fbx"; }
    inline bool IsNoticeTurn(std::string_view clip)
    { return std::find(NoticeTurns.begin(),NoticeTurns.end(),clip)!=NoticeTurns.end(); }
    inline constexpr float SweepWindupEnd = .40f;
    inline constexpr float SweepSwingEnd = .52f;

    inline bool HasClip(std::string_view clip)
    {
        return std::find(BaseClips.begin(), BaseClips.end(), clip) != BaseClips.end();
    }

    inline float StandardWindupEnd(const AnimationTuning& tuning)
    {
        return std::clamp(tuning.EnemyAttackPhase.AEnd, .01f, .97f);
    }

    inline float StandardSwingEnd(const AnimationTuning& tuning)
    {
        return std::clamp(tuning.EnemyAttackPhase.BEnd, StandardWindupEnd(tuning) + .01f, .99f);
    }

    struct AttackRange { float WindupEnd, SwingEnd; };

    inline AttackRange GetAttackRange(std::string_view clip, const AnimationTuning& tuning)
    {
        if (clip == SweepClip) return {SweepWindupEnd, SweepSwingEnd};
        if (clip == QuickClip)
        {
            const float windupEnd = std::clamp(tuning.Attack3Phase.AEnd, .01f, .97f);
            return {windupEnd, std::clamp(tuning.Attack3Phase.BEnd, windupEnd + .01f, .99f)};
        }
        return {StandardWindupEnd(tuning), StandardSwingEnd(tuning)};
    }

    inline bool ValidateTimeline(const PlayerPoseAnimation::Clip& clip, std::string& error)
    {
        if (!HasClip(clip.Name)) { error = "Unknown enemy animation"; return false; }
        if (clip.Timeline.IsIdentity() || !PlayerCombo::ClipAttack(clip.Name))
            return AnimationTimeMap::Validate(clip.Timeline, error);
        AnimationTimeMap::Edit recovery;
        const float end = GetAttackRange(clip.Name, GameTuning::Animation()).SwingEnd;
        return AnimationTimeMap::RecoveryEdit(clip.Timeline, end, 1.0, recovery, error);
    }

    bool LoadPreview(CpuSkinnedMesh& mesh);
}
