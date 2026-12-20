#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Locally authored modal metal transient, not a downloaded recording. Keep
// flesh-hit voices separate, so a block/deflection communicates a different event.
namespace WeaponImpactAudio {
enum class Kind { Block, Just, Wall };
inline std::vector<unsigned char> Wave(Kind kind) {
    constexpr std::uint32_t rate=44100;
    constexpr float pi=3.14159265358979323846f;
    const bool just=kind==Kind::Just,wall=kind==Kind::Wall;
    const float duration=just?.24f:wall?.12f:.17f;
    const std::uint32_t count=static_cast<std::uint32_t>(rate*duration);
    std::vector<unsigned char> wave(44+count*2,0);
    auto put16=[&](size_t at,std::uint16_t value){wave[at]=value&255;wave[at+1]=(value>>8)&255;};
    auto put32=[&](size_t at,std::uint32_t value){for(int j=0;j<4;++j)wave[at+j]=(value>>(8*j))&255;};
    const char riff[]="RIFF",type[]="WAVEfmt ",data[]="data";
    for(int i=0;i<4;++i){wave[i]=riff[i];wave[36+i]=data[i];}
    for(int i=0;i<8;++i)wave[8+i]=type[i];
    put32(4,36+count*2);put32(16,16);put16(20,1);put16(22,1);
    put32(24,rate);put32(28,rate*2);put16(32,2);put16(34,16);put32(40,count*2);
    std::uint32_t random=0x916DBFA3u;float previousNoise=0;
    const float frequency=just?1770.f:wall?1190.f:1430.f;
    for(std::uint32_t i=0;i<count;++i){
        const float time=static_cast<float>(i)/rate;
        random^=random<<13;random^=random>>17;random^=random<<5;
        const float noise=static_cast<float>(random&65535)/32767.5f-1;
        const float click=(noise-previousNoise)*.08f*std::exp(-time/0.004f);previousNoise=noise;
        const float metal=.23f*std::sin(2*pi*frequency*time)*std::exp(-time/(just?.060f:.038f))+
            .13f*std::sin(2*pi*frequency*2.32f*time)*std::exp(-time/.022f)+
            .08f*std::sin(2*pi*frequency*3.71f*time)*std::exp(-time/.012f);
        const float attack=std::clamp(time/.0012f,0.f,1.f);
        const float release=std::clamp((static_cast<float>(count-1-i)/rate)/.02f,0.f,1.f);
        const auto sample=static_cast<std::int16_t>(std::clamp((metal+click)*attack*release,-.55f,.55f)*32767.f);
        put16(44+i*2,static_cast<std::uint16_t>(sample));
    }
    return wave;
}
}
