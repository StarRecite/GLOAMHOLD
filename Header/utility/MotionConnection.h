#pragma once

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <cstdint>
#include <string>

// Optional, pair-specific visual connection. A missing or incompatible file
// leaves the ordinary gameplay transition unchanged. Times are seconds;
// one-shot clips are never evaluated through a walk loop seam. Existing gait
// and combo connection systems remain the owners of their transitions.
namespace MotionConnection
{
    struct Context
    {
        int Model = 0;
        std::string Skeleton, From, To, FromFile, ToFile;
        float FromDuration = 0, ToDuration = 0;
        bool operator==(const Context&) const = default;
    };
    struct Settings
    {
        float SourceSeconds = 0, TargetSeconds = 0, BlendSeconds = .12f;
        bool ContactEnabled = true;
        float ContactStart[2]{0, 0}, ContactEnd[2]{2, 2};
        int Support = -1; // -1 auto, 0 left, 1 right, 2 unlocked.
        float Strength = 1, HoldStart = 0, ReleaseStart = .10f, ReleaseSeconds = .10f;
        float MaxCorrection = .35f, SoleRotation = 0;
        float StepStart = 0, StepEnd = .20f, StepPeak = .5f, StepLift = .12f;
        float LandingSide = 0, LandingForward = 0, ToeYaw = 0;
        float StepEaseIn = .25f, StepEaseOut = .25f;
        float HipHeight = 0, HipSide = 0, HipForward = 0, HipYaw = 0;
        float ContactLocal[2][3]{}; // Foot-bone local X/Y/Z offset from the measured sole point.
        float BodyAssistMax=0; // World-distance cap; version 1 connections keep zero.
        bool operator==(const Settings&) const = default;
    };
    struct Entry
    {
        Context Source;
        Settings Value;
        bool operator==(const Entry&) const = default;
    };
    inline bool Supported(const std::string& from, const std::string& to)
    {
        const bool dodge = from == "DodgeForward" || from == "DodgeBack" || from == "DodgeLeft" || from == "DodgeRight";
        const bool ground = to == "Idle" || to == "Walk" || to == "Run" ||
            to == "BackwardWalk" || to == "BackwardRun";
        if(dodge)return ground || to=="Attack01";
        const bool oneShot=from=="Hit" || from=="GuardExit" || from=="GuardCounter" ||
            from=="JustGuardDeflect" || from=="AttackDeflected" ||
            from=="AttackDeflected02" || from=="AttackDeflected03" ||
            from=="Attack01" || from=="Attack02" || from=="Attack03";
        return oneShot && ground;
    }
    inline std::filesystem::path AssetRoot(std::filesystem::path directory)
    {
        const auto start=directory;
        for(int depth=0;depth<6 && !directory.empty();++depth){
            if(std::filesystem::exists(directory/"Syusyokusakuhinn.vcxproj"))return directory;
            const auto nested=directory/"Syusyokusakuhinn";
            if(std::filesystem::exists(nested/"Syusyokusakuhinn.vcxproj"))return nested;
            const auto parent=directory.parent_path();
            if(parent==directory)break;
            directory=parent;
        }
        return start;
    }
    inline std::filesystem::path Path(const Context& context)
    {
        std::uint64_t hash=14695981039346656037ull;
        const auto append=[&](const std::string& text){
            for(unsigned char c:text){hash^=c;hash*=1099511628211ull;}
            hash^=0;hash*=1099511628211ull;
        };
        append(context.FromFile);append(context.ToFile);
        append(std::to_string(context.FromDuration));append(std::to_string(context.ToDuration));
        return AssetRoot(std::filesystem::current_path())/"assets/config/MotionConnections" /
            (std::to_string(context.Model)+"_"+context.Skeleton+"_"+
             context.From+"__"+context.To+"_"+std::to_string(hash)+".txt");
    }
    inline bool Compatible(const Context& a, const Context& b)
    {
        return a.Model == b.Model && a.Skeleton == b.Skeleton && a.From == b.From && a.To == b.To &&
            a.FromFile == b.FromFile && a.ToFile == b.ToFile &&
            std::abs(a.FromDuration-b.FromDuration) <= .002f &&
            std::abs(a.ToDuration-b.ToDuration) <= .002f;
    }
    inline bool Valid(const Entry& entry)
    {
        const auto& c = entry.Source;
        const auto& v = entry.Value;
        const auto range = [](float x, float lo, float hi) { return std::isfinite(x) && x >= lo && x <= hi; };
        if (c.Model < 0 || c.Model > 2 || c.Skeleton.empty() || c.FromFile.empty() || c.ToFile.empty() ||
            !Supported(c.From,c.To) || !range(c.FromDuration,.01f,100.f) || !range(c.ToDuration,.01f,100.f)) return false;
        if (!range(v.SourceSeconds,0,c.FromDuration) || !range(v.TargetSeconds,0,(std::min)(c.ToDuration,.5f)) ||
            !range(v.BlendSeconds,0,.5f) || v.Support < -1 || v.Support > 2 ||
            !range(v.Strength,0,1) || !range(v.HoldStart,0,.5f) ||
            !range(v.ReleaseStart,0,.5f) || !range(v.ReleaseSeconds,0,.5f) ||
            !range(v.MaxCorrection,0,1.5f) || !range(v.SoleRotation,0,1)) return false;
        for(int side=0;side<2;++side)
            if(!range(v.ContactStart[side],0,c.FromDuration) ||
               !range(v.ContactEnd[side],v.ContactStart[side],c.FromDuration)) return false;
        for(int side=0;side<2;++side)for(float offset:v.ContactLocal[side])
            if(!range(offset,-20.f,20.f))return false;
        if(!range(v.BodyAssistMax,0,.25f))return false;
        return range(v.StepStart,0,.5f) && range(v.StepEnd,v.StepStart,.5f) &&
            range(v.StepPeak,.05f,.95f) && range(v.StepLift,0,.5f) &&
            range(v.LandingSide,-.5f,.5f) && range(v.LandingForward,-.5f,.5f) &&
            range(v.ToeYaw,-90,90) && range(v.StepEaseIn,0,1) && range(v.StepEaseOut,0,1) &&
            range(v.HipHeight,-.25f,.25f) && range(v.HipSide,-.25f,.25f) &&
            range(v.HipForward,-.25f,.25f) && range(v.HipYaw,-20,20);
    }
    inline void LimitToStartup(Entry& entry,float seconds)
    {
        auto& v=entry.Value;
        seconds=std::clamp(seconds,0.f,.5f);
        v.BlendSeconds=(std::min)(v.BlendSeconds,seconds);
        v.HoldStart=(std::min)(v.HoldStart,seconds);
        v.ReleaseStart=(std::min)(v.ReleaseStart,seconds);
        v.ReleaseSeconds=(std::min)(v.ReleaseSeconds,seconds-v.ReleaseStart);
        v.StepStart=(std::min)(v.StepStart,seconds);
        v.StepEnd=(std::min)(v.StepEnd,seconds);
    }
    inline bool Load(const Context& actual, Entry& result, std::string& error)
    {
        std::ifstream file(Path(actual));
        if(!file){error="モーション接続の保存ファイルはありません。";return false;}
        Entry parsed;
        std::string marker;
        auto& c=parsed.Source;auto& v=parsed.Value;
        if(!(file>>marker>>c.Model>>std::quoted(c.Skeleton)>>std::quoted(c.From)>>std::quoted(c.To)>>
            std::quoted(c.FromFile)>>std::quoted(c.ToFile)>>c.FromDuration>>c.ToDuration) ||
            (marker!="GLOAM_MOTION_CONNECTION_1" && marker!="GLOAM_MOTION_CONNECTION_2") ||
            !(file>>v.SourceSeconds>>v.TargetSeconds>>v.BlendSeconds>>v.ContactEnabled>>
              v.ContactStart[0]>>v.ContactEnd[0]>>v.ContactStart[1]>>v.ContactEnd[1]>>
              v.Support>>v.Strength>>v.HoldStart>>v.ReleaseStart>>v.ReleaseSeconds>>
              v.MaxCorrection>>v.SoleRotation>>v.StepStart>>v.StepEnd>>v.StepPeak>>v.StepLift>>
              v.LandingSide>>v.LandingForward>>v.ToeYaw>>v.StepEaseIn>>v.StepEaseOut>>
              v.HipHeight>>v.HipSide>>v.HipForward>>v.HipYaw) ||
            (marker=="GLOAM_MOTION_CONNECTION_2" &&
             !(file>>v.ContactLocal[0][0]>>v.ContactLocal[0][1]>>v.ContactLocal[0][2]>>
                    v.ContactLocal[1][0]>>v.ContactLocal[1][1]>>v.ContactLocal[1][2]>>
                    v.BodyAssistMax)) || !Valid(parsed))
        {error="モーション接続の形式または値が不正です。";return false;}
        if(!Compatible(parsed.Source,actual))
        {error="骨格・FBX・クリップ長が異なるため、モーション接続を適用しません。";return false;}
        result=std::move(parsed);error.clear();return true;
    }
    inline bool Save(const Entry& entry, std::string& error)
    {
        if(!Valid(entry)){error="モーション接続の値が不正です。";return false;}
        const auto path=Path(entry.Source);
        std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);
        if(ec){error="モーション接続の保存先を作れません。";return false;}
        auto temporary=path;temporary+=".tmp";
        {
            std::ofstream file(temporary,std::ios::trunc);
            const auto& c=entry.Source;const auto& v=entry.Value;
            file<<std::setprecision(9)<<"GLOAM_MOTION_CONNECTION_2 "<<c.Model<<' '<<
                std::quoted(c.Skeleton)<<' '<<std::quoted(c.From)<<' '<<std::quoted(c.To)<<' '<<
                std::quoted(c.FromFile)<<' '<<std::quoted(c.ToFile)<<' '<<c.FromDuration<<' '<<c.ToDuration<<'\n'<<
                v.SourceSeconds<<' '<<v.TargetSeconds<<' '<<v.BlendSeconds<<' '<<v.ContactEnabled<<' '<<
                v.ContactStart[0]<<' '<<v.ContactEnd[0]<<' '<<v.ContactStart[1]<<' '<<v.ContactEnd[1]<<' '<<
                v.Support<<' '<<v.Strength<<' '<<v.HoldStart<<' '<<v.ReleaseStart<<' '<<v.ReleaseSeconds<<' '<<
                v.MaxCorrection<<' '<<v.SoleRotation<<' '<<v.StepStart<<' '<<v.StepEnd<<' '<<v.StepPeak<<' '<<v.StepLift<<' '<<
                v.LandingSide<<' '<<v.LandingForward<<' '<<v.ToeYaw<<' '<<v.StepEaseIn<<' '<<v.StepEaseOut<<' '<<
                v.HipHeight<<' '<<v.HipSide<<' '<<v.HipForward<<' '<<v.HipYaw<<'\n'<<
                v.ContactLocal[0][0]<<' '<<v.ContactLocal[0][1]<<' '<<v.ContactLocal[0][2]<<' '<<
                v.ContactLocal[1][0]<<' '<<v.ContactLocal[1][1]<<' '<<v.ContactLocal[1][2]<<' '<<
                v.BodyAssistMax<<'\n';
            file.flush();if(!file){error="モーション接続を書き込めません。";return false;}
        }
        if(std::filesystem::exists(path,ec)){
            auto backup=path;backup+=".bak";
            std::filesystem::copy_file(path,backup,std::filesystem::copy_options::overwrite_existing,ec);
            if(ec){error="以前のモーション接続を保護できません。";return false;}
        }
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        {error="モーション接続の置き換えに失敗しました。";return false;}
        error.clear();return true;
    }
    inline bool Remove(const Context& context,std::string& error)
    {
        const auto path=Path(context);
        std::error_code ec;
        if(!std::filesystem::exists(path,ec)){error.clear();return true;}
        Entry existing;
        if(!Load(context,existing,error))return false;
        auto backup=path;backup+=".bak";
        std::filesystem::copy_file(path,backup,std::filesystem::copy_options::overwrite_existing,ec);
        if(ec){error="以前のモーション接続を保護できません。";return false;}
        if(!DeleteFileW(path.c_str())){error="モーション接続を解除できません。";return false;}
        error.clear();return true;
    }
}
