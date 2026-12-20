#pragma once
#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <vector>

// Source-normalized coordinates are immutable (FBX keys and pose edits).
// Edited time is the playback duration of the retained source spans.
namespace AnimationTimeMap
{
    struct Span { double Begin=0, End=1; bool operator==(const Span&) const = default; };
    struct SpeedKey
    {
        double Source = 0;
        double Rate = 1;
        bool operator==(const SpeedKey&) const = default;
    };
    struct Interval
    {
        double Begin=0, End=1, Seconds=1;
        bool Enabled=true;
        bool operator==(const Interval&) const = default;
    };
    inline constexpr std::size_t MaxSpeedKeys = 64;
    inline constexpr float MinRate = .25f, MaxRate = 4.f;

    inline bool ValidateSpeedKeys(std::span<const SpeedKey> keys, std::string& error, std::size_t limit = MaxSpeedKeys)
    {
        double previous = -1;
        if (keys.size() <= limit)
        {
            for (const auto& key : keys)
            {
                if (!std::isfinite(key.Source) || key.Source < 0 || key.Source > 1 ||
                    key.Source <= previous + 1e-7 || !std::isfinite(key.Rate) ||
                    key.Rate < MinRate || key.Rate > MaxRate)
                {
                    error = "Playback speed keys must be ordered on the source clip and between 0.25 and 4";
                    return false;
                }
                previous = key.Source;
            }
            error.clear();
            return true;
        }
        error = "Too many playback speed keys";
        return false;
    }
    struct Edit;
    inline bool ValidateIntervals(const Edit& edit, std::span<const Interval> intervals,
        double sourceSeconds, std::string& error);
    inline double SpeedAt(std::span<const SpeedKey> keys, double source)
    {
        if (keys.empty()) return 1;
        const auto right = std::upper_bound(keys.begin(), keys.end(), source,
            [](double position, const SpeedKey& key) { return position < key.Source; });
        if (right == keys.begin()) return right->Rate;
        const auto& left = *(right - 1);
        if (right == keys.end()) return left.Rate;
        return std::lerp(left.Rate, right->Rate, (source - left.Source) / (right->Source - left.Source));
    }
    struct Edit
    {
        double Start=0, End=1;
        std::vector<Span> Removed;
        bool IsIdentity() const { return Start==0 && End==1 && Removed.empty(); }
        bool operator==(const Edit&) const = default;
    };
    inline bool Validate(const Edit& edit, std::string& error)
    {
        auto fail=[&](const char* reason){error=reason;return false;};
        if(!std::isfinite(edit.Start) || !std::isfinite(edit.End) ||
            edit.Start<0 || edit.End>1 || edit.End-edit.Start<.001)
            return fail("Invalid trim bounds; at least 0.1% of the source must remain");
        if(edit.Removed.size()>128) return fail("Too many removed intervals");
        double previous=edit.Start, retained=edit.End-edit.Start;
        for(const auto& span:edit.Removed){
            if(!std::isfinite(span.Begin) || !std::isfinite(span.End) ||
                span.Begin<previous || span.End>edit.End || span.End-span.Begin<.000001)
                return fail("Cuts must be finite, sorted, non-overlapping and inside trim bounds");
            retained-=span.End-span.Begin;previous=span.End;
        }
        if(retained<.001) return fail("Cuts leave less than 0.1% of the source");
        error.clear();return true;
    }
    inline bool ValidateIntervals(const Edit& edit, std::span<const Interval> intervals,
        double sourceSeconds, std::string& error)
    {
        if (!std::isfinite(sourceSeconds) || sourceSeconds <= 0 || intervals.size() > 64)
        { error="Invalid clip duration or too many time intervals"; return false; }
        double previous=0;
        for (const auto& interval : intervals)
        {
            if (!std::isfinite(interval.Begin) || !std::isfinite(interval.End) ||
                !std::isfinite(interval.Seconds) || interval.Begin < previous-1e-9 ||
                interval.End-interval.Begin < 1e-6 || interval.End > 1 || interval.Seconds <= 0 ||
                (interval.End-interval.Begin)*sourceSeconds/interval.Seconds < MinRate-1e-6 ||
                (interval.End-interval.Begin)*sourceSeconds/interval.Seconds > MaxRate+1e-6)
            { error="Time intervals overlap, have invalid bounds/duration, or exceed 0.25-4x"; return false; }
            if (interval.Enabled)
            {
                bool retained=false;
                double begin=edit.Start;
                for (const auto& cut : edit.Removed)
                {
                    retained |= interval.Begin >= begin-1e-9 && interval.End <= cut.Begin+1e-9;
                    begin=cut.End;
                }
                retained |= interval.Begin >= begin-1e-9 && interval.End <= edit.End+1e-9;
                if (!retained) { error="Enabled time interval crosses a trimmed or removed span"; return false; }
            }
            previous=interval.End;
        }
        error.clear(); return true;
    }
    class Map
    {
        struct PlaybackSpan
        {
            Span Source;
            double Rate, Slope, Begin, End;
            double EntrySlope=0, ExitSlope=0; // Edited time per source unit; zero uses the old map.
            bool Smooth=false;
            double Duration(double distance) const
            {
                if (Smooth)
                {
                    const double size=Source.End-Source.Begin, total=End-Begin;
                    const double u=std::clamp(distance/size,0.,1.);
                    const double a=EntrySlope*size/total, b=ExitSlope*size/total;
                    return total*(a*u+(3-2*a-b)*u*u+(a+b-2)*u*u*u);
                }
                return std::abs(Slope * distance) < 1e-10 ? distance / Rate :
                    std::log1p(Slope * distance / Rate) / Slope;
            }
            double Distance(double duration) const
            {
                if (Smooth)
                {
                    double low=0,high=Source.End-Source.Begin;
                    for (int i=0;i<48;++i)
                    {
                        const double mid=(low+high)*.5;
                        if (Duration(mid)<duration) low=mid; else high=mid;
                    }
                    return (low+high)*.5;
                }
                return std::abs(Slope * duration) < 1e-10 ? duration * Rate :
                    Rate * std::expm1(Slope * duration) / Slope;
            }
        };
        std::vector<Span> m_Kept;
        std::vector<PlaybackSpan> m_Playback;
        double m_Length=1;
    public:
        Map():m_Kept{{0,1}}{}
        // Invalid edits never partially replace the map.
        bool Set(const Edit& edit,std::string& error) { return Set(edit, {}, error); }
        bool Set(const Edit& edit, std::span<const SpeedKey> keys, std::string& error)
        { return Set(edit,keys,{},1.,false,error); }
        bool Set(const Edit& edit, std::span<const SpeedKey> keys,
            std::span<const Interval> intervals, double sourceSeconds, bool smooth, std::string& error)
        {
            if(!Validate(edit,error) || !ValidateSpeedKeys(keys,error, MaxSpeedKeys + 2) ||
                !ValidateIntervals(edit,intervals,sourceSeconds,error)) return false;
            if(smooth && !keys.empty() && !intervals.empty())
            { error="Smooth intervals need legacy playback speed keys disabled"; return false; }
            std::vector<Span> kept;double begin=edit.Start,length=0;
            for(const auto& cut:edit.Removed){
                if(cut.Begin>begin){kept.push_back({begin,cut.Begin});length+=cut.Begin-begin;}
                begin=cut.End;
            }
            if(begin<edit.End){kept.push_back({begin,edit.End});length+=edit.End-begin;}
            std::vector<PlaybackSpan> playback;
            if (!keys.empty() || !intervals.empty())
            {
                length = 0;
                const auto append = [&](double start, double end, const Interval* interval) {
                    const double rate = interval ? (interval->End-interval->Begin)*sourceSeconds/interval->Seconds : SpeedAt(keys,start);
                    const double slope = interval ? 0 : (SpeedAt(keys,end)-rate)/(end-start);
                    PlaybackSpan span{{start,end},rate,slope,length,0};
                    length += interval ? (end-start)/rate : span.Duration(end-start);
                    span.End = length;
                    playback.push_back(span);
                };
                for (const auto& span : kept)
                {
                    std::vector<double> boundaries{span.Begin,span.End};
                    for (const auto& key : keys)
                        if(key.Source>span.Begin && key.Source<span.End)boundaries.push_back(key.Source);
                    for(const auto& interval:intervals)if(interval.Enabled){
                        if(interval.Begin>span.Begin && interval.Begin<span.End)boundaries.push_back(interval.Begin);
                        if(interval.End>span.Begin && interval.End<span.End)boundaries.push_back(interval.End);
                    }
                    std::sort(boundaries.begin(),boundaries.end());
                    boundaries.erase(std::unique(boundaries.begin(),boundaries.end()),boundaries.end());
                    for(std::size_t i=1;i<boundaries.size();++i){
                        const double start=boundaries[i-1],end=boundaries[i];
                        const auto found=std::find_if(intervals.begin(),intervals.end(),[&](const Interval& v){
                            return v.Enabled && start>=v.Begin-1e-9 && end<=v.End+1e-9;});
                        append(start,end,found==intervals.end()?nullptr:&*found);
                    }
                }
                if(smooth && !intervals.empty()){
                    for(auto& span:playback){
                        span.Smooth=true;
                        span.EntrySlope=span.ExitSlope=(span.End-span.Begin)/(span.Source.End-span.Source.Begin);
                    }
                    for(std::size_t i=1;i<playback.size();++i){
                        auto& left=playback[i-1];auto& right=playback[i];
                        if(std::abs(left.Source.End-right.Source.Begin)>1e-9)continue;
                        const double a=left.ExitSlope,b=right.EntrySlope;
                        const double shared=2*a*b/(a+b);
                        left.ExitSlope=right.EntrySlope=shared;
                    }
                    for(const auto& span:playback){
                        const double size=span.Source.End-span.Source.Begin,total=span.End-span.Begin;
                        const double a=span.EntrySlope*size/total,b=span.ExitSlope*size/total;
                        for(int i=0;i<=32;++i){
                            const double u=i/32.,derivative=(total/size)*
                                (a+2*(3-2*a-b)*u+3*(a+b-2)*u*u);
                            if(derivative<1./MaxRate-1e-7 || derivative>1./MinRate+1e-7){
                                error="Boundary smoothing would exceed the 0.25-4x speed range";return false;
                            }
                        }
                    }
                }
            }
            m_Kept=std::move(kept);m_Playback=std::move(playback);m_Length=length;return true;
        }
        double Length() const {return m_Length;}
        const std::vector<Span>& Kept() const {return m_Kept;}
        // At an internal splice, sample the incoming span; at the final endpoint
        // sample the final retained endpoint. Deterministic during reverse seeking.
        double SourceAtEdited(double edited) const
        {
            double left=std::clamp(std::isfinite(edited)?edited:0.,0.,m_Length);
            if (!m_Playback.empty())
            {
                for (const auto& span : m_Playback)
                    if (left < span.End - 1e-12)
                        return std::clamp(span.Source.Begin + span.Distance(left - span.Begin), span.Source.Begin, span.Source.End);
                return m_Playback.back().Source.End;
            }
            for(size_t i=0;i<m_Kept.size();++i){
                const auto& span=m_Kept[i];const double length=span.End-span.Begin;
                if(left<length-1e-12 || i+1==m_Kept.size())return span.Begin+(std::min)(left,length);
                left=(std::max)(0.,left-length);
            }
            return m_Kept.back().End;
        }
        // Deleted events collapse to a boundary, rather than acquiring negative
        // time. Caller must select drop/boundary semantics via ContainsSource.
        double EditedAtSource(double source) const
        {
            source=std::isfinite(source)?source:0.;double edited=0;
            if (!m_Playback.empty())
            {
                for (const auto& span : m_Playback)
                    if (source < span.Source.End)
                        return span.Begin + span.Duration((std::max)(0., source - span.Source.Begin));
                return m_Length;
            }
            for(const auto& span:m_Kept){
                if(source<=span.Begin)return edited;
                if(source<span.End)return edited+source-span.Begin;
                edited+=span.End-span.Begin;
            }
            return m_Length;
        }
        bool ContainsSource(double source) const
        {
            if(!std::isfinite(source))return false;
            for(size_t i=0;i<m_Kept.size();++i)
                if(source>=m_Kept[i].Begin && (source<m_Kept[i].End ||
                    (i+1==m_Kept.size() && source==m_Kept[i].End)))return true;
            return false;
        }
        bool CrossedSplice(double before, double after) const
        {
            for (std::size_t i = 1; i < m_Kept.size(); ++i)
                if (before < m_Kept[i].Begin && after >= m_Kept[i].Begin) return true;
            return false;
        }
        double SourceAtNormalized(double editedNormalized) const
        {return SourceAtEdited(editedNormalized*m_Length);}
        // ImGui/renderer clocks are floats. Snap only their sub-ULP ambiguity
        // around a splice; the double-precision map above remains unquantized.
        double SourceAtFloatNormalized(float time) const
        {
            for(size_t i=0;i+1<m_Kept.size();++i){
                const double boundary=EditedAtSource(m_Kept[i].End);
                if(std::abs(static_cast<double>(time)-boundary/m_Length)<1e-7)
                    return m_Kept[i+1].Begin;
            }
            return SourceAtNormalized(time);
        }
        double NormalizedAtSource(double source) const {return EditedAtSource(source)/m_Length;}
        // Local playback duration relative to the original duration of a phase.
        float DurationScale(float begin, float end) const
        {
            return end > begin ? static_cast<float>((EditedAtSource(end) - EditedAtSource(begin)) / (end - begin)) : 1.f;
        }
        float SampleRange(float begin, float end, float progress) const
        {
            return static_cast<float>(SourceAtEdited(std::lerp(EditedAtSource(begin), EditedAtSource(end),
                static_cast<double>(std::clamp(progress, 0.f, 1.f)))));
        }
        // Returns unwrapped source progress so looping gait can account for the stride.
        double Advance(double source, double elapsed, bool loop) const
        {
            const double next = EditedAtSource(source) + elapsed;
            if (!loop) return SourceAtEdited(next);
            const double cycles = std::floor(next / m_Length);
            return cycles + SourceAtEdited(next - cycles * m_Length);
        }
    };

