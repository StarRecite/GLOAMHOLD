#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <Windows.h>
#include <string>
#include "GameTuning.h"

// A separate, reversible presentation experiment. Read once at startup;
// scene instances latch their mode on entry. Gameplay tuning is untouched.
namespace PresentationTrial
{
    inline constexpr const char* Path = "assets/config/PresentationTrial.ini";
    struct Settings
    {
        bool Title = true;
        bool Result = false;
        bool CinematicEnabled = true;
        float CinematicParrySec = 12.95f;
        float CinematicRiposteSec = 15.85f;
        float CinematicFogDensity = 1.0f;
        float CinematicHitStopSec = .07f;
        float CinematicShakeSec = .16f;
        std::array<float,3> CinematicEnemyOffset{-.9f,0.f,7.f};
        std::array<float,3> ModelPosition{2.2f,0.f,-22.f};
        float ModelYawDeg = 180.f;
        std::array<float,3> TitleEye{0.f,3.5f,-32.f};
        std::array<float,3> TitleFocus{0.f,2.7f,-18.f};
        float TitleFovDeg = 45.f;
        float CameraMoveSec = .55f;
        float FadeSec = .35f;
        float CompleteLabelSec = .25f;
        float StatsSec = 1.1f;
        float ResultCameraApproach = .8f;
        std::array<float,3> LightColor{1.f,.56f,.29f};
        float LightIntensity = .45f;
        std::array<float,3> LightOffset{-1.7f,3.7f,-1.f};
        float LightRange=11.f;
        float CueVolume = .4f;
    };
    inline Settings& Current() { static Settings value; return value; }
    inline void Defaults() { Current() = Settings{}; }
    inline std::filesystem::path FilePath()
    {
        const auto* path=GameTuning::GetTuningFilePath();
        return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(path))).parent_path()/"PresentationTrial.ini";
    }
    inline bool Load(const std::filesystem::path& path=FilePath())
    {
        Settings loaded;
        std::ifstream file(path);
        if (!file) return false;
        int count=0;
        std::string line;
        while (std::getline(file,line))
        {
            const auto equal=line.find('=');
            if(equal==std::string::npos || line.empty() || line[0]=='#')continue;
            const auto key=line.substr(0,equal);
            try {
                const float value=std::stof(line.substr(equal+1));
                if(!std::isfinite(value))return false;
                ++count;auto& s=loaded;
                if(key=="Title")s.Title=value>=.5f;
                else if(key=="Result")s.Result=value>=.5f;
                else if(key=="CinematicEnabled")s.CinematicEnabled=value>=.5f;
                else if(key=="CinematicParrySec")s.CinematicParrySec=std::clamp(value,12.2f,13.5f);
                else if(key=="CinematicRiposteSec")s.CinematicRiposteSec=std::clamp(value,15.2f,16.7f);
                else if(key=="CinematicFogDensity")s.CinematicFogDensity=std::clamp(value,0.f,2.f);
                else if(key=="CinematicHitStopSec")s.CinematicHitStopSec=std::clamp(value,0.f,.15f);
                else if(key=="CinematicShakeSec")s.CinematicShakeSec=std::clamp(value,0.f,.35f);
                else if(key=="ModelYawDeg")s.ModelYawDeg=std::clamp(value,-180.f,180.f);
                else if(key=="TitleFovDeg")s.TitleFovDeg=std::clamp(value,25.f,75.f);
                else if(key=="CameraMoveSec")s.CameraMoveSec=std::clamp(value,.05f,2.f);
                else if(key=="FadeSec")s.FadeSec=std::clamp(value,.05f,2.f);
                else if(key=="CompleteLabelSec")s.CompleteLabelSec=std::clamp(value,0.f,3.f);
                else if(key=="StatsSec")s.StatsSec=std::clamp(value,0.f,5.f);
                else if(key=="ResultCameraApproach")s.ResultCameraApproach=std::clamp(value,0.f,2.f);
                else if(key=="LightIntensity")s.LightIntensity=std::clamp(value,0.f,5.f);
                else if(key=="LightRange")s.LightRange=std::clamp(value,.5f,50.f);
                else if(key=="CueVolume")s.CueVolume=std::clamp(value,0.f,1.f);
                else for(int i=0;i<3;++i) {
                    const std::string suffix=std::to_string(i);
                    if(key=="ModelPosition"+suffix)s.ModelPosition[i]=std::clamp(value,-256.f,256.f);
                    else if(key=="TitleEye"+suffix)s.TitleEye[i]=std::clamp(value,-256.f,256.f);
                    else if(key=="TitleFocus"+suffix)s.TitleFocus[i]=std::clamp(value,-256.f,256.f);
                    else if(key=="LightOffset"+suffix)s.LightOffset[i]=std::clamp(value,-50.f,50.f);
                    else if(key=="LightColor"+suffix)s.LightColor[i]=std::clamp(value,0.f,1.f);
                    else if(key=="CinematicEnemyOffset"+suffix)s.CinematicEnemyOffset[i]=std::clamp(value,-20.f,20.f);
                }
            } catch (...) { return false; }
        }
        if(file.bad() || !count)return false;
        Current()=loaded;
        return true;
    }
    inline bool Save(const std::filesystem::path& path=FilePath())
    {
        const auto& s=Current();
        for(float value:{s.ModelYawDeg,s.TitleFovDeg,s.CameraMoveSec,s.FadeSec,s.CompleteLabelSec,s.StatsSec,s.ResultCameraApproach,s.LightIntensity,s.LightRange,s.CueVolume,s.CinematicParrySec,s.CinematicRiposteSec,s.CinematicFogDensity,s.CinematicHitStopSec,s.CinematicShakeSec})if(!std::isfinite(value))return false;
        for(const auto* vector:{&s.ModelPosition,&s.TitleEye,&s.TitleFocus,&s.LightColor,&s.LightOffset,&s.CinematicEnemyOffset})for(float value:*vector)if(!std::isfinite(value))return false;
        auto temporary=path;temporary+=L".tmp";
        std::ofstream file(temporary,std::ios::trunc);
        if(!file)return false;
        file<<std::setprecision(std::numeric_limits<float>::max_digits10);
        file<<"# Title and clear-result presentation trial; 0 restores the legacy scene.\n";
        file<<"Title="<<s.Title<<"\nResult="<<s.Result<<'\n';
        file<<"CinematicEnabled="<<s.CinematicEnabled<<"\nCinematicParrySec="<<s.CinematicParrySec
            <<"\nCinematicRiposteSec="<<s.CinematicRiposteSec<<"\nCinematicFogDensity="<<s.CinematicFogDensity
            <<"\nCinematicHitStopSec="<<s.CinematicHitStopSec<<"\nCinematicShakeSec="<<s.CinematicShakeSec<<'\n';
        const auto vector=[&](const char* key,const std::array<float,3>& value){
            for(int i=0;i<3;++i)file<<key<<i<<'='<<value[i]<<'\n';
        };
        vector("ModelPosition",s.ModelPosition);file<<"ModelYawDeg="<<s.ModelYawDeg<<'\n';
        vector("CinematicEnemyOffset",s.CinematicEnemyOffset);
        vector("TitleEye",s.TitleEye);vector("TitleFocus",s.TitleFocus);
        file<<"TitleFovDeg="<<s.TitleFovDeg<<"\nCameraMoveSec="<<s.CameraMoveSec
            <<"\nFadeSec="<<s.FadeSec<<"\nCompleteLabelSec="<<s.CompleteLabelSec
            <<"\nStatsSec="<<s.StatsSec<<"\nResultCameraApproach="<<s.ResultCameraApproach<<'\n';
        vector("LightColor",s.LightColor);
        vector("LightOffset",s.LightOffset);file<<"LightRange="<<s.LightRange<<'\n';
        file<<"LightIntensity="<<s.LightIntensity<<"\nCueVolume="<<s.CueVolume<<'\n';
        file.close();if(!file)return false;
        return MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    }
}
