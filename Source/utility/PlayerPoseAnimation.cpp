#include "PlayerPoseAnimation.h"
#include "GameTuning.h"
#include "PlayerAnimationProfile.h"
#include "MainPlayerMotionPaths.h"
#include "EnemyAnimationAssets.h"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>

using namespace DirectX::SimpleMath;
namespace PlayerPoseAnimation
{
    namespace
    {
        constexpr float Epsilon = 0.00001f;
        constexpr size_t SwordFrameKeyLimit = 20002;
        Quaternion Rotation(const Vector3& degrees)
        {
            return Quaternion::CreateFromYawPitchRoll(
                DirectX::XMConvertToRadians(degrees.y),
                DirectX::XMConvertToRadians(degrees.x),
                DirectX::XMConvertToRadians(degrees.z));
        }
        bool SafeName(const std::string& name)
        {
            return !name.empty() && name.size() <= 80 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
        }
        bool Finite(const Vector3& v, float limit)
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
                std::abs(v.x) <= limit && std::abs(v.y) <= limit && std::abs(v.z) <= limit;
        }
    }

    bool ReadPairs(std::istream& in, int model, const std::string& skeleton,
        std::span<const char* const> clipNames, std::string& selected,
        std::map<std::string, PairSettings>& pairs)
    {
        std::string version, signature, target;
        int fileModel = -1;
        if (!(in >> version >> fileModel >> signature) || fileModel != model || signature != skeleton)
            return false;

        const auto read = [&in](PairSettings& settings)
        {
            auto& [end, start, blend] = settings;
            if (!(in >> end >> start >> blend) || !std::isfinite(end) || !std::isfinite(start) || !std::isfinite(blend))
                return false;
            settings = {std::clamp(end, .05f, 1.0f), std::clamp(start, 0.0f, .95f), std::clamp(blend, 0.0f, 1.0f)};
            return true;
        };
        std::map<std::string, PairSettings> loaded;
        if (version == "GLOAM_PAIR_1")
        {
            int index = -1;
            if (!(in >> index) || index < 0 || static_cast<size_t>(index) >= clipNames.size()) return false;
            target = clipNames[index];
            if (!read(loaded[target])) return false;
        }
        else if (version == "GLOAM_PAIR_2")
        {
            size_t count = 0;
            if (!(in >> std::quoted(target) >> count) || count > 256) return false;
            for (size_t i = 0; i < count; ++i)
            {
                std::string name;
                PairSettings settings{};
                if (!(in >> std::quoted(name)) || !SafeName(name) || !read(settings) ||
                    !loaded.emplace(name, settings).second) return false;
            }
        }
        else return false;

        selected = std::move(target);
        pairs = std::move(loaded);
        return true;
    }

    Offset Evaluate(const std::vector<Key>& keys, float time)
    {
        if (keys.empty()) return {};
        auto end = std::upper_bound(keys.begin(), keys.end(), time,
            [](float t, const Key& k) { return t < k.Time; });
        if (end == keys.begin()) return {end->Position, Rotation(end->Degrees)};
        const Key& a = *std::prev(end);
        if (end == keys.end()) return {a.Position, Rotation(a.Degrees)};
        const Key& b = *end;
        float t = std::clamp((time - a.Time) / (b.Time - a.Time), 0.0f, 1.0f);
        if (a.Interpolation == 0) t = 0.0f;
        if (a.Interpolation == 2) t = t * t * (3.0f - 2.0f * t);
        Quaternion q = Quaternion::Slerp(Rotation(a.Degrees), Rotation(b.Degrees), t);
        q.Normalize();
        return {Vector3::Lerp(a.Position, b.Position, t), q};
    }

    Vector3 DegreesFromRotation(const Quaternion& value)
    {
        Quaternion normalized=value;
        if(!std::isfinite(normalized.LengthSquared()) || normalized.LengthSquared()<1e-10f)return Vector3::Zero;
        normalized.Normalize();
        const Matrix rotation = Matrix::CreateFromQuaternion(normalized);
        float pitch = std::asin(std::clamp(-rotation._32, -1.0f, 1.0f));
        const bool singular = std::abs(std::cos(pitch)) < 0.001f;
        if (singular) pitch = std::copysign(DirectX::XM_PIDIV2, pitch);
        return Vector3(pitch,
            singular ? std::atan2(-rotation._13, rotation._11) : std::atan2(rotation._31, rotation._33),
            singular ? 0.0f : std::atan2(rotation._12, rotation._22))*(180.0f/DirectX::XM_PI);
    }

    Key SampleKey(const std::vector<Key>& keys, float time)
    {
        for (const auto& key : keys)
            if (std::abs(key.Time - time) < Epsilon) return key;
        const Offset value = Evaluate(keys, time);
        Key result;
        result.Time = time;
        result.Position = value.Position;
        result.Degrees = DegreesFromRotation(value.Rotation);
        if(!keys.empty()){
            const auto next=std::upper_bound(keys.begin(),keys.end(),time,[](float t,const Key& k){return t<k.Time;});
            result.Interpolation=(next==keys.begin()?keys.front():*std::prev(next)).Interpolation;
        }
        return result;
    }

    void SetKey(std::vector<Key>& keys, const Key& key)
    {
        for (auto& existing : keys)
            if (std::abs(existing.Time - key.Time) < Epsilon) { existing = key; return; }
        keys.insert(std::lower_bound(keys.begin(), keys.end(), key.Time,
            [](const Key& k, float t) { return k.Time < t; }), key);
    }

    bool RemoveKey(std::vector<Key>& keys, float time)
    {
        auto it = std::find_if(keys.begin(), keys.end(), [time](const Key& k) { return std::abs(k.Time-time) < Epsilon; });
        if (it == keys.end()) return false;
        keys.erase(it);
        return true;
    }

    std::string Path(int model, const std::string& clip,bool mainMotionProfile,bool authoredAttackProfile,const std::string& sourcePath)
    {
        if (model < 0 || model > DungeonBossModel || !SafeName(clip)) return {};
        const bool historicalBase=model==0 && PlayerAnimationProfile::IsBaseClip(clip) &&
            (sourcePath.empty() ? GameTuning::Player().AnimationSourceMode>=.5f && PlayerAnimationProfile::HistoricalReady() :
                PlayerAnimationProfile::IsHistoricalSource(sourcePath));
        const bool inherited=model==0 && PlayerAnimationProfile::IsInheritedSource(sourcePath);
        const bool retargetedIdle=clip=="Idle" && PlayerAnimationProfile::IsRetargetedIdleSource(sourcePath);
        const bool currentGuard=model==0 &&
            (GameTuning::Player().AnimationSourceMode<.5f || !PlayerAnimationProfile::HistoricalReady()) &&
            (clip=="GuardEnter" || clip=="GuardLoop" || clip=="GuardExit" || clip=="JustGuardDeflect");
        const bool currentAttack12=!historicalBase && model==0 && authoredAttackProfile && MainPlayerMotionPaths::CurrentAttack12Clip(clip) && MainPlayerMotionPaths::CurrentAttack12Ready();
        std::string enemyVariant = "enemy_paladin";
        if (model == EnemyAnimationAssets::PoseModel && clip == EnemyAnimationAssets::SweepClip)
        {
            constexpr std::string_view authored = "assets/CharacterOutput/";
            if (PlayerAnimationProfile::IsInheritedSource(sourcePath)) enemyVariant += "_inherited1010";
            else if (PlayerAnimationProfile::IsHistoricalSource(sourcePath)) enemyVariant += "_original1010";
            else if (sourcePath.starts_with(authored))
            {
                const auto tail = std::string_view(sourcePath).substr(authored.size());
                const auto profile = std::string(tail.substr(0, tail.find('/')));
                if (SafeName(profile)) enemyVariant += "_" + profile;
            }
        }
        const bool bossPlayerMotion=model==DungeonBossModel && sourcePath.starts_with("assets/CharacterOutput/DungeonBoss_PlayerMotion_v01/");
        const std::string variant=bossPlayerMotion?"model4_player_motion_v01":model==EnemyAnimationAssets::PoseModel?enemyVariant:currentGuard?"model0_guard_left":retargetedIdle?"model0_manny_idle":inherited?"model0_inherited1010":
            historicalBase?"model0_original1010":currentAttack12?"model0_holyblade_v05":model==0 && authoredAttackProfile?"model0_holyblade_v02":
            model==0 && mainMotionProfile?"model0_main":"model"+std::to_string(model);
        const std::string relative = "assets/animations/PlayerEdits/" + variant + "/" + clip + ".pose";
        // Development builds save in source assets, so a rebuild cannot overwrite authored work.
        wchar_t executable[32768]{};
        if (GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable))))
        {
            auto directory = std::filesystem::path(executable).parent_path();
            while (!directory.empty())
            {
                std::error_code ec;
                if (std::filesystem::exists(directory / "Syusyokusakuhinn.vcxproj", ec))
                {
                    const auto utf8 = (directory / relative).u8string();
                    return std::string(utf8.begin(), utf8.end());
                }
                // Solution-level x64 output can be BESIDE the project rather
                // than inside it. Match GameTuning's source-asset resolution.
                const auto nested=directory / "Syusyokusakuhinn";
                if(std::filesystem::exists(nested / "Syusyokusakuhinn.vcxproj",ec))
                {
                    const auto utf8=(nested / relative).u8string();
                    return std::string(utf8.begin(),utf8.end());
                }
                const auto parent = directory.parent_path();
                if (parent == directory) break;
                directory = parent;
            }
        }
        return relative;
    }

    std::filesystem::path FilePath(const std::string& utf8)
    {
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    }

    bool CanApplyTimelineInGame(const Clip& clip,std::string& error)
    {
        if(!AnimationTimeMap::Validate(clip.Timeline,error) || !AnimationTimeMap::ValidateSpeedKeys(clip.PlaybackKeys,error))return false;
        if(!clip.TimeIntervals.empty() &&
            !AnimationTimeMap::ValidateIntervals(clip.Timeline,clip.TimeIntervals,clip.SourceDurationSeconds,error))return false;
        if(!clip.TimeIntervals.empty() && !clip.Timeline.IsIdentity())
        {error="Time intervals combined with gameplay cuts are not synchronized yet";return false;}
        if(clip.Timeline.IsIdentity()){error.clear();return true;}
        if (clip.Model == EnemyAnimationAssets::PoseModel) return EnemyAnimationAssets::ValidateTimeline(clip, error);
        const int step=clip.Name=="Attack01"?0:clip.Name=="Attack02"?1:clip.Name=="Attack03"?2:-1;
        if(clip.Model!=0 || step<0){error="Only Original-model attack recovery is synchronized; other cuts remain workshop drafts";return false;}
        const auto& anim=GameTuning::Animation();const auto& action=GameTuning::Action();
        const auto& phase=step==0?anim.Attack1Phase:step==1?anim.Attack2Phase:anim.Attack3Phase;
        const double a=std::clamp(phase.AEnd,.01f,.97f),b=std::clamp(static_cast<double>(phase.BEnd),a+.01,.99);
        // Validate every charge variant that can share Attack01, not just the
        // current preview. Keep a tunable nonzero recovery risk floor (default80ms).
        const float raw=step==0?action.AttackRecoverySec:step==1?action.Attack2RecoverySec:action.Attack3RecoverySec;
        for(int variant=0;variant<(step==0?3:1);++variant){
            const int response=step==0 && variant==2?3:step;
            const double multiplier=step==0?std::clamp(variant==0?anim.Attack1NoChargeSpeed:anim.Attack1Speed,.1f,4.f):1;
            const double speed=std::clamp(phase.CSpeed*action.Response[response].RecoveryRate*multiplier,.1,8.);
            AnimationTimeMap::Edit edit;AnimationTimeMap::Map map;
            if(!AnimationTimeMap::RecoveryEdit(clip.Timeline,b,speed,edit,error) ||
                !map.Set(edit,AnimationTimeMap::RecoverySpeedKeys(clip.PlaybackKeys,b,speed),error))return false;
            const float floor=std::isfinite(anim.TimelineMinimumRecoverySec)?std::clamp(anim.TimelineMinimumRecoverySec,.04f,.4f):.08f;
            if(raw*map.Length()<floor){error="Keep the configured minimum recovery in every charge variant";return false;}
        }
        error.clear();return true;
    }
    bool Save(const Clip& clip, std::string& error,bool mainMotionProfile)
    {
        const auto path = Path(clip.Model, clip.Name,mainMotionProfile);
        if (path.empty()) { error = "Invalid model or clip name"; return false; }
        return SaveToPath(clip,path,error);
    }

    bool BackupExistingFile(const std::string& path,std::string& error)
    {
        std::error_code ec;
        if(!std::filesystem::exists(FilePath(path),ec)){if(ec){error=ec.message();return false;}return true;}
        FILETIME time{};GetSystemTimeAsFileTime(&time);ULARGE_INTEGER stamp{};stamp.LowPart=time.dwLowDateTime;stamp.HighPart=time.dwHighDateTime;
        const auto backup=FilePath(path+".bak."+std::to_string(stamp.QuadPart)+"."+std::to_string(GetCurrentProcessId()));
        if(!CopyFileW(FilePath(path).c_str(),backup.c_str(),TRUE)){error="Cannot back up previous edit: "+std::to_string(GetLastError());return false;}
        error.clear();return true;
    }

    bool SaveToPath(const Clip& clip,const std::string& path,std::string& error)
    {
        if (path.empty() || Path(clip.Model,clip.Name).empty()) {error="Invalid pose destination";return false;}
        if(!AnimationTimeMap::Validate(clip.Timeline,error) || !AnimationTimeMap::ValidateSpeedKeys(clip.PlaybackKeys,error))return false;
        if(!clip.TimeIntervals.empty() &&
            !AnimationTimeMap::ValidateIntervals(clip.Timeline,clip.TimeIntervals,clip.SourceDurationSeconds,error))return false;
        if(clip.SmoothTimeIntervals && !clip.PlaybackKeys.empty() && !clip.TimeIntervals.empty())
        {error="Disable old speed keys before smoothing time intervals";return false;}
        if(!ValidateSwordPaths(clip,error))return false;
        if (!ValidateSwordFrames(clip.SwordFrames, error)) return false;
        if(clip.EnabledInGame && !CanApplyTimelineInGame(clip,error))return false;
        std::error_code ec;
        if(!FilePath(path).parent_path().empty()) std::filesystem::create_directories(FilePath(path).parent_path(), ec);
        if (ec) { error = ec.message(); return false; }
        const auto temporary = path + ".tmp." + std::to_string(GetCurrentProcessId());
        std::ofstream out(FilePath(temporary), std::ios::trunc);
        out.imbue(std::locale::classic());
        const auto& swordFrames = clip.SwordFrames;
        const int version = !clip.TimeIntervals.empty() || clip.SmoothTimeIntervals ? 7 :
            !clip.PlaybackKeys.empty() ? 6 : swordFrames.Keys.empty() ? 4 : 5;
        out << std::setprecision(17) << "PLAYER_POSE " << version << '\n'
            << clip.Model << ' ' << std::quoted(clip.Name)
            << ' ' << std::quoted(clip.Skeleton) << ' ' << clip.EnabledInGame << '\n';
        out << clip.Timeline.Start << ' ' << clip.Timeline.End << ' ' << clip.Timeline.Removed.size() << '\n';
        for(const auto& span:clip.Timeline.Removed)out<<span.Begin<<' '<<span.End<<'\n';
        out << clip.Tracks.size() << '\n';
        for (const auto& [name, keys] : clip.Tracks)
        {
            out << std::quoted(name) << ' ' << keys.size() << '\n';
            for (const auto& k : keys)
                out << k.Time << ' ' << k.Position.x << ' ' << k.Position.y << ' ' << k.Position.z << ' '
                    << k.Degrees.x << ' ' << k.Degrees.y << ' ' << k.Degrees.z << ' ' << k.Interpolation << '\n';
        }
        out<<clip.SwordPaths.size()<<'\n';
        for(const auto& path:clip.SwordPaths){
            out<<path.Begin<<' '<<path.End<<' '<<std::quoted(path.Hand)<<' '<<std::quoted(path.Upper)<<' '
                <<std::quoted(path.Lower)<<' '<<std::quoted(path.Clavicle)<<' '<<std::quoted(path.GeometryNode)<<'\n';
            for(const auto& v:{path.From,path.To,path.ArcNormal,path.PoleFrom,path.PoleTo,path.GripLocal,path.TipLocal})out<<v.x<<' '<<v.y<<' '<<v.z<<' ';
            const auto& s=path.Limits;
            out<<'\n'<<s.Strength<<' '<<s.EaseIn<<' '<<s.EaseOut<<' '<<s.PoleDegrees<<' '<<s.Clavicle<<' '<<s.ShoulderSwing<<' '
                <<s.ShoulderTwist<<' '<<s.ElbowMin<<' '<<s.ElbowMax<<' '<<s.ElbowChange<<' '<<s.ForearmTwist<<' '<<s.WristSwing<<' '<<s.WristTwist<<' '<<s.CorrectionSpeed<<'\n';
            out<<path.Samples.size()<<'\n';
            for(const auto& sample:path.Samples){out<<sample.Time;
                for(const auto& q:sample.Offsets)out<<' '<<q.x<<' '<<q.y<<' '<<q.z<<' '<<q.w;out<<'\n';}
        }
        if (version >= 5)
        {
            out << std::quoted(swordFrames.Hand) << ' ' << swordFrames.Keys.size() << '\n';
            for (const auto& key : swordFrames.Keys)
                out << key.Time << ' ' << key.Degrees.x << ' ' << key.Degrees.y << ' '
                    << key.Degrees.z << ' ' << key.Interpolation << '\n';
        }
        if (version >= 6)
        {
            out << clip.PlaybackKeys.size() << '\n';
            for (const auto& key : clip.PlaybackKeys) out << key.Source << ' ' << key.Rate << '\n';
        }
        if (version >= 7)
        {
            out << clip.SourceDurationSeconds << ' ' << clip.SmoothTimeIntervals << ' '
                << clip.TimeIntervals.size() << '\n';
            for (const auto& interval : clip.TimeIntervals)
                out << interval.Begin << ' ' << interval.End << ' ' << interval.Seconds
                    << ' ' << interval.Enabled << '\n';
        }
        out.close();
        if (!out) { error = "Cannot write pose file"; return false; }
        Clip verified;
        if (!Load(temporary, verified, error)) return false;
        if (!BackupExistingFile(path,error)) return false;
        // Replace only after a full successful write and parse, preserving the previous file on failure.
        if (!MoveFileExW(FilePath(temporary).c_str(), FilePath(path).c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        { error = "Cannot replace pose file: " + std::to_string(GetLastError()); return false; }
        error.clear();
        return true;
    }

    bool Load(const std::string& path, Clip& clip, std::string& error)
    {
        std::ifstream in(FilePath(path));
        in.imbue(std::locale::classic());
        Clip candidate;
        std::string magic;
        int version = 0, enabled = 0;
        size_t tracks = 0;
        auto fail = [&error]() { error = "Pose file is missing or invalid"; return false; };
        if (!(in >> magic >> version) || magic != "PLAYER_POSE" || version<1 || version>7) return fail();
        if (!(in >> candidate.Model >> std::quoted(candidate.Name) >> std::quoted(candidate.Skeleton) >> enabled) ||
            Path(candidate.Model, candidate.Name).empty() || candidate.Skeleton.empty() || candidate.Skeleton.size() > 128 ||
            enabled < 0 || enabled > 1) return fail();
        candidate.EnabledInGame = enabled != 0;
        if(version>=2){
            size_t cuts=0;
            if(!(in>>candidate.Timeline.Start>>candidate.Timeline.End>>cuts) || cuts>128)return fail();
            for(size_t i=0;i<cuts;++i){
                AnimationTimeMap::Span span;
                if(!(in>>span.Begin>>span.End))return fail();
                candidate.Timeline.Removed.push_back(span);
            }
            if(!AnimationTimeMap::Validate(candidate.Timeline,error))return false;
        }
        if(!(in>>tracks) || tracks>1024)return fail();
        size_t total = 0;
        for (size_t i = 0; i < tracks; ++i)
        {
            std::string name;
            size_t count = 0;
            if (!(in >> std::quoted(name) >> count) || name.empty() || name.size() > 512 ||
                candidate.Tracks.count(name) || count > 10000 || (total += count) > 100000) return fail();
            auto& keys = candidate.Tracks[name];
            float previous = -1.0f;
            for (size_t j = 0; j < count; ++j)
            {
                Key k;
                if (!(in >> k.Time >> k.Position.x >> k.Position.y >> k.Position.z >> k.Degrees.x >> k.Degrees.y >> k.Degrees.z >> k.Interpolation) ||
                    !std::isfinite(k.Time) || k.Time < 0 || k.Time > 1 || k.Time <= previous ||
                    !Finite(k.Position, 10000) || !Finite(k.Degrees, 3600) || k.Interpolation < 0 || k.Interpolation > 2) return fail();
                keys.push_back(k);
                previous = k.Time;
            }
        }
        if(version>=3){
            size_t count=0;if(!(in>>count)||count>128)return fail();
            for(size_t i=0;i<count;++i){
                SwordTrajectory::Segment path;
                if(!(in>>path.Begin>>path.End>>std::quoted(path.Hand)>>std::quoted(path.Upper)>>std::quoted(path.Lower)
                    >>std::quoted(path.Clavicle)>>std::quoted(path.GeometryNode)))return fail();
                for(auto* v:{&path.From,&path.To,&path.ArcNormal,&path.PoleFrom,&path.PoleTo,&path.GripLocal,&path.TipLocal})
                    if(!(in>>v->x>>v->y>>v->z))return fail();
                auto& s=path.Limits;
                if(!(in>>s.Strength>>s.EaseIn>>s.EaseOut>>s.PoleDegrees>>s.Clavicle>>s.ShoulderSwing>>s.ShoulderTwist
                    >>s.ElbowMin>>s.ElbowMax>>s.ElbowChange>>s.ForearmTwist>>s.WristSwing>>s.WristTwist))return fail();
                if(version>=4){
                    size_t samples=0;if(!(in>>s.CorrectionSpeed>>samples)||samples>20002)return fail();
                    for(size_t k=0;k<samples;++k){SwordTrajectory::Sample sample;
                        if(!(in>>sample.Time))return fail();
                        for(auto& q:sample.Offsets)if(!(in>>q.x>>q.y>>q.z>>q.w))return fail();
                        path.Samples.push_back(sample);
                    }
                }
                candidate.SwordPaths.push_back(path);
            }
            if(!ValidateSwordPaths(candidate,error))return false;
        }
        if (version >= 5)
        {
            auto& swordFrames = candidate.SwordFrames;
            size_t count = 0;
            if (!(in >> std::quoted(swordFrames.Hand) >> count) || (version == 5 && count == 0) || count > SwordFrameKeyLimit)
                return fail();
            swordFrames.Keys.resize(count);
            for (auto& key : swordFrames.Keys)
            {
                if (!(in >> key.Time >> key.Degrees.x >> key.Degrees.y >> key.Degrees.z >> key.Interpolation))
                    return fail();
            }
            if (!ValidateSwordFrames(swordFrames, error)) return false;
        }
        if (version >= 6)
        {
            size_t count = 0;
            if (!(in >> count) || count > AnimationTimeMap::MaxSpeedKeys) return fail();
            candidate.PlaybackKeys.resize(count);
            for (auto& key : candidate.PlaybackKeys)
                if (!(in >> key.Source >> key.Rate)) return fail();
            if (!AnimationTimeMap::ValidateSpeedKeys(candidate.PlaybackKeys, error)) return false;
        }
        if (version >= 7)
        {
            size_t count=0;
            if (!(in >> candidate.SourceDurationSeconds >> candidate.SmoothTimeIntervals >> count) || count>64) return fail();
            candidate.TimeIntervals.resize(count);
            for (auto& interval : candidate.TimeIntervals)
                if (!(in >> interval.Begin >> interval.End >> interval.Seconds >> interval.Enabled)) return fail();
            if (!AnimationTimeMap::ValidateIntervals(candidate.Timeline,candidate.TimeIntervals,
                candidate.SourceDurationSeconds,error)) return false;
            AnimationTimeMap::Map map;
            if (!map.Set(candidate.Timeline,candidate.PlaybackKeys,candidate.TimeIntervals,
                candidate.SourceDurationSeconds,candidate.SmoothTimeIntervals,error)) return false;
        }
        in >> std::ws;
        if (!in.eof()) return fail();
        clip = std::move(candidate);
        error.clear();
        return true;
    }

    bool ValidateSwordFrames(const SwordFrameTrack& track, std::string& error)
    {
        const auto fail = [&] { error = "Invalid sword direction keys"; return false; };
        if (track.Keys.empty())
        {
            if (!track.Hand.empty()) return fail();
            error.clear();
            return true;
        }

        const auto& hand = track.Hand;
        if (hand.size() > 512 || track.Keys.size() > SwordFrameKeyLimit ||
            (hand != "RightHand" && hand != "Hand.R" && !hand.ends_with(":RightHand") && !hand.ends_with(":Hand.R")))
            return fail();
        float previous = -1.0f;
        for (const auto& key : track.Keys)
        {
            if (!std::isfinite(key.Time) || key.Time < 0.0f || key.Time > 1.0f || key.Time <= previous ||
                key.Position != Vector3::Zero || !Finite(key.Degrees, 3600) || key.Interpolation < 0 || key.Interpolation > 2)
                return fail();
            previous = key.Time;
        }
        error.clear();
        return true;
    }

    bool ValidateSwordPaths(const Clip& clip,std::string& error)
    {
        auto fail=[&]{error="Invalid sword trajectory settings";return false;};
        if(clip.SwordPaths.size()>128)return fail();
        auto bounded=[](float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
        for(const auto& p:clip.SwordPaths){
            if(!bounded(p.Begin,0,1)||!bounded(p.End,0,1)||p.End-p.Begin<1e-6f)return fail();
            if(p.Hand.empty()||p.Upper.empty()||p.Lower.empty())return fail();
            for(const auto& n:{p.Hand,p.Upper,p.Lower,p.Clavicle,p.GeometryNode})if(n.size()>512)return fail();
            for(const auto& v:{p.From,p.To,p.ArcNormal,p.PoleFrom,p.PoleTo})
                if(!Finite(v,1.001f)||std::abs(v.LengthSquared()-1)> .002f)return fail();
            if(std::abs(p.From.Dot(p.ArcNormal))>.002f)return fail();
            if(!Finite(p.GripLocal,10000)||!Finite(p.TipLocal,10000)||Vector3::DistanceSquared(p.GripLocal,p.TipLocal)<1e-10f)return fail();
            const auto& s=p.Limits;
            if(!bounded(s.Strength,0,1)||!bounded(s.EaseIn,0,.5f)||!bounded(s.EaseOut,0,.5f)||!bounded(s.PoleDegrees,-75,75)||
                !bounded(s.Clavicle,0,20)||!bounded(s.ShoulderSwing,0,90)||!bounded(s.ShoulderTwist,0,75)||
                !bounded(s.ElbowMin,0,60)||!bounded(s.ElbowMax,90,170)||s.ElbowMin>=s.ElbowMax||
                !bounded(s.ElbowChange,0,120)||!bounded(s.ForearmTwist,0,90)||!bounded(s.WristSwing,0,60)||!bounded(s.WristTwist,0,75)||
                !bounded(s.CorrectionSpeed,30,1440))return fail();
            if(!p.Samples.empty()){
                if(p.Samples.size()<3||p.Samples.size()>20002||p.Samples.front().Time!=0||p.Samples.back().Time!=1)return fail();
                float previous=-1;
                for(const auto& sample:p.Samples){
                    if(!bounded(sample.Time,0,1)||sample.Time<=previous)return fail();previous=sample.Time;
                    for(const auto& q:sample.Offsets)if(!std::isfinite(q.LengthSquared())||std::abs(q.LengthSquared()-1)>.002f)return fail();
                }
                for(int j=0;j<4;++j)if(SwordTrajectory::Angle(p.Samples.front().Offsets[j])>1e-5f||SwordTrajectory::Angle(p.Samples.back().Offsets[j])>1e-5f)return fail();
            }
        }
        error.clear();return true;
    }
}
