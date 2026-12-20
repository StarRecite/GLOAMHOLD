// A small ring of final local poses preserves the actual attack, including
// workshop keys, wall variants and sword-path IK. It is populated only by Player.
void CpuSkinnedMesh::AppendContactPose(const std::vector<LocalBonePose>& pose,float time,float normalized)
{
    auto& sample=m_ContactHistory[m_ContactHistoryHead];
    sample.Pose=pose;sample.Time=time;sample.Normalized=normalized;
    m_ContactHistoryHead=(m_ContactHistoryHead+1)%ContactHistoryCapacity;
    m_ContactHistoryCount=(std::min)(m_ContactHistoryCount+1,ContactHistoryCapacity);
}

void CpuSkinnedMesh::RecordContactReversePose(float deltaTime)
{
    if(m_ContactReverseActive || m_PoseOnlySample || m_CurrentLocalPose.size()!=m_Nodes.size())return;
    const bool attack=m_CurrentClipName=="Attack01" || m_CurrentClipName=="Attack02" ||
        m_CurrentClipName=="Attack03" || m_CurrentClipName=="GuardCounter";
    std::string source=m_CompactWallAttack?"Wall"+m_CurrentClipName:m_CurrentClipName;
    if(!attack || source!=m_ContactHistorySource){
        m_ContactHistoryHead=m_ContactHistoryCount=0;m_ContactHistoryClock=0;m_ContactHistorySource=source;
    }
    if(!attack)return;
    auto clip=m_Clips.find(source);
    if(clip==m_Clips.end())return;
    const float normalized=clip->second.DurationTicks>0?static_cast<float>(m_CurrentTicks/clip->second.DurationTicks):0.f;
    if(m_ContactHistoryCount && (!std::isfinite(deltaTime) || deltaTime<=.00001f))return;
    m_ContactHistoryClock+=std::isfinite(deltaTime)?std::clamp(deltaTime,0.f,.1f):0.f;
    AppendContactPose(m_CurrentLocalPose,m_ContactHistoryClock,normalized);
}

bool CpuSkinnedMesh::BeginContactReverseRecoil(const std::string& clip)
{
    m_ContactReverseActive=false;m_ContactReversePose.clear();m_ContactReverseSource.clear();
    // A displayed-pose collision (counter/wall variant) must not reuse a stale
    // pre-display query from an earlier attack frame.
    if(!m_LastEvaluationWasContactQuery)m_ContactQueryPose=m_CurrentLocalPose;
    if(!CaptureContactRecoilReference(clip))return false;
    const std::string source=m_CompactWallAttack?"Wall"+m_CurrentClipName:m_CurrentClipName;
    const auto found=m_Clips.find(source);
    if(source!=m_ContactHistorySource || m_ContactHistoryCount<2 || found==m_Clips.end())return false;
    const auto& last=m_ContactHistory[(m_ContactHistoryHead+ContactHistoryCapacity-1)%ContactHistoryCapacity];
    const float normalized=found->second.DurationTicks>0?static_cast<float>(m_CurrentTicks/found->second.DurationTicks):0.f;
    const float duration=static_cast<float>(found->second.DurationTicks/(found->second.TicksPerSecond>0?found->second.TicksPerSecond:30.));
    const float advance=m_LastEvaluationWasContactQuery?std::clamp((normalized-last.Normalized)*duration,0.f,.05f):0.f;
    if(advance>.00001f){
        m_ContactHistoryClock+=advance;
        AppendContactPose(m_ContactRecoilPose,m_ContactHistoryClock,normalized);
    }else{
        auto& endpoint=m_ContactHistory[(m_ContactHistoryHead+ContactHistoryCapacity-1)%ContactHistoryCapacity];
        endpoint.Pose=m_ContactRecoilPose;endpoint.Normalized=normalized;
    }
    m_ContactReverseEnd=m_ContactHistoryClock;m_ContactReverseSource=source;
    m_ContactReverseNormalized=normalized;m_ContactReversePose=m_ContactRecoilPose;
    const auto& oldest=m_ContactHistory[(m_ContactHistoryHead+ContactHistoryCapacity-m_ContactHistoryCount)%ContactHistoryCapacity];
    m_ContactReverseActive=m_ContactReverseEnd-oldest.Time>.001f;
    return m_ContactReverseActive;
}

void CpuSkinnedMesh::SampleContactReverseRecoil(float elapsed,float reverseSec,float lookbackSec)
{
    if(!m_ContactReverseActive || m_ContactHistoryCount<2)return;
    const auto at=[&](size_t i)->const ContactPoseSample&{
        return m_ContactHistory[(m_ContactHistoryHead+ContactHistoryCapacity-m_ContactHistoryCount+i)%ContactHistoryCapacity];
    };
    reverseSec=std::isfinite(reverseSec)?std::clamp(reverseSec,.04f,.25f):.10f;
    lookbackSec=std::isfinite(lookbackSec)?std::clamp(lookbackSec,.04f,.25f):.16f;
    const float progress=std::isfinite(elapsed)?std::clamp(elapsed/reverseSec,0.f,1.f):0.f;
    // Fast impulse, then brake to a held rebound pose; never replay hit events.
    const float rewind=(std::min)(lookbackSec,m_ContactReverseEnd-at(0).Time)*(1-(1-progress)*(1-progress));
    const float time=m_ContactReverseEnd-rewind;
    size_t upper=1;
    while(upper+1<m_ContactHistoryCount && at(upper).Time<time)++upper;
    const auto& a=at(upper-1);const auto& b=at(upper);
    const float t=std::clamp((time-a.Time)/(std::max)(b.Time-a.Time,.000001f),0.f,1.f);
    m_ContactReverseNormalized=a.Normalized+(b.Normalized-a.Normalized)*t;
    m_ContactReversePose.resize(m_Nodes.size());
    for(size_t n=0;n<m_Nodes.size();++n){
        auto pose=BlendLocalPose(a.Pose[n],b.Pose[n],t);
        const auto& name=m_Nodes[n].Name;
        const bool support=m_Nodes[n].Parent<0 || name=="Root" || name.find("Hips")!=std::string::npos ||
            name.find("Leg")!=std::string::npos || name.find("Foot")!=std::string::npos || name.find("Toe")!=std::string::npos;
        if(support)pose=m_ContactRecoilPose[n];
        // Do not interpolate scale on a rewind: skeleton lengths remain intact.
        pose.Scale=m_ContactRecoilPose[n].Scale;
        m_ContactReversePose[n]=pose;
    }
}