    inline float PhaseDurationScale(const Map* speed, float begin, float end)
    { return speed ? speed->DurationScale(begin, end) : 1.0f; }

    inline float RetimePose(const Map* speed, float begin, float end, float pose)
    {
        return speed && end > begin ? speed->SampleRange(begin, end, (pose - begin) / (end - begin)) : pose;
    }

    // Invert the existing endpoint-preserving phase curve, not linear FBX time.
    inline double InversePhase(double pose,double speed)
    {return 1-std::pow(1-std::clamp(pose,0.,1.),1/(std::max)(speed,.01));}

    inline std::vector<SpeedKey> RecoverySpeedKeys(std::span<const SpeedKey> source, double boundary, double shape)
    {
        if (source.empty()) return {};
        std::vector<SpeedKey> keys{{0, SpeedAt(source, boundary)}};
        for (const auto& key : source)
        {
            if (key.Source <= boundary || key.Source >= 1.0) continue;
            const double position = InversePhase((key.Source - boundary) / (1 - boundary), shape);
            if (position > keys.back().Source + 1e-7 && position < 1.0 - 1e-7)
                keys.push_back({position, key.Rate});
        }
        keys.push_back({1, SpeedAt(source, 1)});
        return keys;
    }
    inline std::vector<Interval> RecoveryIntervals(std::span<const Interval> source,
        double boundary, double shape, double clipSeconds)
    {
        std::vector<Interval> result;
        for(const auto& interval:source){
            if(interval.End<=boundary)continue;
            const double begin=(std::max)(interval.Begin,boundary),end=interval.End;
            const double mappedBegin=InversePhase((begin-boundary)/(1-boundary),shape);
            const double mappedEnd=InversePhase((end-boundary)/(1-boundary),shape);
            const double rate=(interval.End-interval.Begin)*clipSeconds/interval.Seconds;
            result.push_back({mappedBegin,mappedEnd,(mappedEnd-mappedBegin)/rate,interval.Enabled});
        }
        return result;
    }
    inline bool RecoveryEdit(const Edit& source,double boundary,double speed,Edit& recovery,std::string& error)
    {
        if(!Validate(source,error))return false;
        if(!std::isfinite(boundary) || boundary<=0 || boundary>=1 || !std::isfinite(speed) || speed<=0){error="Invalid recovery curve";return false;}
        if(source.Start!=0 || source.End<=boundary){error="Gameplay editing currently preserves the whole startup and active phase";return false;}
        Edit candidate;
        auto time=[&](double pose){return InversePhase((pose-boundary)/(1-boundary),speed);};
        candidate.End=time(source.End);
        for(const auto& cut:source.Removed){
            if(cut.Begin<boundary){error="Gameplay cuts inside startup/active are not synchronized yet";return false;}
            candidate.Removed.push_back({time(cut.Begin),time(cut.End)});
        }
        if(!Validate(candidate,error))return false;
        recovery=std::move(candidate);return true;
    }
}
