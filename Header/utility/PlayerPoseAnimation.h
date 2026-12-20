#pragma once

#include <SimpleMath.h>
#include "AnimationTimeMap.h"
#include "SwordTrajectory.h"
#include <map>
#include <filesystem>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

// A non-destructive layer over a model's original FBX animation.
namespace PlayerPoseAnimation
{
    inline constexpr int DungeonBossModel = 4;
    struct PairSettings { float End, Start, Blend; };
    bool ReadPairs(std::istream& in, int model, const std::string& skeleton,
        std::span<const char* const> clipNames, std::string& selected,
        std::map<std::string, PairSettings>& pairs);

    struct Offset
    {
        DirectX::SimpleMath::Vector3 Position = DirectX::SimpleMath::Vector3::Zero;
        DirectX::SimpleMath::Quaternion Rotation = DirectX::SimpleMath::Quaternion::Identity;
    };
    struct Key
    {
        float Time = 0.0f; // Normalized FBX time, including both endpoints.
        DirectX::SimpleMath::Vector3 Position = DirectX::SimpleMath::Vector3::Zero;
        DirectX::SimpleMath::Vector3 Degrees = DirectX::SimpleMath::Vector3::Zero;
        int Interpolation = 1; // Hold, linear, smooth. Applies to the following segment.
        bool operator==(const Key&) const = default;
    };
    // Manual sword direction offsets are evaluated after the authored sword paths.
    struct SwordFrameTrack
    {
        std::string Hand;
        std::vector<Key> Keys;
        bool operator==(const SwordFrameTrack&) const = default;
    };
    struct Clip
    {
        int Model = 0;
        std::string Name;
        std::string Skeleton;
        bool EnabledInGame = false;
        // Non-destructive F28 edits. Original attack recovery has synchronized
        // gameplay support; startup/active/other actions remain workshop drafts.
        AnimationTimeMap::Edit Timeline;
        std::map<std::string, std::vector<Key>> Tracks;
        std::vector<SwordTrajectory::Segment> SwordPaths;
        SwordFrameTrack SwordFrames;
        std::vector<AnimationTimeMap::SpeedKey> PlaybackKeys;
        std::vector<AnimationTimeMap::Interval> TimeIntervals;
        bool SmoothTimeIntervals=false;
        double SourceDurationSeconds=0; // Version 7 interval asset identity and rate validation.
    };

    Offset Evaluate(const std::vector<Key>& keys, float time);
    DirectX::SimpleMath::Vector3 DegreesFromRotation(const DirectX::SimpleMath::Quaternion& rotation);
    Key SampleKey(const std::vector<Key>& keys, float time);
    void SetKey(std::vector<Key>& keys, const Key& key);
    bool RemoveKey(std::vector<Key>& keys, float time);
    std::string Path(int model, const std::string& clip,bool mainMotionProfile=false,bool authoredAttackProfile=false,
        const std::string& sourcePath={});
    std::filesystem::path FilePath(const std::string& utf8);
    bool Save(const Clip& clip, std::string& error,bool mainMotionProfile=false);
    bool SaveToPath(const Clip& clip, const std::string& path, std::string& error);
    // Existing destinations are copied before atomic replacement; failure aborts saving.
    bool BackupExistingFile(const std::string& path,std::string& error);
    // First gameplay integration supports Original-model attack RECOVERY only.
    // All other cuts remain editable/savable drafts, not silently enabled.
    bool CanApplyTimelineInGame(const Clip& clip,std::string& error);
    // Failure leaves the destination unchanged, including malformed/incompatible files.
    bool Load(const std::string& path, Clip& clip, std::string& error);
    bool ValidateSwordPaths(const Clip& clip,std::string& error);
    bool ValidateSwordFrames(const SwordFrameTrack& track, std::string& error);
}
