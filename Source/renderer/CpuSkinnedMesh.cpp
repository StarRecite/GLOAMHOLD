#include "CpuSkinnedMesh.h"
#include "StageResourceCache.h"
#include "PlayerAnimationProfile.h"
#include "PlayerModelAssets.h"
#include "EnemyAnimationAssets.h"
#include "GameTuning.h"
#include "AnimationDeadBlend.h"
#include "LocomotionPhase.h"
#include "PlayerLocomotion.h"
#include "LegacyHunterSwordMask.h"
#include "HunterSwordDetailMask.h"
#include "development/PerformanceProfiler.h"

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/metadata.h>

#include <algorithm>
#include <deque>
#include <cmath>
#include <iostream>
#include <filesystem>
#include <cstdint>
#include <cfloat>
#include <limits>
#if defined(CODEX_RELEASE_COMBAT_QA)
#include <fstream>
#endif

#if defined(_DEBUG)
#pragma comment(lib, "assimp-vc143-mtd.lib")
#else
#pragma comment(lib, "assimp-vc143-mt.lib")
#endif

using namespace DirectX::SimpleMath;

#include "SwordTrajectoryPose.inl"
#include "ContactReverseRecoil.inl"

namespace
{
    std::array<std::deque<std::unique_ptr<CpuSkinnedMesh>>, 2> g_PreparedAnimated;
    bool HasAnimationFlag(const aiNode* node,const char* key)
    {
        if(!node)return false;
        bool baked=false;
        if(node->mMetaData && node->mMetaData->Get(key,baked) && baked)return true;
        if(node->mMetaData)
        {
            std::int32_t integer=0;std::uint64_t unsignedValue=0;float single=0;double number=0;
            if((node->mMetaData->Get(key,integer) && integer==1) ||
               (node->mMetaData->Get(key,unsignedValue) && unsignedValue==1) ||
               (node->mMetaData->Get(key,single) && single==1) ||
               (node->mMetaData->Get(key,number) && number==1))return true;
        }
        for(unsigned i=0;i<node->mNumChildren;++i)if(HasAnimationFlag(node->mChildren[i],key))return true;
        return false;
    }
	// Assimp読み込み時に共通で使う設定。
	// 左手座標へそろえ、三角形化し、ボーンウェイト数も描画側で扱いやすい数へ制限する。
	constexpr unsigned int ImportFlags =
		aiProcess_ConvertToLeftHanded |
		aiProcess_Triangulate |
		aiProcess_GenSmoothNormals |
		aiProcess_LimitBoneWeights;

	// 再生時間がクリップ終端を超えた時の安全な折り返し。
	double WrapTicks(double ticks, double duration)
	{
		if (duration <= 0.0) return 0.0;
		double wrapped = std::fmod(ticks, duration);
		if (wrapped < 0.0) wrapped += duration;
		return wrapped;
	}

	// Assimpの色をゲーム側のMATERIAL用Colorへ変換する。
	Color ConvertColor(const aiColor4D& color)
	{
		return Color(color.r, color.g, color.b, color.a);
	}
}

bool CpuSkinnedMesh::Load(const std::string& filename, const std::string& textureDirectory, bool grounded)
{
	Uninit();
    auto& prepared = g_PreparedAnimated[grounded];
    if (filename == "assets/model/PlayerAnimated/Model/Character.fbx" && !prepared.empty()) {
        *this=std::move(*prepared.front());
        prepared.pop_front();
        auto source=StageResourceCache::Model(filename);
        LoadMaterials(source->GetScene(),textureDirectory,filename);
        CreateBuffers();
        m_Shader.Create("Shader/litTextureVS.hlsl","Shader/litTexturePS.hlsl");
        m_Loaded=true;
        BloodSurface();
        return true;
    }
    auto importer = StageResourceCache::Model(filename);
	const aiScene* scene = importer->GetScene();
	if (!scene || !scene->mRootNode)
	{
		std::cout << "animated mesh load error: " << filename << " " << importer->GetErrorString() << std::endl;
		return false;
	}

	m_GlobalInverseTransform = ConvertMatrix(scene->mRootNode->mTransformation);
	m_GlobalInverseTransform = m_GlobalInverseTransform.Invert();
	m_RootNodeIndex = CopyNodeHierarchy(scene->mRootNode);

	LoadMaterials(scene, textureDirectory, filename);
	LoadMeshes(scene);
	NormalizeWeights();
	BuildWeaponlessDrawRanges(filename == "assets/model/PlayerTemporary/Model/Character.fbx",
		filename == "assets/CharacterOutput/Hunter_MotionPolish_v02/After/Game/Hunter_BindPose.fbx");

	if (m_BaseVertices.empty() || m_Indices.empty())
	{
		Uninit();
		return false;
	}

	m_SkinnedVertices = m_BaseVertices;
	CreateBuffers();
	m_Shader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");
	m_Loaded = true;

	if (scene->HasAnimations())
	{
		CopyAnimationClip(scene, "Idle", true, true);
	}

	BloodSurface(); // Build topology during loading, never at the first hit.
	return true;
}

bool CpuSkinnedMesh::AddAnimationClip(
	const std::string& clipName,
	const std::string& filename,
	bool alreadyRetargeted,
	bool lockHorizontalRootMotion,
	bool lockVerticalRootMotion,
	std::span<const char* const> requiredBones)
{
	if (clipName.empty()) return false;
    auto ready=m_PreparedClips.find(clipName);
    if(ready!=m_PreparedClips.end() && ready->second==filename && requiredBones.empty()) {
        m_PreparedClips.erase(ready);
        m_ClipSourcePaths[clipName]=filename;
        if (clipName == "Idle") ConfigureIdleLeftFingerFlex();
        return true;
    }
    // A different file replaces this logical clip. Its old prewarm token must
    // not later claim that the previous file is still loaded.
    if(ready!=m_PreparedClips.end())m_PreparedClips.erase(ready);

	auto importer = StageResourceCache::Model(filename);
	const aiScene* scene = importer->GetScene();
	if (!scene || !scene->HasAnimations())
	{
		std::cout << "animation load error: " << filename << " " << importer->GetErrorString() << std::endl;
		return false;
	}

    const bool copied=CopyAnimationClip(scene, clipName, alreadyRetargeted, lockHorizontalRootMotion, lockVerticalRootMotion, requiredBones);
    if (copied)
    {
        m_ClipSourcePaths[clipName] = filename;
        if (clipName == "Idle") ConfigureIdleLeftFingerFlex();
    }
    return copied;
}

bool CpuSkinnedMesh::CaptureContactRecoilReference(const std::string& name)
{
    const auto found=m_Clips.find(name);
    if(name.find("AttackDeflected")!=0 || found==m_Clips.end())return false;
    const auto& poses=m_ContactQueryPose.size()==m_Nodes.size()?m_ContactQueryPose:m_CurrentLocalPose;
    if(poses.size()!=m_Nodes.size())return false;
    m_ContactRecoilClip=name;m_ContactRecoilPose=poses;m_ContactRecoilFirst.clear();
    m_ContactSupportFromDisplayed=m_CurrentLocalPose.size()==m_Nodes.size();
#if defined(_DEBUG)
    // Explicit isolated comparison; not a normal-game tuning value.
    static const bool queryBaseline=std::filesystem::exists("query-recoil-support.enabled");
    if(queryBaseline)m_ContactSupportFromDisplayed=false;
#endif
    if(m_ContactSupportFromDisplayed)for(size_t n=0;n<m_Nodes.size();++n){
        const auto& node=m_Nodes[n].Name;
        const bool support=node.find("Hips")!=std::string::npos || node.find("UpLeg")!=std::string::npos ||
            node.find("Leg")!=std::string::npos || node.find("Foot")!=std::string::npos || node.find("Toe")!=std::string::npos;
        // The query advances collision sockets without replacing displayed-pose
        // history. A stopped strike must not finish its next footstep through
        // the entry blend. Freeze the support chain that was actually shown.
        if(support)m_ContactRecoilPose[n]=m_CurrentLocalPose[n];
    }
    if(m_ContactSupportFromDisplayed){
        std::vector<Matrix> queryGlobal(m_Nodes.size()),heldGlobal(m_Nodes.size());
        for(size_t n=0;n<m_Nodes.size();++n){
            const int parent=m_Nodes[n].Parent;
            const Matrix queryParent=parent>=0?queryGlobal[parent]:Matrix::Identity;
            Matrix heldParent=parent>=0?heldGlobal[parent]:Matrix::Identity;
            queryGlobal[n]=ComposeLocalPose(poses[n])*queryParent;
            if(parent>=0 && m_Nodes[parent].Name.find("Hips")!=std::string::npos && m_Nodes[n].Name.find("Spine")!=std::string::npos){
                Vector3 scale,position;Quaternion queryRotation,parentRotation;
                if(queryGlobal[n].Decompose(scale,queryRotation,position) && heldParent.Decompose(scale,parentRotation,position)){
                    // Keep the current upper-body/weapon orientation when the
                    // stopped pelvis uses the displayed support pose. Rotation
                    // only: do not stretch the spine or move its local origin.
                    auto rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(queryRotation)*Matrix::CreateFromQuaternion(parentRotation).Invert());rotation.Normalize();
                    m_ContactRecoilPose[n].Rotation=rotation;
                }
            }
            heldGlobal[n]=ComposeLocalPose(m_ContactRecoilPose[n])*heldParent;
        }
    }
    for(const auto& node:m_Nodes){
        Matrix local=node.LocalTransform;
        if(auto channel=found->second.ChannelIndexMap.find(node.Name);channel!=found->second.ChannelIndexMap.end())
            local=BuildChannelTransform(found->second.Channels[channel->second],0,node.LocalTransform);
        m_ContactRecoilFirst.push_back(DecomposeLocalPose(local));
    }
    return true;
}

void CpuSkinnedMesh::Play(
	const std::string& clipName,
	bool loop,
	float speed,
	bool restart,
	float blendSeconds,
	float startNormalizedTime,
	float outgoingCut,
	float visualPhaseOffset)
{
	auto clipIt = m_Clips.find(clipName);
	if (clipIt == m_Clips.end()) return;

	if (restart || m_CurrentClipName != clipName)
	{
		if (clipName != "Attack01" || restart) m_WalkAttackContact.Active = false;
        if (clipName != m_MotionContact.Target || (restart && m_CurrentClipName==clipName))
            m_MotionContact.Active = false;
		if ((clipName == "Walk" || clipName == "Run") &&
			m_WeaponCarryPoseEnabled && GetClipSourcePath("Idle") == PlayerAnimationProfile::FullBodyIdleFile)
		{
			if (m_CurrentClipName == "Idle" && !m_LastEvaluationWasContactQuery &&
				m_LastPoseDrawable && !m_LastUsedBasePoseFallback)
				m_LocomotionIdleElbowGap = MeasureIdleElbowGap(m_CurrentLocalPose, 0.0f);
			else if (m_CurrentClipName != "Walk" && m_CurrentClipName != "Run")
				m_LocomotionIdleElbowGap = 0.0f;
		}
        if(clipName!=m_ContactRecoilClip){m_ContactRecoilClip.clear();m_ContactRecoilPose.clear();m_ContactRecoilFirst.clear();}
        if(clipName!=m_ContactRecoilClip){
            m_ContactReverseActive=false;m_ContactReversePose.clear();
            m_ContactHistoryHead=m_ContactHistoryCount=0;m_ContactHistoryClock=0;m_ContactHistorySource.clear();
        }
		StartBlend(blendSeconds);
		if (outgoingCut >= 0.0f) CaptureTransitionSourceCut(outgoingCut);
		m_PreviousClipName = m_CurrentClipName;
		m_CurrentClipName = clipName;
		m_VisualPhaseOffset = loop ? visualPhaseOffset : 0.0f;
		// Loop transitions preserve contact phase through the last 5% of the
		// cycle. Update wraps an exact endpoint; one-shot starts keep their cap.
		m_CurrentTicks = clipIt->second.DurationTicks *
			static_cast<double>(std::clamp(startNormalizedTime, 0.0f, loop ? 1.0f : 0.95f));
	}

	m_CurrentLoop = loop;
	m_CurrentSpeed = (std::max)(0.0f, speed);
}

void CpuSkinnedMesh::Update(float deltaTime, int skinningMatrixMode,bool contactsOnly)
{
	if (!m_Loaded || !m_BufferCreated || m_Bones.empty())
	{
		return;
	}

	// FBXの出力設定によって、ボーン行列の掛け順が合わないことがある。
    std::vector<LocalBonePose> displayed;
    if(contactsOnly){deltaTime=0;displayed=m_CurrentLocalPose;}
    m_PoseEvaluationDeltaSec=std::isfinite(deltaTime)?(std::max)(deltaTime,0.f):0.f;
    if(deltaTime>1e-5f && std::isfinite(deltaTime)){
        m_OlderLocalPose=m_PreviousLocalPose;m_OlderPoseDeltaSec=m_LastPoseDeltaSec;
        m_PreviousLocalPose=m_CurrentLocalPose;m_LastPoseDeltaSec=deltaTime;
    }
	// Debugツールから切り替えられるよう、更新前に今回使うモードを保存しておく。
	m_SkinningMatrixMode = std::clamp(skinningMatrixMode, 0, 11);

	const AnimationClip* clip = nullptr;
	auto clipIt = m_Clips.find(m_CurrentClipName);
	if (clipIt != m_Clips.end())
	{
		clip = &clipIt->second;
	}
	else if (!m_Clips.empty())
	{
		clip = &m_Clips.begin()->second;
		m_CurrentClipName = clip->Name;
	}

    // Wall variants share gameplay phase clocks and the normal local-pose
    // crossfade. Only the authored trajectory changes; wall collision remains.
    if(m_CompactWallAttack){
        if(auto wall=m_Clips.find("Wall"+m_CurrentClipName);wall!=m_Clips.end())clip=&wall->second;
    }

	if (clip)
	{
		const double ticksPerSecond = clip->TicksPerSecond > 0.0 ? clip->TicksPerSecond : 30.0;
		const double elapsedTicks = static_cast<double>((std::max)(0.0f, deltaTime)) * ticksPerSecond * static_cast<double>(m_CurrentSpeed);
		const auto* speed = m_UsePlaybackKeys && elapsedTicks > 0.0 && clip->DurationTicks > 0.0 ?
			GetGameplaySpeedMap(m_CurrentClipName) : nullptr;
		if (speed)
			m_CurrentTicks = clip->DurationTicks * speed->Advance(m_CurrentTicks / clip->DurationTicks,
				elapsedTicks / clip->DurationTicks, m_CurrentLoop);
		else m_CurrentTicks += elapsedTicks;

		if (m_CurrentLoop)
		{
			m_CurrentTicks = WrapTicks(m_CurrentTicks, clip->DurationTicks);
		}
		else
		{
			m_CurrentTicks = (std::min)(m_CurrentTicks, clip->DurationTicks);
		}
	}
	const double playbackTicks = m_CurrentTicks;
	const std::vector<Matrix>* trialBones = nullptr;
	if (clip && m_CurrentLoop && m_VisualPhaseOffset != 0.0f)
		m_CurrentTicks = WrapTicks(playbackTicks + m_VisualPhaseOffset * clip->DurationTicks, clip->DurationTicks);
	m_VisualNormalizedTime = clip && clip->DurationTicks > 0.0 ? static_cast<float>(m_CurrentTicks / clip->DurationTicks) : 0.0f;

    // Evaluate the pose and all contact solvers at the same blend clock that
    // callers observe. Advancing after evaluation dropped the last blended
    // sample and released grounding one frame before the target was reached.
    // Contact-only queries set deltaTime to zero above and never advance it.
    if(m_IsBlending)
        m_BlendElapsedSeconds=(std::min)(m_BlendDurationSeconds,
            m_BlendElapsedSeconds+m_PoseEvaluationDeltaSec);
	if (m_RootNodeIndex >= 0)
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::AnimationPose);
		m_DebugRootBoneName.clear();
		m_LastRootBoneModelPosition = Vector3::Zero;
		m_WeaponCarryRotations.clear();
        m_WeaponImpactRotations.clear();
        // Archived IK probes can opt in. The game evaluates authored feet.
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        m_FootGroundRotations.clear();
		m_StopOverrides.clear();
        m_HitGroundOverrides.clear();
        m_GuardEntryGroundOverrides.clear();
#endif
        m_TerrainOverrides.clear();
		m_WalkAttackOverrideCount=0;
        m_MotionPelvisOffset=Vector3::Zero;
        m_MotionPelvisRotation=Quaternion::Identity;
		m_SwordRotations.clear();m_SwordPathResults.clear();
		PrepareAttackPose(clip);
		PrepareWeaponCarryPose(clip);
        PrepareWeaponImpact(clip);
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        PrepareFootGrounding(clip);
		PrepareLocomotionStop(clip,contactsOnly?0.f:deltaTime);
        PrepareHitGrounding(clip);
        PrepareGuardEntryGrounding(clip);
        PrepareTerrainContact(clip);
#endif
        PrepareCompactOffHand(clip);
        PrepareSwordPaths(clip);
		// Capture the fully prepared incoming pose on the final pass. Bone
		// samples taken by the procedural helpers can omit pose edit layers.
		m_CaptureBlendIncomingOffsets = !contactsOnly && m_IsBlending &&
			m_CrossFadeMethod == AnimationTransition::IncomingMotionOffset && m_BlendIncomingOffsets.empty();
		if (m_CaptureBlendIncomingOffsets) m_BlendIncomingOffsets.resize(m_Nodes.size());
		m_CaptureBlendQuintic = !contactsOnly && m_IsBlending &&
			m_CrossFadeMethod == AnimationTransition::WalkAttackQuintic && m_BlendQuintic.empty();
		if(m_CaptureBlendQuintic)m_BlendQuintic.resize(m_Nodes.size());
		UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
		m_CaptureBlendIncomingOffsets = false;
		m_CaptureBlendQuintic=false;
		StabilizeLocomotionElbow(clip);
        if (!contactsOnly && !m_PoseOnlySample) ApplyWalkAttackContact(clip);
        if (!contactsOnly && !m_PoseOnlySample) ApplyMotionConnection(clip);
        if (!contactsOnly && !m_PoseOnlySample) ApplyIdleFloorRecovery(clip);
#if defined(CODEX_LEGACY_FOOT_IK_QA)
		if (!contactsOnly && !m_PoseOnlySample) ApplyDirectionalFootPlant(clip);
#endif
		if (!contactsOnly && !m_PoseOnlySample) trialBones = PrepareLocomotionBlendBones(clip);
	}
	m_CurrentTicks = playbackTicks;

    if(contactsOnly){m_LastEvaluationWasContactQuery=true;m_ContactQueryPose=m_CurrentLocalPose;m_CurrentLocalPose=std::move(displayed);return;}
    m_LastEvaluationWasContactQuery=false;
    if(m_PoseOnlySample)return;
    if(m_CrossFadeMethod==3 && m_IsBlending)m_BlendRotationPath=m_NextBlendRotationPath;
	if (m_IsBlending)
	{
		if (m_BlendElapsedSeconds >= m_BlendDurationSeconds)
		{
			m_IsBlending = false;
			m_PreviousPoseMatrices.clear();
			m_BlendSourceLocalPose.clear();
			m_BlendIncomingOffsets.clear();
			m_BlendQuintic.clear();
			m_TransitionCutOffsets.clear();
			m_TransitionSourceEnd = -1.0f;
			m_BlendElapsedSeconds = 0.0f;
			m_BlendDurationSeconds = 0.0f;
		}
	}

	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Skinning);
		SkinVertices(trialBones);
        if (trialBones && m_LastUsedBasePoseFallback)
        {
            m_LocomotionBlendApplied = false;
            SkinVertices();
        }
        ++m_BloodPoseRevision;
	}
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::VertexUpload);
		m_VertexBuffer.Modify(m_SkinnedVertices);
	}
}

void CpuSkinnedMesh::PrepareWeaponImpact(const AnimationClip* clip)
{
    m_WeaponImpactRotations.clear();m_WeaponImpactError=0;
    Vector3 offset=m_WeaponImpactOffset;
    if(!clip || !std::isfinite(offset.LengthSquared()) || offset.LengthSquared()<1e-8f)return;
    const float length=offset.Length();if(length>6)offset*=6/length;
    const char* names[]={"mixamorig:RightArm","mixamorig:RightForeArm","mixamorig:RightHand"};
    int joint[3]={-1,-1,-1};
    for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])joint[j]=n;
    if(joint[0]<0 || joint[1]<0 || joint[2]<0 || m_Nodes[joint[1]].Parent!=joint[0] || m_Nodes[joint[2]].Parent!=joint[1])return;
    // Fresh FK + authored edits, no normal crossfade. Rotations only: no hand
    // translation, bone stretch, bind edits or accumulation from last frame.
    m_SamplingImpactBase=true;
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};evaluate();
    const int upper=joint[0],lower=joint[1],hand=joint[2];
    const Vector3 shoulder=GetNodeModelPosition(upper),elbow=GetNodeModelPosition(lower),wrist=GetNodeModelPosition(hand);
    const float a=Vector3::Distance(shoulder,elbow),b=Vector3::Distance(elbow,wrist);
    if(a<1e-5f || b<1e-5f){m_SamplingImpactBase=false;return;}
    Vector3 scale,translation;Quaternion handRotation;m_NodeModelTransforms[hand].Decompose(scale,handRotation,translation);
    const Vector3 target=wrist+Vector3::TransformNormal(offset,m_GlobalInverseTransform.Invert());
    Vector3 axis=target-shoulder;const float epsilon=(a+b)*1e-6f;
    const float distance=std::clamp(axis.Length(),std::abs(a-b)+epsilon,a+b-epsilon);axis.Normalize();
    Vector3 pole=elbow-shoulder-axis*(elbow-shoulder).Dot(axis);
    if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitY-axis*axis.y;
    if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitX-axis*axis.x;
    pole.Normalize();
    const float projection=(a*a-b*b+distance*distance)/(2*distance);
    const Vector3 elbowTarget=shoulder+axis*projection+pole*std::sqrt((std::max)(0.f,a*a-projection*projection));
    const Vector3 wristTarget=shoulder+axis*distance;
    auto align=[&](int n,const Vector3& from,const Vector3& to,float limit){
        const Matrix inverse=m_NodeModelTransforms[n].Invert();
        Vector3 x=Vector3::TransformNormal(from,inverse),y=Vector3::TransformNormal(to,inverse);x.Normalize();y.Normalize();
        Vector3 rotationAxis=x.Cross(y);if(rotationAxis.LengthSquared()<1e-10f)return;rotationAxis.Normalize();
        const float angle=(std::min)(std::acos(std::clamp(x.Dot(y),-1.f,1.f)),DirectX::XMConvertToRadians(limit));
        Quaternion q=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(rotationAxis,angle)*Matrix::CreateFromQuaternion(m_CurrentLocalPose[n].Rotation));q.Normalize();m_WeaponImpactRotations[n]=q;evaluate();
    };
    align(upper,elbow-shoulder,elbowTarget-shoulder,12);
    const Vector3 changedElbow=GetNodeModelPosition(lower);
    align(lower,GetNodeModelPosition(hand)-changedElbow,wristTarget-changedElbow,18);
    Quaternion parentRotation;m_NodeModelTransforms[lower].Decompose(scale,parentRotation,translation);
    Quaternion local=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(handRotation)*Matrix::CreateFromQuaternion(parentRotation).Invert());
    local.Normalize();m_WeaponImpactRotations[hand]=local;evaluate();
    m_WeaponImpactError=Vector3::TransformNormal(target-GetNodeModelPosition(hand),m_GlobalInverseTransform).Length();
    m_SamplingImpactBase=false;
}
bool CpuSkinnedMesh::GetFootSoleModelPoint(int side,const Vector3& modelUp,Vector3& point)
{
    return SampleFootSoleModelPoint(side,modelUp,point,nullptr);
}

bool CpuSkinnedMesh::SampleFootSoleModelPoint(int side,const Vector3& modelUp,Vector3& point,
    const std::vector<Matrix>* renderedBones)
{
    if(side<0 || side>1 || !std::isfinite(modelUp.LengthSquared()) || modelUp.LengthSquared()<1e-8f)return false;
    if(!m_FootSoleCacheReady){
        for(int s=0;s<2;++s){
            const std::string prefix=s?"mixamorig:Right":"mixamorig:Left";
            int foot=-1,toe=-1;
            if(auto found=m_BoneIndexMap.find(prefix+"Foot");found!=m_BoneIndexMap.end())foot=found->second;
            if(auto found=m_BoneIndexMap.find(prefix+"ToeBase");found!=m_BoneIndexMap.end())toe=found->second;
            for(size_t vertex=0;vertex<m_VertexWeights.size();++vertex){
                float weight=0;const auto& weights=m_VertexWeights[vertex];
                for(int j=0;j<4;++j)if((foot>=0 && weights.BoneIndices[j]==foot) || (toe>=0 && weights.BoneIndices[j]==toe))weight+=weights.Weights[j];
                if(weight>=.35f)m_FootSoleIndices[s].push_back(vertex);
            }
        }
        m_FootSoleCacheReady=true;
    }
    if(m_FootSoleIndices[side].empty())return false;
    Vector3 up=modelUp;up.Normalize();float minimum=FLT_MAX;
    auto deformed=[&](size_t vertex){
        Vector3 value{};const auto& weights=m_VertexWeights[vertex];
        for(int j=0;j<4;++j)if(weights.Weights[j]>0 && weights.BoneIndices[j]>=0 && weights.BoneIndices[j]<static_cast<int>(m_Bones.size()))
            value+=Vector3::Transform(m_BaseVertices[vertex].position,renderedBones?(*renderedBones)[weights.BoneIndices[j]]:
                m_Bones[weights.BoneIndices[j]].FinalMatrix)*weights.Weights[j];
        return value;
    };
    for(size_t vertex:m_FootSoleIndices[side])minimum=(std::min)(minimum,deformed(vertex).Dot(up));
    if(!std::isfinite(minimum))return false;
    point={};unsigned count=0;
    // Bottom cluster, not a guessed fixed ankle-to-ground distance. Units are
    // the actual model's cm-scale coordinates; no mesh or weights are edited.
    for(size_t vertex:m_FootSoleIndices[side]){const Vector3 value=deformed(vertex);if(value.Dot(up)<=minimum+.75f){point+=value;++count;}}
    if(!count)return false;point/=static_cast<float>(count);return std::isfinite(point.LengthSquared());
}
#if defined(CODEX_LEGACY_FOOT_IK_QA)
void CpuSkinnedMesh::PrepareFootGrounding(const AnimationClip* clip)
{
    m_FootGroundRotations.clear();m_FootGroundError[0]=m_FootGroundError[1]=0;m_FootGroundAdjusted[0]=m_FootGroundAdjusted[1]=false;
    const auto& cfg=m_FootGround;
    m_FootPlantAdjusted[0]=m_FootPlantAdjusted[1]=false;
    if(!cfg.PlantEnabled || m_FootPlantClip!=m_CurrentClipName){
        for(int side=0;side<2;++side)m_FootPlantValid[side]=m_FootPlantReleased[side]=false;
        for(int side=0;side<2;++side){m_FootPlantLastTime[side]=-1;m_FootPlantStableSamples[side]=0;}
        m_FootPlantClip=m_CurrentClipName;
    }
    if(!clip || (!cfg.Enabled && !cfg.PlantEnabled) || !cfg.Probe || !std::isfinite(cfg.Strength) || cfg.Strength<0 ||
       !std::isfinite(cfg.MaxCorrection) || cfg.MaxCorrection<0 || !std::isfinite(cfg.ActivationHeight) || cfg.ActivationHeight<=0 ||
       (m_IsBlending && m_CrossFadeMethod==0))return;
    m_SamplingFootBase=true;
    auto evaluate=[&]{UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);};evaluate();
    const Matrix inverseWorld=cfg.ModelToWorld.Invert();
    Vector3 up=Vector3::TransformNormal(Vector3::UnitY,inverseWorld);
    if(!std::isfinite(up.LengthSquared()) || up.LengthSquared()<1e-8f){m_SamplingFootBase=false;return;}
    up.Normalize();
    for(int side=0;side<2;++side){
        const std::string prefix=side?"mixamorig:Right":"mixamorig:Left";
        int joints[3]={-1,-1,-1};const std::string names[]={prefix+"UpLeg",prefix+"Leg",prefix+"Foot"};
        for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])joints[j]=n;
        if(joints[0]<0 || joints[1]<0 || joints[2]<0 || m_Nodes[joints[1]].Parent!=joints[0] || m_Nodes[joints[2]].Parent!=joints[1])continue;
        Vector3 sole;if(!GetFootSoleModelPoint(side,up,sole))continue;
        const Vector3 worldSole=Vector3::Transform(sole,cfg.ModelToWorld);Vector3 ground,normal;
        if(!cfg.Probe(worldSole,ground,normal) || !std::isfinite(ground.LengthSquared()) || !std::isfinite(normal.LengthSquared()) || normal.y<.6f)continue;
        const float gap=worldSole.y-ground.y;
        const float maxCorrection=cfg.Enabled?std::clamp(cfg.MaxCorrection,0.f,.8f):.14f;
        const float activation=cfg.Enabled?std::clamp(cfg.ActivationHeight,.01f,1.f):.14f;
        if(gap>activation || gap < -maxCorrection){m_FootPlantReleased[side]=true;continue;} // No airborne/ledge gluing.
        float fade=1.f-std::clamp((std::max)(0.f,gap)/activation,0.f,1.f);fade=fade*fade*(3-2*fade);
        const float weight=std::clamp(cfg.Strength,0.f,1.f)*fade;
        Vector3 worldOffset(0,cfg.Enabled?std::clamp(-gap,-maxCorrection,maxCorrection)*weight:0,0);
        if(cfg.PlantEnabled && !m_FootPlantReleased[side]){
            // Only a near-ground recovery foot can acquire an anchor. Once it
            // lifts or exceeds the bounded reach, never reacquire mid-action.
            if(gap>.14f || gap<-.14f)m_FootPlantReleased[side]=true;
            else {
                // The bottom-cluster centroid is reliable for height, but can
                // jump heel-to-toe during ankle rotation. Anchor a stable joint
                // landmark horizontally; retain the authored ankle orientation.
                const Vector3 localAnkle=GetNodeModelPosition(joints[2]);
                const Vector3 worldAnkle=Vector3::Transform(localAnkle,cfg.ModelToWorld);
                if(std::isfinite(cfg.PlantTimeSec) && cfg.PlantTimeSec>m_FootPlantLastTime[side]+1e-5f){
                    const float elapsed=cfg.PlantTimeSec-m_FootPlantLastTime[side];
                    const float poseMove=Vector3::TransformNormal(localAnkle-m_FootPlantPreviousLocal[side],cfg.ModelToWorld).Length();
                    if(m_FootPlantLastTime[side]<0 || elapsed>.1f || poseMove>elapsed*.9f)m_FootPlantStableSamples[side]=0;
                    else m_FootPlantStableSamples[side]=(std::min)(3,m_FootPlantStableSamples[side]+1);
                    m_FootPlantLastTime[side]=cfg.PlantTimeSec;m_FootPlantPreviousLocal[side]=localAnkle;
                }
                // Do not glue a deliberate recovery step just because its sole
                // passes close to the ground. Wait for three stable FK samples.
                if(!m_FootPlantValid[side] && m_FootPlantStableSamples[side]>=3){
                    m_FootPlantAnchor[side]=worldAnkle;m_FootPlantValid[side]=true;
                }
                if(m_FootPlantValid[side]){
                Vector3 plant=m_FootPlantAnchor[side]-worldAnkle;plant.y=0;
                const float limit=std::isfinite(cfg.PlantMaxDistance)?std::clamp(cfg.PlantMaxDistance,.05f,.8f):.45f;
                const float distance=plant.Length();
                if(distance>=limit)m_FootPlantReleased[side]=true;
                else {
                    const float reachFade=1-std::clamp((distance-limit*.65f)/(limit*.35f),0.f,1.f);
                    const float strength=std::isfinite(cfg.PlantStrength)?std::clamp(cfg.PlantStrength,0.f,1.f):0;
                    float support=1-std::clamp(((std::max)(gap,0.f)-.03f)/.11f,0.f,1.f);support=support*support*(3-2*support);
                    worldOffset+=plant*(strength*reachFade*reachFade*(3-2*reachFade)*support);
                    m_FootPlantAdjusted[side]=strength*support>0 && distance>1e-5f;
                }
                }
            }
        }
        const Vector3 offset=Vector3::TransformNormal(worldOffset,inverseWorld);
        if(!std::isfinite(offset.LengthSquared()) || offset.LengthSquared()<1e-8f)continue;
        const int upper=joints[0],lower=joints[1],foot=joints[2];
        const Vector3 hip=GetNodeModelPosition(upper),knee=GetNodeModelPosition(lower),ankle=GetNodeModelPosition(foot);
        const float a=Vector3::Distance(hip,knee),b=Vector3::Distance(knee,ankle);
        if(a<1e-5f || b<1e-5f)continue;
        Vector3 scale,translation;Quaternion footRotation;m_NodeModelTransforms[foot].Decompose(scale,footRotation,translation);
        // Node-model queries use model coordinates; UpdateNode's math is in
        // model coordinates too. Preserve rigid lengths and current knee plane.
        const Vector3 target=ankle+offset;Vector3 axis=target-hip;
        if(axis.LengthSquared()<1e-8f)continue;
        const float epsilon=(a+b)*1e-5f,distance=std::clamp(axis.Length(),std::abs(a-b)+epsilon,a+b-epsilon);axis.Normalize();
        Vector3 pole=knee-hip-axis*(knee-hip).Dot(axis);
        if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitZ-axis*axis.z;
        if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitX-axis*axis.x;
        pole.Normalize();const float projection=(a*a-b*b+distance*distance)/(2*distance);
        const Vector3 kneeTarget=hip+axis*projection+pole*std::sqrt((std::max)(0.f,a*a-projection*projection));
        const Vector3 ankleTarget=hip+axis*distance;
        auto align=[&](int node,Vector3 from,Vector3 to,float limit){
            const Matrix inverse=m_NodeModelTransforms[node].Invert();from=Vector3::TransformNormal(from,inverse);to=Vector3::TransformNormal(to,inverse);
            if(from.LengthSquared()<1e-8f || to.LengthSquared()<1e-8f)return;
            from.Normalize();to.Normalize();Vector3 rotationAxis=from.Cross(to);if(rotationAxis.LengthSquared()<1e-10f)return;rotationAxis.Normalize();
            const float angle=(std::min)(std::acos(std::clamp(from.Dot(to),-1.f,1.f)),DirectX::XMConvertToRadians(limit));
            Quaternion rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(rotationAxis,angle)*Matrix::CreateFromQuaternion(m_CurrentLocalPose[node].Rotation));rotation.Normalize();m_FootGroundRotations[node]=rotation;evaluate();
        };
        align(upper,knee-hip,kneeTarget-hip,25);
        const Vector3 changedKnee=GetNodeModelPosition(lower);align(lower,GetNodeModelPosition(foot)-changedKnee,ankleTarget-changedKnee,35);
        Quaternion parentRotation;m_NodeModelTransforms[lower].Decompose(scale,parentRotation,translation);
        Quaternion local=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(footRotation)*Matrix::CreateFromQuaternion(parentRotation).Invert());local.Normalize();m_FootGroundRotations[foot]=local;evaluate();
        m_FootGroundError[side]=(target-GetNodeModelPosition(foot)).Length();
        m_FootGroundAdjusted[side]=cfg.Enabled && std::abs(worldOffset.y)>1e-5f;
    }
    m_SamplingFootBase=false;
}
#endif
void CpuSkinnedMesh::SetChargeDrawback(float amount, const Vector3& back, const Vector3& down,float torsoTwistDegrees)
{
	m_ChargeDrawbackAmount = std::isfinite(amount) ? std::clamp(amount, 0.0f, 1.5f) : 0.0f;
	m_ChargeBack = back;
	m_ChargeDown = down;
	m_ChargeTorsoTwistDegrees=std::isfinite(torsoTwistDegrees)?std::clamp(torsoTwistDegrees,-12.f,12.f):0.f;
}

#include "Attack1FullBodyPose.inl"
#include "StopFootPlacement.inl"
#if defined(CODEX_LEGACY_FOOT_IK_QA)
#include "HitBlendGrounding.inl"
#include "GuardEntryGrounding.inl"
#include "TerrainContact.inl"
#endif
#include "DirectionalFootPlant.inl"
#include "WalkAttackContact.inl"
#include "MotionConnectionContact.inl"
#include "LocomotionBlendSpacePose.inl"

void CpuSkinnedMesh::PrepareAttackPose(const AnimationClip* clip)
{
	m_AttackPoseRotations.clear();
	m_ChargeHandDisplacement = Vector3::Zero;
	m_AttackPelvisOffset = Vector3::Zero;
	m_Attack1FootError = 0;
	m_AttackSupporting[0] = m_AttackSupporting[1] = false;
	if (!clip || clip->BakedAttackPose || clip->Name != "Attack01") return;
	const auto source = GetClipSourcePath(clip->Name);
	// The inherited 10/10 attack owns its full-body motion, but does not contain
	// the runtime charge arm layer. Keep the frozen historical comparison intact.
	const bool applyBody = m_Attack1Body.Enabled && !PlayerAnimationProfile::IsOriginalMotionSource(source);
	const bool applyDrawback = m_ChargeDrawbackAmount > 0.000001f && !PlayerAnimationProfile::IsHistoricalSource(source);
	if (!applyBody && !applyDrawback) return;
	m_SamplingChargeBase = true;
	UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
	if (applyBody) PrepareAttack1Body(clip);
	// Entry CrossFade still transfers the feet from Idle/Walk into this stance.
	// Only report a planted contact once the final displayed pose is unblended.
	if (m_IsBlending) m_AttackSupporting[0] = m_AttackSupporting[1] = false;
	m_SamplingChargeBase = false;
	if (!applyDrawback) return;
	// This profile is calibrated against PlayerAnimated's actual Mixamo hierarchy.
	// Unknown rigs deliberately receive no guessed Euler-axis correction.
	int joints[4] = {-1,-1,-1,-1};
	const char* names[] = {"mixamorig:RightShoulder", "mixamorig:RightArm",
		"mixamorig:RightForeArm", "mixamorig:RightHand"};
	for (int i=0; i<static_cast<int>(m_Nodes.size()); ++i)
		for (int j=0; j<4; ++j) if (m_Nodes[i].Name == names[j]) joints[j]=i;
	for (int j=0; j<4; ++j)
		if (joints[j]<0 || (j>0 && m_Nodes[joints[j]].Parent!=joints[j-1])) return;

	// Evaluate this frame's unmodified source. Never add onto last frame's result.
	// No skinning/upload or CrossFade-clock advancement occurs during these passes.
	m_SamplingChargeBase = true;
	UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
	// Inherited clips keep their authored hips/legs. Share only a small yaw
	// over the spine; full-body profiles already provide their own charge twist.
	if(!applyBody && std::abs(m_ChargeTorsoTwistDegrees)>.00001f){
		const char* spineNames[]={"mixamorig:Spine","mixamorig:Spine1","mixamorig:Spine2"};
		const float shares[]={.25f,.35f,.40f};
		for(int j=0;j<3;++j)for(int i=0;i<static_cast<int>(m_Nodes.size());++i)if(m_Nodes[i].Name==spineNames[j]){
			Vector3 axis=Vector3::TransformNormal(-m_ChargeDown,m_NodeModelTransforms[i].Invert());
			if(axis.LengthSquared()>.000001f){axis.Normalize();m_AttackPoseRotations[i]=Quaternion::CreateFromAxisAngle(axis,DirectX::XMConvertToRadians(m_ChargeTorsoTwistDegrees)*m_ChargeDrawbackAmount*shares[j]);}
			UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);break;
		}
	}
	const Vector3 start = GetNodeModelPosition(joints[3]);
	const float armLength = Vector3::Distance(GetNodeModelPosition(joints[1]), GetNodeModelPosition(joints[2])) +
		Vector3::Distance(GetNodeModelPosition(joints[2]), start);
	const Vector3 target = start + (m_ChargeBack * 0.15f + m_ChargeDown * 0.07f) * armLength * m_ChargeDrawbackAmount;
	// Share a small reach adjustment across clavicle, upper arm and elbow.
	// Derive each axis from current joint/hand directions in that joint's local frame.
	const float share[] = {0.15f, 0.65f, 0.80f};
	const float limitDegrees[] = {3.0f, 9.0f, 12.0f};
	for (int j=0; j<3; ++j)
	{
		const Vector3 hand = GetNodeModelPosition(joints[3]);
		const Vector3 joint = GetNodeModelPosition(joints[j]);
		const Matrix inverse = m_NodeModelTransforms[joints[j]].Invert();
		Vector3 from = Vector3::TransformNormal(hand-joint, inverse);
		Vector3 to = Vector3::TransformNormal(Vector3::Lerp(hand,target,share[j])-joint, inverse);
		if (from.LengthSquared()<0.000001f || to.LengthSquared()<0.000001f) continue;
		from.Normalize(); to.Normalize();
		Vector3 axis = from.Cross(to);
		if (axis.LengthSquared()<0.00000001f) continue;
		axis.Normalize();
		const float angle = (std::min)(std::acos(std::clamp(from.Dot(to),-1.0f,1.0f)),
			DirectX::XMConvertToRadians(limitDegrees[j]) * m_ChargeDrawbackAmount);
		m_AttackPoseRotations[joints[j]] = Quaternion::CreateFromAxisAngle(axis,angle);
		UpdateNodeTransform(m_RootNodeIndex, Matrix::Identity, clip, m_CurrentTicks);
	}
	m_ChargeHandDisplacement = GetNodeModelPosition(joints[3])-start;
	m_SamplingChargeBase = false;
}

void CpuSkinnedMesh::SetRightHandWeaponGrip(bool enabled)
{
	m_WeaponFingerRotations.clear();
	m_WeaponGuardRotations.clear();
	m_WeaponCarryRotations.clear();
	if (!enabled) return;
	const auto idle = m_Clips.find("Idle");
	if (idle == m_Clips.end()) return;
	const auto reference = m_Clips.find("LocomotionCarryReference");
	const auto& grip = PlayerAnimationProfile::IsRetargetedIdleSource(GetClipSourcePath("Idle")) && reference != m_Clips.end()
		? reference->second : idle->second;
	for (const char* finger : {"Thumb", "Index", "Middle", "Ring", "Pinky"})
	for (int joint = 1; joint <= 3; ++joint)
	{
		const std::string name = std::string("mixamorig:RightHand") + finger + std::to_string(joint);
		const auto channel = grip.ChannelIndexMap.find(name);
		if (channel == grip.ChannelIndexMap.end()) continue;
		for (int i = 0; i < static_cast<int>(m_Nodes.size()); ++i)
		{
			if (m_Nodes[i].Name != name) continue;
			const auto local = BuildChannelTransform(grip.Channels[channel->second],
				grip.DurationTicks * 0.2, m_Nodes[i].LocalTransform);
			m_WeaponFingerRotations[i] = DecomposeLocalPose(local).Rotation;
			break;
		}
	}
	for (const char* suffix : {"RightArm", "RightForeArm", "RightHand"})
	{
		const std::string name=std::string("mixamorig:")+suffix;
		const auto& carry=reference!=m_Clips.end()?reference->second:idle->second;
		const auto channel=carry.ChannelIndexMap.find(name);
		if(channel==carry.ChannelIndexMap.end())continue;
		for(int i=0;i<int(m_Nodes.size());++i)if(m_Nodes[i].Name==name)
		{
			m_WeaponGuardRotations[i]=DecomposeLocalPose(BuildChannelTransform(
				carry.Channels[channel->second],carry.DurationTicks*.2,m_Nodes[i].LocalTransform)).Rotation;
			break;
		}
	}
}

void CpuSkinnedMesh::ConfigureIdleLeftFingerFlex()
{
	m_IdleLeftFingerFlex.clear();
	if (GetClipSourcePath("Idle") != PlayerAnimationProfile::FullBodyIdleFile) return;
	const auto& idle = m_Clips.at("Idle");
	struct Finger { const char* Name; std::array<float, 3> Degrees; };
	// Bend progressively toward the palm. A little more flex in the outer
	// fingers gives the idle hand a relaxed shape rather than a tight fist.
	constexpr Finger fingers[]{
		{"Thumb", {-12.0f, 0.0f, 0.0f}}, {"Index", {-7.0f, -19.0f, -28.0f}},
		{"Middle", {-8.0f, -22.0f, -32.0f}}, {"Ring", {-10.0f, -24.0f, -35.0f}},
		{"Pinky", {-11.0f, -25.0f, -38.0f}}
	};
	for (const auto& finger : fingers)
	for (int joint = 0; joint < static_cast<int>(finger.Degrees.size()); ++joint)
	{
		const float degrees = finger.Degrees[joint];
		if (degrees == 0.0f) continue;
		const std::string name = std::string("mixamorig:LeftHand") + finger.Name + std::to_string(joint + 1);
		const auto node = std::find_if(m_Nodes.begin(), m_Nodes.end(), [&](const NodeInfo& n) { return n.Name == name; });
		if (node == m_Nodes.end()) continue;
		const int index = static_cast<int>(node - m_Nodes.begin());
		Matrix fingerToPalm = Matrix::Identity;
		int ancestor = index;
		while (ancestor >= 0 && m_Nodes[ancestor].Name != "mixamorig:LeftHand")
		{
			const auto& fingerNode = m_Nodes[ancestor];
			const auto channel = idle.ChannelIndexMap.find(fingerNode.Name);
			fingerToPalm *= channel == idle.ChannelIndexMap.end() ? fingerNode.LocalTransform :
				BuildChannelTransform(idle.Channels[channel->second], idle.DurationTicks * .2, fingerNode.LocalTransform);
			ancestor = fingerNode.Parent;
		}
		if (ancestor < 0) continue;
		const Vector3 palmAxis = std::string_view(finger.Name) == "Thumb" ? Vector3::UnitZ : Vector3::UnitX;
		Vector3 axis = Vector3::TransformNormal(palmAxis, fingerToPalm.Invert());
		if (axis.LengthSquared() < 1e-8f) continue;
		axis.Normalize();
		m_IdleLeftFingerFlex.emplace(index, Quaternion::CreateFromAxisAngle(axis, DirectX::XMConvertToRadians(degrees)));
	}
}

bool CpuSkinnedMesh::ApplyIdleLeftFingerFlex(int nodeIndex, Quaternion& rotation) const
{
	const auto flex = m_IdleLeftFingerFlex.find(nodeIndex);
	if (flex == m_IdleLeftFingerFlex.end()) return false;
	rotation = Quaternion::CreateFromRotationMatrix(
		Matrix::CreateFromQuaternion(flex->second) * Matrix::CreateFromQuaternion(rotation));
	return true;
}

void CpuSkinnedMesh::PrepareWeaponCarryPose(const AnimationClip* clip)
{
	if(!m_WeaponCarryPoseEnabled || !clip || m_WeaponGuardRotations.size()!=3)return;
    // The dated reference owns the entire arm/hand pose. Even the default
    // 15/10-degree carry rolls changed the original attacks after loading.
    if(PlayerAnimationProfile::IsOriginalMotionAttack(clip->Name,GetClipSourcePath(clip->Name)))return;
    const bool authored=GetClipSourcePath("Attack01").find("Player_MainMotion_v")!=std::string::npos;
    // These new clips contain an explicit sword-holding wrist pose. Applying
    // the legacy unarmed carry roll again would rotate it toward the floor.
    if(clip->BakedWeaponPose || (authored && (clip->Name=="DodgeForward" || clip->Name.starts_with("Guard"))))return;
	// Calibrated against this Paladin rig. Keep the rigid sword grip on hand +X.
	// The source locomotion is unarmed; retain a small swing around the armed Idle stance.
    const bool strafe=clip->Name.starts_with("Strafe");
	const bool locomotion=clip->Name=="Walk" || clip->Name=="Run" || strafe;
	const float guard=clip->Name=="Walk"?.88f:clip->Name=="Run"?.78f:strafe?.92f:0;
	const bool bakedCarry = GetClipSourcePath("Idle") == PlayerAnimationProfile::FullBodyIdleFile && ClipHasBakedWeaponPose("Idle");
	const float t=clip->DurationTicks>0?float(m_CurrentTicks/clip->DurationTicks):0;
	auto smooth=[](float x){x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);};
	float forearm=15,hand=10;
	if(clip->Name=="Jump"){forearm=25;hand=15;}
	else if(clip->Name=="Death")
	{
		// Settle the blade with the fallen body, rather than leaving the carry roll in place.
		const float fade=1-smooth((t-.42f)/.28f);forearm*=fade;hand*=fade;
	}
    else if((clip->Name=="Attack01" || clip->Name=="Attack02" || clip->Name=="Attack03") && !PlayerAnimationProfile::IsOriginalMotionSource(GetClipSourcePath(clip->Name)))
	{
		const auto& anim=GameTuning::Animation();
		const auto& phase=clip->Name=="Attack01"?anim.Attack1Phase:clip->Name=="Attack02"?anim.Attack2Phase:anim.Attack3Phase;
		const float end=std::clamp(phase.BEnd,.1f,.9f);
		// The horizontal second cut and rising third cut already have the right
		// active blade direction. Correct their inward preparation, then retain that arc.
		const float fadeStart=clip->Name=="Attack02"?.20f:.17f;
		const float fadeEnd=clip->Name=="Attack02"?.38f:.28f;
		const float weight=smooth(t/.10f)*(clip->Name=="Attack01"?
			(1-smooth((t-end)/(1-end))):
			(1-smooth((t-fadeStart)/(fadeEnd-fadeStart))));
		const float targetFore=clip->Name=="Attack01"?55.f:40.f;
		const float targetHand=clip->Name=="Attack01"?35.f:25.f;
		forearm+=(targetFore-forearm)*weight;hand+=(targetHand-hand)*weight;
	}
	// Evaluate the fresh, edited FBX pose plus existing full-body/charge layer, without
	// advancing clocks or adding onto the previous frame. Normal local crossfade follows.
	const bool sampling=m_SamplingChargeBase;m_SamplingChargeBase=true;
	UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
	m_SamplingChargeBase=sampling;
	for(const auto& guardPose:m_WeaponGuardRotations)
	{
		const int n=guardPose.first;const auto& name=m_Nodes[n].Name;
		Quaternion q=m_CurrentLocalPose[n].Rotation;
		if(locomotion)q=Quaternion::Slerp(q,guardPose.second,guard);
		const float roll = name=="mixamorig:RightForeArm"?forearm:name=="mixamorig:RightHand"?hand:0;
		const float degrees = bakedCarry && locomotion ? roll * (1.0f - guard) : roll;
		q=Quaternion::CreateFromRotationMatrix(Matrix::CreateRotationY(-DirectX::XMConvertToRadians(degrees))*
			Matrix::CreateFromQuaternion(q));q.Normalize();m_WeaponCarryRotations[n]=q;
	}
	if(clip->Name=="Death" && t>.65f)
	{
		// The source death clip lets the long replacement blade dip through the floor.
		// Keep the wrist position and rigid grip; settle with a small wrist rotation only.
		m_SamplingChargeBase=true;
		UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
		for(const auto& item:m_WeaponGuardRotations)if(m_Nodes[item.first].Name=="mixamorig:RightHand")
		{
			const Matrix handModel=m_NodeModelTransforms[item.first];
			const Vector3 ray=Vector3::TransformNormal({90.8f,8.4f,-2.8f},handModel);
			const float length=ray.Length();const float floor=.8f;
			if(length<1 || handModel.Translation().y+ray.y>=floor)break;
			Vector3 from=ray/length,to=from;
			to.y=std::clamp((floor-handModel.Translation().y)/length,-.99f,.99f);
			const float horizontal=std::sqrt(from.x*from.x+from.z*from.z);
			if(horizontal<.0001f)break;
			const float scale=std::sqrt(1-to.y*to.y)/horizontal;to.x*=scale;to.z*=scale;
			Vector3 axis=from.Cross(to);if(axis.LengthSquared()<1e-8f)break;
			axis=Vector3::TransformNormal(axis,handModel.Invert());axis.Normalize();
			const float angle=(std::min)(std::acos(std::clamp(from.Dot(to),-1.f,1.f)),DirectX::XMConvertToRadians(12.f))*
				smooth((t-.65f)/.15f);
			Quaternion q=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(axis,angle)*
				Matrix::CreateFromQuaternion(m_WeaponCarryRotations[item.first]));q.Normalize();
			m_WeaponCarryRotations[item.first]=q;break;
		}
		m_SamplingChargeBase=sampling;
	}
}

void CpuSkinnedMesh::StabilizeLocomotionElbow(const AnimationClip* clip)
{
	if (!m_WeaponCarryPoseEnabled || !clip || !PlayerLocomotion::MovingClip(clip->Name) ||
		!PlayerAnimationProfile::IsInheritedSource(GetClipSourcePath("Walk")) ||
		m_LocomotionBlendWeights.Count != 0) return;

	const auto findNode = [this](std::string_view name) {
		const auto node = std::find_if(m_Nodes.begin(), m_Nodes.end(),
			[name](const NodeInfo& item) { return item.Name == name; });
		return node == m_Nodes.end() ? -1 : static_cast<int>(node - m_Nodes.begin());
	};
	const int chest = findNode("mixamorig:Spine2");
	const int arm = findNode("mixamorig:RightArm");
	const int elbow = findNode("mixamorig:RightForeArm");
	const int hand = findNode("mixamorig:RightHand");
	if (chest < 0 || arm < 0 || elbow < 0 || hand < 0 || m_Nodes[elbow].Parent != arm ||
		m_Nodes[hand].Parent != elbow || m_Nodes[arm].Parent < 0) return;

	// The Paladin chest's -X points right. Keep the upper-arm vector on its
	// original swing plane after changing only its lateral component.
	Vector3 right = Vector3::TransformNormal(-Vector3::UnitX, m_NodeModelTransforms[chest]);
	if (right.LengthSquared() < 1e-8f) return;
	right.Normalize();
	const Vector3 shoulder = GetNodeModelPosition(arm);
	const Vector3 upperArm = GetNodeModelPosition(elbow) - shoulder;
	const float lengthSquared = upperArm.LengthSquared();
	const Vector3 swing = upperArm - right * upperArm.Dot(right);
	if (lengthSquared < 1e-8f || swing.LengthSquared() < 1e-8f) return;
	const bool backward = PlayerLocomotion::BackwardClip(clip->Name);
	const bool matchIdle = (clip->Name == "Walk" || clip->Name == "Run") &&
		GetClipSourcePath("Idle") == PlayerAnimationProfile::FullBodyIdleFile;
	float desiredGap = backward ? 16.0f : 19.5f;
	if (matchIdle)
	{
		if (m_LocomotionIdleElbowGap <= 0.0f)
			m_LocomotionIdleElbowGap = MeasureIdleElbowGap({}, 0.55f);
		if (m_LocomotionIdleElbowGap > 0.0f) desiredGap = m_LocomotionIdleElbowGap;
	}
	const float desiredSide = desiredGap - (shoulder - GetNodeModelPosition(chest)).Dot(right);
	const float remaining = lengthSquared - desiredSide * desiredSide;
	if (remaining <= 0.0f) return;
	const Vector3 desiredArm = swing * std::sqrt(remaining / swing.LengthSquared()) + right * desiredSide;
	const auto rotate = [this](int index, const Matrix& model, const Vector3& fromModel,
		const Vector3& toModel, float limit, float weight) {
		const Matrix inverse = model.Invert();
		Vector3 from = Vector3::TransformNormal(fromModel, inverse);
		Vector3 to = Vector3::TransformNormal(toModel, inverse);
		from.Normalize();
		to.Normalize();
		Vector3 axis = from.Cross(to);
		const float sine = axis.Length();
		if (sine < 1e-5f) return;
		axis /= sine;
		const float angle = (std::min)(std::atan2(sine, from.Dot(to)), DirectX::XMConvertToRadians(limit)) * weight;
		auto& rotation = m_CurrentLocalPose[index].Rotation;
		rotation = Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(axis, angle) *
			Matrix::CreateFromQuaternion(rotation));
		rotation.Normalize();
	};
	const float blend = GetBlendRate();
	const float weight = blend * blend * (3.0f - 2.0f * blend);
	const bool sameCarry = PlayerLocomotion::MovingClip(m_PreviousClipName) &&
		PlayerLocomotion::BackwardClip(m_PreviousClipName) == backward;
	const Matrix oldArm = m_NodeModelTransforms[arm];
	const bool alreadyAtIdleGap = matchIdle && (m_PreviousClipName == "Idle" ||
		m_PreviousClipName == "Walk" || m_PreviousClipName == "Run");
	rotate(arm, oldArm, upperArm, desiredArm, 18.0f,
		alreadyAtIdleGap || (!matchIdle && sameCarry) ? 1.0f : weight);
	const Matrix parentModel = m_NodeModelTransforms[m_Nodes[arm].Parent];
	const Matrix armChange = oldArm.Invert() * ComposeLocalPose(m_CurrentLocalPose[arm]) * parentModel;

	// Preserve the already steady blade direction in the authored backward
	// carry. In Run, return the blade toward the center of the walking carry
	// while retaining some of the original swing. The wrist remains rigid.
	if (backward || clip->Name == "Run")
	{
		Vector3 blade = Vector3::TransformNormal(Vector3::UnitX, m_NodeModelTransforms[hand]);
		blade.Normalize();
		Vector3 corrected = Vector3::TransformNormal(blade, armChange);
		corrected.Normalize();
		const float side = corrected.Dot(right);
		const float desired = backward ? blade.Dot(right) :
			std::sin(DirectX::XMConvertToRadians(9.0f)) +
			.65f * (side - std::sin(DirectX::XMConvertToRadians(19.0f)));
		const Vector3 swingPlane = corrected - side * right;
		const float inPlane = swingPlane.LengthSquared();
		if (inPlane > 1e-8f && std::abs(desired) < 1.0f)
		{
			const Vector3 target = swingPlane * std::sqrt((1.0f - desired * desired) / inPlane) + desired * right;
			rotate(elbow, m_NodeModelTransforms[elbow] * armChange, corrected, target, 16.0f, weight);
		}
	}

	// Rebuild the changed arm only. The wrist and fingers keep their evaluated
	// local rotations, and the rigid blade uses that same hand pose.
	const auto rebuild = [this](auto&& self, int index, const Matrix& parent) -> void {
		const auto& node = m_Nodes[index];
		const Matrix global = ComposeLocalPose(m_CurrentLocalPose[index]) * parent;
		m_NodeModelTransforms[index] = global * m_GlobalInverseTransform;
		if (const auto bone = m_BoneIndexMap.find(node.Name); bone != m_BoneIndexMap.end())
		{
			auto& item = m_Bones[bone->second];
			item.FinalMatrix = MakeSkinningMatrix(item.OffsetMatrix, global);
		}
		for (const int child : node.Children) self(self, child, global);
	};
	rebuild(rebuild, arm, parentModel * m_GlobalInverseTransform.Invert());
}

float CpuSkinnedMesh::MeasureIdleElbowGap(const std::vector<LocalBonePose>& pose, float time) const
{
	const auto idle = m_Clips.find("Idle");
	if (idle == m_Clips.end()) return 0.0f;
	const auto elbow = std::find_if(m_Nodes.begin(), m_Nodes.end(),
		[](const NodeInfo& node) { return node.Name == "mixamorig:RightForeArm"; });
	if (elbow == m_Nodes.end()) return 0.0f;
	const bool useLivePose = pose.size() == m_Nodes.size();
	const auto edits = m_PoseEdits.find("Idle");
	Matrix elbowToChest = Matrix::Identity;
	for (int index = static_cast<int>(elbow - m_Nodes.begin()); index >= 0; index = m_Nodes[index].Parent)
	{
		const auto& node = m_Nodes[index];
		if (node.Name == "mixamorig:Spine2") return -elbowToChest.Translation().x;
		if (useLivePose)
		{
			elbowToChest *= ComposeLocalPose(pose[index]);
			continue;
		}
		const auto channel = idle->second.ChannelIndexMap.find(node.Name);
		const Matrix local = channel == idle->second.ChannelIndexMap.end() ? node.LocalTransform :
			BuildChannelTransform(idle->second.Channels[channel->second], time * idle->second.DurationTicks, node.LocalTransform);
		auto sample = DecomposeLocalPose(local);
		if (m_PoseEditsEnabled && edits != m_PoseEdits.end())
		{
			const auto track = edits->second.Tracks.find(node.Name);
			if (track != edits->second.Tracks.end())
			{
				const auto offset = PlayerPoseAnimation::Evaluate(track->second, time);
				sample.Position += offset.Position;
				sample.Rotation = Quaternion::CreateFromRotationMatrix(
					Matrix::CreateFromQuaternion(offset.Rotation) * Matrix::CreateFromQuaternion(sample.Rotation));
			}
		}
		elbowToChest *= ComposeLocalPose(sample);
	}
	return 0.0f;
}

bool CpuSkinnedMesh::GetBoneModelTransform(const std::string& name, Matrix& result) const
{
	const auto it = m_BoneIndexMap.find(name);
	if (it == m_BoneIndexMap.end() || !m_LastPoseDrawable || m_LastUsedBasePoseFallback) return false;
	const auto& bone = m_Bones[it->second];
	result = bone.OffsetMatrix.Invert() * bone.FinalMatrix;
	return true;
}

Vector3 CpuSkinnedMesh::GetNodeModelPosition(int index) const
{
	return index >= 0 && index < static_cast<int>(m_NodeModelTransforms.size())
		? m_NodeModelTransforms[index].Translation() : Vector3::Zero;
}

float CpuSkinnedMesh::FindClosestLocomotionPhase(const std::string& name,float seedNormalizedTime) const
{
    const bool seeded=seedNormalizedTime!=-1.f;
    const float fallback=seeded?LocomotionPhase::Wrap(seedNormalizedTime):0.f;
    if(seeded && (!std::isfinite(seedNormalizedTime) || seedNormalizedTime<0.f))return fallback;
    const auto found=m_Clips.find(name);
    if(found==m_Clips.end() || m_NodeModelTransforms.size()!=m_Nodes.size() ||
       !m_LastPoseDrawable || m_LastUsedBasePoseFallback)return fallback;
    const auto& clip=found->second;
    if(!std::isfinite(clip.DurationTicks) || clip.DurationTicks<=0)return fallback;
    const char* landmarks[]={"mixamorig:LeftFoot","mixamorig:RightFoot","mixamorig:LeftLeg","mixamorig:RightLeg"};
    int indices[4]={-1,-1,-1,-1};
    for(int j=0;j<4;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)
        if(m_Nodes[n].Name==landmarks[j]){indices[j]=n;break;}
    for(int i:indices)if(i<0)return fallback;
    std::array<Vector3, 4> reference;
    for (int j = 0; j < 4; ++j)
    {
        const auto& foot = m_DirectionalFeet[j % 2];
        // Match the underlying gait; the procedural pivot is visual only.
        reference[j] = foot.Adjusted ? (j < 2 ? foot.RawModelAnkle : foot.RawModelKnee) : GetNodeModelPosition(indices[j]);
    }
    std::vector<Matrix> global(m_Nodes.size());
    // Authored main gait FBXs already contain the holding pose. Legs have no
    // extra carry layer. Evaluate only their channels and parent hierarchy;
    // never publish a sampled pose, advance playback, or change blend history.
    const auto evaluate=[&](float phase){
        for(int n=0;n<static_cast<int>(m_Nodes.size());++n){
            const auto& node=m_Nodes[n];Matrix local=node.LocalTransform;
            if(auto channel=clip.ChannelIndexMap.find(node.Name);channel!=clip.ChannelIndexMap.end())
                local=BuildChannelTransform(clip.Channels[channel->second],phase*clip.DurationTicks,node.LocalTransform);
            if(node.Parent>=n)return std::numeric_limits<float>::quiet_NaN();
            global[n]=node.Parent>=0?local*global[node.Parent]:local;
        }
        float cost=0.f;
        for(int j=0;j<4;++j){
            const Vector3 target=(global[indices[j]]*m_GlobalInverseTransform).Translation();
            cost+=Vector3::DistanceSquared(target,reference[j])*(j<2?1.f:.2f);
        }
        return cost;
    };
    // A copied phase is a real candidate, not just a starting index. Coarse
    // search must never degrade a backward-run slowdown through quantisation.
    const float seedCost=seeded?evaluate(fallback):(std::numeric_limits<float>::max)();
    if(seeded && !std::isfinite(seedCost))return fallback;
    float best=fallback,bestCost=seedCost;
    for(int sample=0;sample<32;++sample){
        const float phase=sample/32.f,cost=evaluate(phase);
        if(std::isfinite(cost) && cost<bestCost){bestCost=cost;best=phase;}
    }
    return seeded?LocomotionPhase::ChooseSeededCandidate(fallback,seedCost,best,bestCost):best;
}

bool CpuSkinnedMesh::GetNodeModelTransform(int index, Matrix& result) const
{
	if(!m_Loaded || !m_LastPoseDrawable || m_LastUsedBasePoseFallback || index<0 ||
		index>=static_cast<int>(m_NodeModelTransforms.size()))return false;
	result=m_NodeModelTransforms[index];return true;
}

std::string CpuSkinnedMesh::GetSkeletonSignature() const
{
	// Stable across runs; includes bind transforms so a replaced rig cannot silently reuse edits.
	uint64_t hash = 14695981039346656037ull;
	auto append = [&hash](const void* data, size_t size)
	{
		const auto* bytes = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 1099511628211ull; }
	};
	for (const auto& node : m_Nodes)
	{
		append(node.Name.c_str(), node.Name.size() + 1);
		append(&node.Parent, sizeof(node.Parent));
		append(&node.LocalTransform, sizeof(node.LocalTransform));
	}
	return std::to_string(hash);
}

// Keep an opted-in fighter's non-weapon hand close to its chest through a swing.
// The old straight off-hand backswing reached into the adjacent fighter's ribs.
// Rotate joints without changing arm lengths, grip or action timing. Attack3
// retains its small weapon-forearm adjustment; original enemy swings also
// receive a bounded shoulder-lane correction.
void CpuSkinnedMesh::PrepareCompactOffHand(const AnimationClip* clip)
{
    if(!m_CompactOffHand || !clip || m_CompactWallAttack || clip->BakedAttackPose || PlayerAnimationProfile::IsOriginalMotionSource(GetClipSourcePath(clip->Name)))return; // Authored/original attack owns its arm motion.
    const bool authoredClearance=GetClipSourcePath(m_CurrentClipName).find("Player_CombatContact_")!=std::string::npos;
    if(authoredClearance)return; // Both arms are already baked for these clips.
    const auto& attackSource=GetClipSourcePath("Attack01");
    const bool mainProfile=attackSource.find("Player_MainMotion_v")!=std::string::npos ||
        attackSource.find("Player_CombatContact_")!=std::string::npos;
    const bool idle=mainProfile && (clip->Name=="Idle" || clip->Name.starts_with("Guard") || clip->Name=="JustGuardDeflect");
    if(!idle && clip->Name!="Attack01" && clip->Name!="Hit" && clip->Name!="Attack03" && !(mainProfile && clip->Name=="Attack02"))return;
    int chest=-1;
    for(int i=0;i<static_cast<int>(m_Nodes.size());++i)if(m_Nodes[i].Name=="mixamorig:Spine2")chest=i;
    if(chest<0)return;
    const float phase=clip->DurationTicks>0?static_cast<float>(m_CurrentTicks/clip->DurationTicks):0.f;
    auto smooth=[](float x){x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);};
    // Hit can be held at its last sample while just-guard stun is active.
    // Keep the braced hand compact there; the next clip blends from this
    // displayed pose rather than exposing the original raised endpoint.
    const float weight=(idle || clip->Name=="Hit")?1.f:((!mainProfile && clip->Name=="Attack01")?1.f:smooth(phase/.15f))*smooth((1-phase)/.10f);
    auto compact=[&](const char* jointName,const char* childName,float limit,float vertical){
            UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
            int joint=-1,child=-1;
            for(int i=0;i<static_cast<int>(m_Nodes.size());++i){if(m_Nodes[i].Name==jointName)joint=i;if(m_Nodes[i].Name==childName)child=i;}
            if(joint<0 || child<0)return;
            const Vector3 pivot=GetNodeModelPosition(joint);
            Vector3 from=GetNodeModelPosition(child)-pivot;
            Vector3 to=GetNodeModelPosition(chest)-pivot+Vector3(0,from.Length()*vertical,0);
            if(from.LengthSquared()<1e-8f || to.LengthSquared()<1e-8f)return;
            const Matrix inverse=m_NodeModelTransforms[joint].Invert();
            from=Vector3::TransformNormal(from,inverse);to=Vector3::TransformNormal(to,inverse);from.Normalize();to.Normalize();
            Vector3 axis=from.Cross(to);if(axis.LengthSquared()<1e-8f)return;axis.Normalize();
            const float angle=(std::min)(std::acos(std::clamp(from.Dot(to),-1.f,1.f)),DirectX::XMConvertToRadians(limit))*weight;
            auto pose=m_CurrentLocalPose[joint];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(axis,angle)*Matrix::CreateFromQuaternion(pose.Rotation));pose.Rotation.Normalize();m_TerrainOverrides[joint]=pose;
    };
    if(idle){
        // Rest the free hand below the chest instead of projecting it into
        // an approaching fighter. Normal local-pose crossfades own entry/exit.
        compact("mixamorig:LeftForeArm","mixamorig:LeftHand",20.f,-.5f);
        compact("mixamorig:LeftArm","mixamorig:LeftForeArm",15.f,-.5f);
    }else if(mainProfile && clip->Name=="Attack02"){
        // The weapon arm is solved below with its hand orientation preserved.
    }else if(clip->Name=="Attack03"){
        if(mainProfile){
            compact("mixamorig:LeftForeArm","mixamorig:LeftHand",20.f,-.5f);
            compact("mixamorig:LeftArm","mixamorig:LeftForeArm",25.f,-.5f);
        }
        compact("mixamorig:RightForeArm","mixamorig:RightHand",3.f,.25f);
    }else if(!authoredClearance){
        // Tuck the elbow before aiming the hand: an elbow left at head height
        // could still touch the next fighter despite the old forearm-only fix.
        if(clip->Name=="Attack01")compact("mixamorig:LeftArm","mixamorig:LeftForeArm",mainProfile?20.f:35.f,-.35f);
        compact("mixamorig:LeftForeArm","mixamorig:LeftHand",110.f,(clip->Name=="Hit" || !mainProfile)?-.35f:.25f);
        if(clip->Name=="Hit")
            compact("mixamorig:LeftArm","mixamorig:LeftForeArm",45.f,-.5f);
        if(clip->Name=="Attack01" && !clip->BakedWeaponPose){
            compact("mixamorig:RightArm","mixamorig:RightForeArm",18.f,-.35f);
            compact("mixamorig:RightForeArm","mixamorig:RightHand",25.f,-.35f);
        }
    }

    // A blade-first close cut keeps the fist behind the blade. Merely rotating
    // toward the chest changed the blade frame and could move the forearm
    // farther into the target. Solve the wrist position, retaining its model
    // rotation and finger grip, with the original elbow bend plane.
    const float retreat=m_CompactWallAttack?0.f:(clip->Name=="Attack01"?35.f:
        (mainProfile && clip->Name=="Attack02"?12.f:(mainProfile && clip->Name=="Attack03"?10.f:0.f)));
    const float gain=smooth(phase/.12f)*smooth((1-phase)/.20f);
    if(retreat>0 && gain>0){
        UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
        int joints[3]={-1,-1,-1};const char* names[]={"mixamorig:RightArm","mixamorig:RightForeArm","mixamorig:RightHand"};
        for(int j=0;j<3;++j)for(int n=0;n<static_cast<int>(m_Nodes.size());++n)if(m_Nodes[n].Name==names[j])joints[j]=n;
        if(joints[0]<0 || joints[1]<0 || joints[2]<0)return;
        const int upper=joints[0],lower=joints[1],hand=joints[2];
        const Vector3 shoulder=GetNodeModelPosition(upper),elbow=GetNodeModelPosition(lower),wrist=GetNodeModelPosition(hand);
        const float a=Vector3::Distance(shoulder,elbow),b=Vector3::Distance(elbow,wrist);
        Vector3 scale,translation;Quaternion handRotation;m_NodeModelTransforms[hand].Decompose(scale,handRotation,translation);
        const Vector3 target=wrist+Vector3::TransformNormal(Vector3(0,0,retreat*gain),m_GlobalInverseTransform.Invert());
        Vector3 axis=target-shoulder;const float epsilon=(a+b)*1e-6f;
        if(axis.LengthSquared()<1e-8f)return;
        const float distance=std::clamp(axis.Length(),std::abs(a-b)+epsilon,a+b-epsilon);axis.Normalize();
        Vector3 pole=elbow-shoulder-axis*(elbow-shoulder).Dot(axis);
        if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitY-axis*axis.y;
        if(pole.LengthSquared()<1e-8f)pole=Vector3::UnitX-axis*axis.x;
        pole.Normalize();
        Vector3 lane=Vector3::TransformNormal(Vector3(-1,-.4f,.2f),m_GlobalInverseTransform.Invert());lane-=axis*lane.Dot(axis);
        if(lane.LengthSquared()>1e-8f){lane.Normalize();pole=Vector3::Lerp(pole,lane,gain);if(pole.LengthSquared()>1e-8f)pole.Normalize();}
        const float projection=(a*a-b*b+distance*distance)/(2*distance);
        const Vector3 desiredElbow=shoulder+axis*projection+pole*std::sqrt((std::max)(0.f,a*a-projection*projection));
        const Vector3 desiredWrist=shoulder+axis*distance;
        auto align=[&](int n,const Vector3& from,const Vector3& to,float cap){
            const Matrix inverse=m_NodeModelTransforms[n].Invert();Vector3 x=Vector3::TransformNormal(from,inverse),y=Vector3::TransformNormal(to,inverse);
            if(x.LengthSquared()<1e-8f || y.LengthSquared()<1e-8f)return;x.Normalize();y.Normalize();Vector3 ax=x.Cross(y);if(ax.LengthSquared()<1e-10f)return;ax.Normalize();
            const float angle=(std::min)(std::acos(std::clamp(x.Dot(y),-1.f,1.f)),DirectX::XMConvertToRadians(cap));
            auto pose=m_CurrentLocalPose[n];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromAxisAngle(ax,angle)*Matrix::CreateFromQuaternion(pose.Rotation));pose.Rotation.Normalize();m_TerrainOverrides[n]=pose;
            UpdateNodeTransform(m_RootNodeIndex,Matrix::Identity,clip,m_CurrentTicks);
        };
        align(upper,elbow-shoulder,desiredElbow-shoulder,60.f);
        const Vector3 changedElbow=GetNodeModelPosition(lower);align(lower,GetNodeModelPosition(hand)-changedElbow,desiredWrist-changedElbow,120.f);
        Quaternion parentRotation;m_NodeModelTransforms[lower].Decompose(scale,parentRotation,translation);
        auto pose=m_CurrentLocalPose[hand];pose.Rotation=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(handRotation)*Matrix::CreateFromQuaternion(parentRotation).Invert());pose.Rotation.Normalize();m_TerrainOverrides[hand]=pose;
    }

}

bool CpuSkinnedMesh::SetPoseEdit(const PlayerPoseAnimation::Clip& clip)
{
	if (!HasAnimationClip(clip.Name) || clip.Skeleton != GetSkeletonSignature()) return false;
    std::string error;
    if (!AnimationTimeMap::Validate(clip.Timeline,error) || !AnimationTimeMap::ValidateSpeedKeys(clip.PlaybackKeys,error)) return false;
    const double sourceSeconds=GetClipDurationSeconds(clip.Name);
    if (!clip.TimeIntervals.empty() &&
        (std::abs(clip.SourceDurationSeconds-sourceSeconds)>.002 ||
         !AnimationTimeMap::ValidateIntervals(clip.Timeline,clip.TimeIntervals,sourceSeconds,error))) return false;
    if(!PlayerPoseAnimation::ValidateSwordPaths(clip,error))return false;
    if (!PlayerPoseAnimation::ValidateSwordFrames(clip.SwordFrames, error)) return false;
    auto find=[&](const std::string& name){for(int i=0;i<static_cast<int>(m_Nodes.size());++i)if(m_Nodes[i].Name==name)return i;return -1;};
    if (!clip.SwordFrames.Keys.empty() && find(clip.SwordFrames.Hand) < 0) return false;
    for(const auto& path:clip.SwordPaths){
        const int upper=find(path.Upper),lower=find(path.Lower),hand=find(path.Hand),clavicle=find(path.Clavicle),geometry=find(path.GeometryNode);
        if(upper<0 || lower<0 || hand<0 || m_Nodes[lower].Parent!=upper || m_Nodes[hand].Parent!=lower ||
            (!path.Clavicle.empty()&&(clavicle<0||m_Nodes[upper].Parent!=clavicle)))return false;
        if(!path.GeometryNode.empty()){
            if(geometry<0)return false;
            int ancestor=geometry;while(ancestor>=0&&ancestor!=hand)ancestor=m_Nodes[ancestor].Parent;
            if(ancestor!=hand)return false;
        }
    }
	for (const auto& [name, keys] : clip.Tracks)
	{
		if (std::none_of(m_Nodes.begin(), m_Nodes.end(), [&name](const NodeInfo& node) { return node.Name == name; }))
			return false;
	}
	const auto* previous = GetPoseEdit(clip.Name);
	const bool retimed = std::any_of(clip.PlaybackKeys.begin(), clip.PlaybackKeys.end(),
		[](const AnimationTimeMap::SpeedKey& key) { return key.Rate != 1.0; }) ||
        std::any_of(clip.TimeIntervals.begin(),clip.TimeIntervals.end(),
            [](const AnimationTimeMap::Interval& interval){return interval.Enabled;});
	if (!retimed) m_PlaybackMaps.erase(clip.Name);
	else if (!previous || previous->PlaybackKeys != clip.PlaybackKeys ||
        previous->TimeIntervals != clip.TimeIntervals ||
        previous->SmoothTimeIntervals != clip.SmoothTimeIntervals || !(previous->Timeline == clip.Timeline))
	{
		PlaybackMaps maps;
		if (!maps.Speed.Set({},clip.PlaybackKeys,clip.TimeIntervals,sourceSeconds,clip.SmoothTimeIntervals,error) ||
            !maps.Edited.Set(clip.Timeline,clip.PlaybackKeys,clip.TimeIntervals,sourceSeconds,clip.SmoothTimeIntervals,error)) return false;
		m_PlaybackMaps.insert_or_assign(clip.Name, std::move(maps));
	}
	m_PoseEdits[clip.Name] = clip;
	if (clip.Name == "Attack01") m_Attack1ReferencesReady = false;
	return true;
}

void CpuSkinnedMesh::LoadPlayerPoseEdits(int model,bool mainMotionProfile,bool workshop)
{
	m_PoseEdits.clear();
	m_PlaybackMaps.clear();
	m_Attack1ReferencesReady = false;
	for (const auto& [name, source] : m_Clips)
	{
		const auto path = PlayerPoseAnimation::Path(model, name,mainMotionProfile,source.BakedAttackPose,GetClipSourcePath(name));
		std::error_code ec;
		if (!std::filesystem::exists(PlayerPoseAnimation::FilePath(path), ec)) continue;
		PlayerPoseAnimation::Clip edit;
		std::string error;
        if (!PlayerPoseAnimation::Load(path, edit, error) || edit.Model != model || edit.Name != name ||
            (!workshop && edit.EnabledInGame && !PlayerPoseAnimation::CanApplyTimelineInGame(edit,error)) ||
			((workshop || edit.EnabledInGame) && !SetPoseEdit(edit)))
			std::cout << "[PlayerPose] Skipped incompatible file: " << path << ' ' << error << '\n';
	}
}

void CpuSkinnedMesh::Draw(ModelPbrTarget armorTarget)
{
	if (!m_Loaded || !m_BufferCreated) return;

    const bool lit = !m_NeutralPreview && !Renderer::IsShadowPass();
    if(m_NeutralPreview && !Renderer::IsShadowPass()){
        if(!m_NeutralPreviewReady){m_NeutralPreviewShader.Create("Shader/previewClayVS.hlsl","Shader/previewClayPS.hlsl");m_NeutralPreviewReady=true;}
        m_NeutralPreviewShader.SetGPU();
    }else m_Shader.SetGPU();
	if (lit || Renderer::IsShadowPass()) Renderer::SetModelPbrTarget(armorTarget);
	Renderer::GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_VertexBuffer.SetGPU();
	const bool hasSword = m_EmbeddedWeaponTriangleCount > 0;
	const bool splitForTuning = lit && (PbrTuning::WantsWeaponSubsets() ||
		GameTuning::ModelPbr(armorTarget) != GameTuning::ModelPbr(ModelPbrTarget::Sword));
	const bool splitSword = hasSword && m_EmbeddedWeaponVisible &&
		(splitForTuning || (Renderer::IsShadowPass() && PbrTuning::HasAlphaOverrides()));
	const bool useWeaponlessSubsets = hasSword && (!m_EmbeddedWeaponVisible || splitSword);
	if (useWeaponlessSubsets) m_WeaponlessIndexBuffer.SetGPU();
	else m_IndexBuffer.SetGPU();
	const auto drawSubsets = [&](const std::vector<SUBSET>& subsets)
	{
		for (const SUBSET& subset : subsets)
		{
			if (subset.MaterialIdx >= m_Materials.size()) continue;

			m_Materials[subset.MaterialIdx]->SetGPU();
			if (m_Materials[subset.MaterialIdx]->isTextureEnable() &&
				subset.MaterialIdx < m_Textures.size() &&
				m_Textures[subset.MaterialIdx])
			{
				m_Textures[subset.MaterialIdx]->SetGPU();
			}

			PbrRender::DrawIndexed(
				subset.IndexNum,
				subset.IndexBase,
				subset.VertexBase);
		}
	};
	drawSubsets(useWeaponlessSubsets ? m_WeaponlessSubsets : m_Subsets);
	if (splitSword)
	{
		Renderer::SetModelPbrTarget(ModelPbrTarget::Sword);
		drawSubsets(m_EmbeddedWeaponSubsets);
	}
}

bool CpuSkinnedMesh::DrawMotionBlurBody()
{
    if (!m_Loaded || !m_BufferCreated) return false;
    const bool separateSword = m_EmbeddedWeaponTriangleCount > 0;
    if (separateSword) m_WeaponlessIndexBuffer.SetGPU();
    else m_IndexBuffer.SetGPU();
    const auto& body = separateSword ? m_WeaponlessSubsets : m_Subsets;
    auto* context = Renderer::GetDeviceContext();
    for (const auto& subset : body)
    {
        context->DrawIndexed(subset.IndexNum, subset.IndexBase, subset.VertexBase);
        Renderer::NotifyDrawCall();
    }
    return !body.empty();
}

void CpuSkinnedMesh::Uninit()
{
    m_SwordRotations.clear();m_SwordPathResults.clear();m_SamplingSwordBase=false;m_PoseOnlySample=false;
    m_BodyBlood.Reset();m_BloodPoseRevision=0;
    m_PreparedClips.clear();
    m_NeutralPreview=false;m_NeutralPreviewReady=false;m_NeutralPreviewShader=Shader{};
	m_BaseVertices.clear();
	m_SkinnedVertices.clear();
	m_Indices.clear();
	m_VertexWeights.clear();
	m_Subsets.clear();
	m_WeaponlessSubsets.clear();
	m_EmbeddedWeaponSubsets.clear();
	m_WeaponlessIndices.clear();
	m_WeaponlessIndexBuffer = IndexBuffer{};
	m_EmbeddedWeaponVisible = true;
	m_EmbeddedWeaponTriangleCount = 0;
	m_EmbeddedWeaponVertexCount = 0;
    m_EmbeddedSwordNode.clear();
	m_Materials.clear();
	m_Textures.clear();
	m_Bones.clear();
	m_BoneIndexMap.clear();
	m_Nodes.clear();
	m_NodeModelTransforms.clear();
	m_PoseEdits.clear();
	m_PlaybackMaps.clear();
	m_UsePlaybackKeys = true;
	m_PoseEditsEnabled = true;
	m_WeaponFingerRotations.clear();
	m_IdleLeftFingerFlex.clear();
	m_WeaponGuardRotations.clear();
	m_WeaponCarryRotations.clear();
	m_WeaponCarryPoseEnabled=false;
	m_LocomotionIdleElbowGap = 0.0f;
    m_WeaponImpactOffset={};m_WeaponImpactRotations.clear();m_WeaponImpactError=0;m_SamplingImpactBase=false;
	m_ChargeDrawbackAmount = 0.0f;
	m_AttackPoseRotations.clear();
	m_Attack1Body = {};
	m_Attack1ReferencesReady = false;
	m_AttackPelvisIndex = -1;
    m_CompactWallAttack=false;
	m_AttackPelvisOffset = Vector3::Zero;
	m_ChargeHandDisplacement = Vector3::Zero;
	m_SamplingChargeBase = false;
	m_Clips.clear();
    m_ClipSourcePaths.clear();
	m_CurrentClipName.clear();
    m_ContactRecoilClip.clear();m_ContactQueryPose.clear();m_ContactRecoilPose.clear();m_ContactRecoilFirst.clear();
    m_ContactReverseActive=false;m_ContactReversePose.clear();m_ContactHistorySource.clear();m_ContactReverseSource.clear();
    m_ContactHistoryHead=m_ContactHistoryCount=0;m_ContactHistoryClock=0;m_LastEvaluationWasContactQuery=false;
    for(auto& sample:m_ContactHistory)sample.Pose.clear();
    m_FootGround={};m_TerrainOverrides.clear();m_TerrainAnchorClip.clear();m_TerrainAnchorValid[0]=m_TerrainAnchorValid[1]=false;m_FootGroundRotations.clear();m_FootSoleIndices[0].clear();m_FootSoleIndices[1].clear();m_FootSoleCacheReady=false;m_SamplingFootBase=false;
	m_WalkAttackContact={};m_MotionContact={};m_MotionPelvisIndex=-1;
    m_MotionPelvisOffset=Vector3::Zero;m_MotionPelvisRotation=Quaternion::Identity;
    m_WalkAttackOverrideCount=0;m_LocomotionDisplayedLocalPose.clear();
    m_DirectionalFeet = {};
    m_DirectionalGait = 0;
    m_DirectionalJointsReady = false;
    CancelLocomotionStop();m_StopSource.clear();m_StopTarget.clear();m_StopSourceModel.clear();m_StopTargetModel.clear();m_StopSampling=false;
    m_HitGroundOverrides.clear();
    m_FootPlantClip.clear();for(int side=0;side<2;++side){m_FootPlantValid[side]=m_FootPlantReleased[side]=m_FootPlantAdjusted[side]=false;m_FootPlantAnchor[side]={};}
    for(int side=0;side<2;++side){m_FootPlantLastTime[side]=-1;m_FootPlantStableSamples[side]=0;m_FootPlantPreviousLocal[side]={};}
	m_PreviousClipName.clear();
	m_CurrentTicks = 0.0;
	m_CurrentLoop = true;
	m_CurrentSpeed = 1.0f;
	m_VisualPhaseOffset = m_VisualNormalizedTime = 0.0f;
    ClearLocomotionBlendSpace();
	m_TransitionCutOffsets.clear();
	m_TransitionSourceEnd = -1.0f;
	m_PreviousPoseMatrices.clear();
	m_CurrentLocalPose.clear();
    m_PreviousLocalPose.clear();m_OlderLocalPose.clear();m_BlendPreviousLocalPose.clear();m_BlendOlderLocalPose.clear();
    m_LastPoseDeltaSec=m_OlderPoseDeltaSec=m_BlendSourceDeltaSec=m_BlendOlderDeltaSec=0;
    m_TransitionPhaseVelocity=m_TransitionPhaseAcceleration=0;
    m_BlendQuintic.clear();m_CaptureBlendQuintic=false;
    m_BlendRotationPath.clear();m_NextBlendRotationPath.clear();m_PoseEvaluationDeltaSec=0;
	m_BlendIncomingOffsets.clear();m_CaptureBlendIncomingOffsets=false;
	m_BlendSourceLocalPose.clear();
	m_BlendDurationSeconds = 0.0f;
	m_BlendElapsedSeconds = 0.0f;
	m_IsBlending = false;
	m_CrossFadeMethod = 1;
	m_SkinningMatrixMode = 0;
	m_LastPoseDrawable = true;
	m_LastUsedBasePoseFallback = false;
	m_LastBaseDiagonal = 0.0f;
	m_LastSkinnedDiagonal = 0.0f;
	m_LastCenterMove = 0.0f;
	m_LastSkinnedMinimumY = 0.0f;
	m_BaseBoundsMin = Vector3::Zero;
	m_BaseBoundsMax = Vector3::Zero;
	m_BaseBoundsInitialized = false;
	m_RootNodeIndex = -1;
	m_GlobalInverseTransform = Matrix::Identity;
	m_Loaded = false;
	m_BufferCreated = false;
}

BodyBlood::Surface& CpuSkinnedMesh::BloodSurface()
{
    if(!m_BodyBlood.Initialized() && !m_SkinnedVertices.empty()) {
        std::vector<BodyBlood::Triangle> triangles;
        triangles.reserve(m_Indices.size()/3);
        for(const auto& subset:m_Subsets)for(unsigned i=0;i+2<subset.IndexNum;i+=3)
            triangles.push_back({{m_Indices[subset.IndexBase+i]+subset.VertexBase,
                m_Indices[subset.IndexBase+i+1]+subset.VertexBase,m_Indices[subset.IndexBase+i+2]+subset.VertexBase},subset.MaterialIdx});
        std::map<std::array<int64_t,11>,unsigned> keys;
        std::vector<unsigned> weld(m_BaseVertices.size());
        for(size_t i=0;i<m_BaseVertices.size();++i) {
            const auto&p=m_BaseVertices[i].position;const auto&w=m_VertexWeights[i];
            std::array<std::pair<int,float>,4> weights;
            for(int k=0;k<4;++k)weights[k]={w.Weights[k]>0?w.BoneIndices[k]:-1,w.Weights[k]};
            std::sort(weights.begin(),weights.end());
            std::array<int64_t,11> key{};
            key[0]=std::llround(p.x*100000);key[1]=std::llround(p.y*100000);key[2]=std::llround(p.z*100000);
            for(int k=0;k<4;++k){key[3+k*2]=weights[k].first;key[4+k*2]=std::llround(weights[k].second*100000);}
            weld[i]=keys.emplace(key,static_cast<unsigned>(keys.size())).first->second;
        }
        m_BodyBlood.Init(std::move(triangles),weld,m_SkinnedVertices);
    }
    m_BodyBlood.Sync(m_BloodPoseRevision,m_SkinnedVertices);
    return m_BodyBlood;
}

float CpuSkinnedMesh::GetCurrentTimeSeconds() const
{
	const auto clipIt = m_Clips.find(m_CurrentClipName);
	if (clipIt == m_Clips.end()) return 0.0f;

	const double ticksPerSecond = clipIt->second.TicksPerSecond > 0.0 ? clipIt->second.TicksPerSecond : 30.0;
	return static_cast<float>(m_CurrentTicks / ticksPerSecond);
}

float CpuSkinnedMesh::GetCurrentDurationSeconds() const
{
	const auto clipIt = m_Clips.find(m_CurrentClipName);
	if (clipIt == m_Clips.end()) return 0.0f;

	const double ticksPerSecond = clipIt->second.TicksPerSecond > 0.0 ? clipIt->second.TicksPerSecond : 30.0;
	return static_cast<float>(clipIt->second.DurationTicks / ticksPerSecond);
}

float CpuSkinnedMesh::GetClipDurationSeconds(const std::string& clipName) const
{
	const auto clipIt = m_Clips.find(clipName);
	if (clipIt == m_Clips.end()) return 0.0f;
	const double ticksPerSecond = clipIt->second.TicksPerSecond > 0.0 ? clipIt->second.TicksPerSecond : 30.0;
	return static_cast<float>(clipIt->second.DurationTicks / ticksPerSecond);
}

Vector3 CpuSkinnedMesh::GetClipRootDisplacement(
    const std::string& clipName, float fromNormalized, float toNormalized) const
{
    const auto found = m_Clips.find(clipName);
    if (found == m_Clips.end() || !std::isfinite(fromNormalized) || !std::isfinite(toNormalized))
        return Vector3::Zero;

    const auto& clip = found->second;
    const auto root = std::find_if(clip.Channels.begin(), clip.Channels.end(), [](const AnimationChannel& channel) {
        return channel.IsHips && channel.UseAbsoluteKeys && channel.LockHorizontalRootMotion &&
            channel.PositionKeys.size() >= 2;
    });
    if (root == clip.Channels.end()) return Vector3::Zero;
    const auto node = std::find_if(m_Nodes.begin(), m_Nodes.end(), [&](const NodeInfo& candidate) {
        return candidate.Name == root->NodeName;
    });
    if (node == m_Nodes.end()) return Vector3::Zero;

    const auto positionAt = [&](float time) {
        const double ticks = clip.DurationTicks * std::clamp(time, 0.0f, 1.0f);
        return InterpolateVector(root->PositionKeys, ticks, root->PositionKeys.front().Value);
    };
    Vector3 displacement = positionAt(toNormalized) - positionAt(fromNormalized);
    displacement.y = 0.0f;
    Matrix parentToModel = Matrix::Identity;
    for (int parent = node->Parent; parent >= 0; parent = m_Nodes[parent].Parent)
        parentToModel *= m_Nodes[parent].LocalTransform;
    displacement = Vector3::TransformNormal(displacement, parentToModel * m_GlobalInverseTransform);
    if (!std::isfinite(displacement.x) || !std::isfinite(displacement.y) || !std::isfinite(displacement.z))
        return Vector3::Zero;
    return displacement;
}

AnimationTimeMap::Map CpuSkinnedMesh::GetClipTimeMap(const std::string& name) const
{
    const auto found = m_PlaybackMaps.find(name);
    if (found != m_PlaybackMaps.end()) return found->second.Edited;
    return GetClipCutMap(name);
}
const AnimationTimeMap::Map* CpuSkinnedMesh::GetGameplaySpeedMap(const std::string& name) const
{
    if (!m_PoseEditsEnabled || m_PlaybackMaps.empty()) return nullptr;
    const auto found = m_PlaybackMaps.find(name);
    const auto* edit = found != m_PlaybackMaps.end() ? GetPoseEdit(name) : nullptr;
    return edit && edit->EnabledInGame ? &found->second.Speed : nullptr;
}
AnimationTimeMap::Map CpuSkinnedMesh::GetClipCutMap(const std::string& name) const
{
    AnimationTimeMap::Map map;
    if(auto it=m_PoseEdits.find(name);it!=m_PoseEdits.end()){
        std::string error;map.Set(it->second.Timeline,error);
    }
    return map;
}
float CpuSkinnedMesh::GetEditedClipDurationSeconds(const std::string& name) const
{
    return static_cast<float>(GetClipDurationSeconds(name)*GetClipTimeMap(name).Length());
}
void CpuSkinnedMesh::SetEditedNormalizedTime(float normalizedTime)
{
    SetCurrentNormalizedTime(static_cast<float>(GetClipTimeMap(m_CurrentClipName).SourceAtFloatNormalized(normalizedTime)));
}
void CpuSkinnedMesh::SetCurrentNormalizedTime(float normalizedTime)
{
	const auto wall = m_CompactWallAttack ? m_Clips.find("Wall" + m_CurrentClipName) : m_Clips.end();
	const auto clipIt = wall != m_Clips.end() ? wall : m_Clips.find(m_CurrentClipName);
	if (clipIt == m_Clips.end()) return;
	m_CurrentTicks = clipIt->second.DurationTicks *
		static_cast<double>(std::clamp(normalizedTime, 0.0f, 1.0f));
}

float CpuSkinnedMesh::GetBlendRate() const
{
	if (!m_IsBlending || m_BlendDurationSeconds <= 0.0f) return 1.0f;
	return std::clamp(m_BlendElapsedSeconds / m_BlendDurationSeconds, 0.0f, 1.0f);
}

const char* CpuSkinnedMesh::GetCrossFadeMethodName() const
{
	switch (m_CrossFadeMethod)
	{
	case 0: return "Legacy Vertex";
	case 2: return "Velocity-aware Local (Dead Blend)";
	case 3: return "Contact-preserving Upper-body Dead Blend";
	case AnimationTransition::IncomingMotionOffset: return "Incoming Motion Offset";
	case AnimationTransition::WalkAttackQuintic: return "Walk Attack Quintic Inertial";
	default: return "Local Bone Pose";
	}
}

size_t CpuSkinnedMesh::GetCurrentClipChannelCount() const
{
	const auto clipIt = m_Clips.find(m_CurrentClipName);
	if (clipIt == m_Clips.end()) return 0;
	return clipIt->second.Channels.size();
}

size_t CpuSkinnedMesh::GetCurrentClipMatchedChannelCount() const
{
	const auto clipIt = m_Clips.find(m_CurrentClipName);
	if (clipIt == m_Clips.end()) return 0;
	return clipIt->second.MatchedChannelCount;
}

Matrix CpuSkinnedMesh::ConvertMatrix(const aiMatrix4x4& matrix) const
{
	// AssimpのaiMatrix4x4は、FBXのノード/ボーン計算で使う時にDirectXの行列としてそのまま並べると
	// 平行移動成分や親子行列の向きが合わない。SimpleMath側でVector3::Transformへ渡すため、ここで転置してそろえる。
	return Matrix(
		matrix.a1, matrix.b1, matrix.c1, matrix.d1,
		matrix.a2, matrix.b2, matrix.c2, matrix.d2,
		matrix.a3, matrix.b3, matrix.c3, matrix.d3,
		matrix.a4, matrix.b4, matrix.c4, matrix.d4);
}

int CpuSkinnedMesh::CopyNodeHierarchy(const aiNode* node)
{
	const int nodeIndex = static_cast<int>(m_Nodes.size());

	NodeInfo copiedNode;
	copiedNode.Name = node->mName.C_Str();
	copiedNode.LocalTransform = ConvertMatrix(node->mTransformation);
	m_Nodes.emplace_back(copiedNode);

	for (unsigned int i = 0; i < node->mNumChildren; ++i)
	{
		const int childIndex = CopyNodeHierarchy(node->mChildren[i]);
		m_Nodes[childIndex].Parent = nodeIndex;
		m_Nodes[nodeIndex].Children.emplace_back(childIndex);
	}

	return nodeIndex;
}

void CpuSkinnedMesh::LoadMeshes(const aiScene* scene)
{
	m_Subsets.reserve(scene->mNumMeshes);

	for (unsigned int meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex)
	{
		const aiMesh* mesh = scene->mMeshes[meshIndex];
		const unsigned int vertexBase = static_cast<unsigned int>(m_BaseVertices.size());
		const unsigned int indexBase = static_cast<unsigned int>(m_Indices.size());

		for (unsigned int vertexIndex = 0; vertexIndex < mesh->mNumVertices; ++vertexIndex)
		{
			VERTEX_3D vertex{};
			vertex.position = Vector3(mesh->mVertices[vertexIndex].x, mesh->mVertices[vertexIndex].y, mesh->mVertices[vertexIndex].z);

			if (mesh->HasNormals())
			{
				vertex.normal = Vector3(mesh->mNormals[vertexIndex].x, mesh->mNormals[vertexIndex].y, mesh->mNormals[vertexIndex].z);
			}
			else
			{
				vertex.normal = Vector3::Up;
			}

			if (mesh->HasVertexColors(0))
			{
				vertex.color = Color(
					mesh->mColors[0][vertexIndex].r,
					mesh->mColors[0][vertexIndex].g,
					mesh->mColors[0][vertexIndex].b,
					mesh->mColors[0][vertexIndex].a);
			}
			else
			{
				vertex.color = Color(1.0f, 1.0f, 1.0f, 1.0f);
			}

			if (mesh->HasTextureCoords(0))
			{
				vertex.uv = Vector2(mesh->mTextureCoords[0][vertexIndex].x, mesh->mTextureCoords[0][vertexIndex].y);
			}
			else
			{
				vertex.uv = Vector2::Zero;
			}

			m_BaseVertices.emplace_back(vertex);
			m_VertexWeights.emplace_back(VertexWeight{});
		}

		for (unsigned int boneIndex = 0; boneIndex < mesh->mNumBones; ++boneIndex)
		{
			const aiBone* bone = mesh->mBones[boneIndex];
			const std::string boneName = bone->mName.C_Str();
			int storedBoneIndex = 0;

			const auto foundBone = m_BoneIndexMap.find(boneName);
			if (foundBone == m_BoneIndexMap.end())
			{
				storedBoneIndex = static_cast<int>(m_Bones.size());
				m_BoneIndexMap[boneName] = storedBoneIndex;

				BoneInfo boneInfo;
				boneInfo.Name = boneName;
				boneInfo.OffsetMatrix = ConvertMatrix(bone->mOffsetMatrix);
				m_Bones.emplace_back(boneInfo);
			}
			else
			{
				storedBoneIndex = foundBone->second;
			}

			for (unsigned int weightIndex = 0; weightIndex < bone->mNumWeights; ++weightIndex)
			{
				const aiVertexWeight& weight = bone->mWeights[weightIndex];
				AddWeight(vertexBase + weight.mVertexId, storedBoneIndex, weight.mWeight);
			}
		}

		for (unsigned int faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex)
		{
			const aiFace& face = mesh->mFaces[faceIndex];
			if (face.mNumIndices != 3) continue;

			for (unsigned int i = 0; i < face.mNumIndices; ++i)
			{
				m_Indices.emplace_back(face.mIndices[i]);
			}
		}

		SUBSET subset{};
		subset.MtrlName = mesh->mName.C_Str();
		subset.IndexNum = static_cast<unsigned int>(m_Indices.size()) - indexBase;
		subset.VertexNum = mesh->mNumVertices;
		subset.IndexBase = indexBase;
		subset.VertexBase = vertexBase;
		subset.MaterialIdx = mesh->mMaterialIndex;
		m_Subsets.emplace_back(subset);
	}
}

void CpuSkinnedMesh::BuildWeaponlessDrawRanges(bool legacyHunter, bool hunterMotionV2)
{
	m_WeaponlessSubsets.clear();
	m_EmbeddedWeaponSubsets.clear();
	m_WeaponlessIndices.clear();
	m_EmbeddedWeaponTriangleCount = 0;
	m_EmbeddedWeaponVertexCount = 0;
	std::vector<bool> weaponVertices(m_BaseVertices.size());
	std::vector<bool> hiddenVertices(m_BaseVertices.size());
	for (size_t vertex = 0; vertex < m_BaseVertices.size(); ++vertex)
	{
		if (vertex >= m_VertexWeights.size()) continue;
		const auto& weights = m_VertexWeights[vertex];
		float weaponWeight = 0.0f;
		for (int slot = 0; slot < 4; ++slot)
		{
			const int bone = weights.BoneIndices[slot];
			if (weights.Weights[slot] <= 0.0f || bone < 0 || bone >= m_Bones.size()) continue;
			const auto& name = m_Bones[bone].Name;
			if (name == "Weapon.R" || name == "mixamorig:Weapon")
				weaponWeight += weights.Weights[slot];
		}
		weaponVertices[vertex] = weaponWeight > 0.5f ||
			(legacyHunter && LegacyHunterSwordMask::Contains(m_BaseVertices[vertex].position));
	}
    if(legacyHunter||hunterMotionV2)BuildEmbeddedSwordGeometry(weaponVertices,legacyHunter);
	if (!hunterMotionV2 && std::find(weaponVertices.begin(), weaponVertices.end(), true) == weaponVertices.end())
	{
		m_WeaponlessSubsets = m_Subsets;
		return; // Ordinary characters/enemies share their original index buffer.
	}
	m_WeaponlessIndices.reserve(m_Indices.size());
	std::vector<unsigned int> weaponIndices;
	for (const SUBSET& subset : m_Subsets)
	{
		weaponIndices.clear();
		SUBSET range = subset;
		range.IndexBase = static_cast<unsigned int>(m_WeaponlessIndices.size());
		range.IndexNum = 0;
		for (unsigned int offset = 0; offset + 2 < subset.IndexNum; offset += 3)
		{
			const unsigned int start = subset.IndexBase + offset;
			const unsigned int weaponCorners =
				static_cast<unsigned int>(weaponVertices[subset.VertexBase + m_Indices[start]]) +
				static_cast<unsigned int>(weaponVertices[subset.VertexBase + m_Indices[start + 1]]) +
				static_cast<unsigned int>(weaponVertices[subset.VertexBase + m_Indices[start + 2]]);
			// Hide the sword-majority side of fused grip/guard seams, while preserving
			// one-sword/two-hand triangles on the glove side of the boundary.
			const bool weightedWeapon = weaponCorners == 3 ||
				((legacyHunter || hunterMotionV2) && weaponCorners >= 2);
			bool weapon = weightedWeapon;
			if (!weapon && hunterMotionV2)
			{
				const auto center = (m_BaseVertices[subset.VertexBase + m_Indices[start]].position +
					m_BaseVertices[subset.VertexBase + m_Indices[start + 1]].position +
					m_BaseVertices[subset.VertexBase + m_Indices[start + 2]].position) / 3.0f;
				weapon = HunterSwordDetailMask::Contains(center);
			}
			if (weapon)
			{
				++m_EmbeddedWeaponTriangleCount;
				for (unsigned int corner = 0; corner < 3; ++corner)
				{
					weaponIndices.push_back(m_Indices[start + corner]);
					hiddenVertices[subset.VertexBase + m_Indices[start + corner]] = true;
				}
			}
			else
			{
				for (unsigned int corner = 0; corner < 3; ++corner)
					m_WeaponlessIndices.push_back(m_Indices[start + corner]);
				range.IndexNum += 3;
			}
		}
		if (range.IndexNum) m_WeaponlessSubsets.push_back(range);
		if (!weaponIndices.empty())
		{
			SUBSET swordRange = subset;
			swordRange.IndexBase = static_cast<unsigned int>(m_WeaponlessIndices.size());
			swordRange.IndexNum = static_cast<unsigned int>(weaponIndices.size());
			m_WeaponlessIndices.insert(m_WeaponlessIndices.end(), weaponIndices.begin(), weaponIndices.end());
			m_EmbeddedWeaponSubsets.push_back(swordRange);
		}
	}
	m_EmbeddedWeaponVertexCount = std::count(hiddenVertices.begin(), hiddenVertices.end(), true);
	if (!m_EmbeddedWeaponTriangleCount)
	{
		m_WeaponlessSubsets = m_Subsets;
		m_WeaponlessIndices.clear();
		m_WeaponlessIndices.shrink_to_fit();
	}
}

void CpuSkinnedMesh::LoadMaterials(const aiScene* scene, const std::string& textureDirectory, const std::string& asset)
{
	m_Materials.resize(scene->mNumMaterials);
	m_Textures.resize(scene->mNumMaterials);

	for (unsigned int materialIndex = 0; materialIndex < scene->mNumMaterials; ++materialIndex)
	{
		const aiMaterial* assimpMaterial = scene->mMaterials[materialIndex];

		aiColor4D ambient(0.0f, 0.0f, 0.0f, 0.0f);
		aiColor4D diffuse(1.0f, 1.0f, 1.0f, 1.0f);
		aiColor4D specular(0.0f, 0.0f, 0.0f, 0.0f);
		aiColor4D emission(0.0f, 0.0f, 0.0f, 0.0f);
		float shininess = 0.0f;

		aiGetMaterialColor(assimpMaterial, AI_MATKEY_COLOR_AMBIENT, &ambient);
		aiGetMaterialColor(assimpMaterial, AI_MATKEY_COLOR_DIFFUSE, &diffuse);
		aiGetMaterialColor(assimpMaterial, AI_MATKEY_COLOR_SPECULAR, &specular);
		aiGetMaterialColor(assimpMaterial, AI_MATKEY_COLOR_EMISSIVE, &emission);
		aiGetMaterialFloat(assimpMaterial, AI_MATKEY_SHININESS, &shininess);

		MATERIAL material{};
		material.Ambient = ConvertColor(ambient);
		material.Diffuse = ConvertColor(diffuse);
		material.Specular = ConvertColor(specular);
		material.Emission = ConvertColor(emission);
		material.Shininess = shininess;
		material.TextureEnable = FALSE;

		// FBXによってはマテリアルのアルファだけ0で入ることがある。
		// 透明描画設定の影響でキャラクターが消えないよう、モデル描画用は不透明にそろえる。
		material.Ambient.w = 1.0f;
		material.Diffuse.w = 1.0f;
		material.Specular.w = 1.0f;
		material.Emission.w = 1.0f;

		aiString texturePath;
		if (AI_SUCCESS == assimpMaterial->Get(AI_MATKEY_TEXTURE(aiTextureType_DIFFUSE, 0), texturePath))
		{
			std::unique_ptr<Texture> texture = std::make_unique<Texture>();
			const aiTexture* embeddedTexture = scene->GetEmbeddedTexture(texturePath.C_Str());
			if (embeddedTexture)
			{
				if (texture->LoadFromFemory(reinterpret_cast<unsigned char*>(embeddedTexture->pcData), static_cast<int>(embeddedTexture->mWidth)))
				{
					material.TextureEnable = TRUE;
					m_Textures[materialIndex] = std::move(texture);
				}
			}
			else
			{
				std::string textureName = texturePath.C_Str();
				const size_t slashPosition = textureName.find_last_of("/\\");
				if (slashPosition != std::string::npos)
				{
					textureName = textureName.substr(slashPosition + 1);
				}

				const std::string loadPath = textureDirectory.empty() ? textureName : textureDirectory + "/" + textureName;
				if (texture->Load(loadPath))
				{
					material.TextureEnable = TRUE;
					m_Textures[materialIndex] = std::move(texture);
				}
			}
		}

		std::unique_ptr<Material> createdMaterial = std::make_unique<Material>();
		createdMaterial->Create(material, PbrMaterial::Load(*scene, *assimpMaterial, textureDirectory,
			asset, materialIndex, material));
		m_Materials[materialIndex] = std::move(createdMaterial);
	}
}

void CpuSkinnedMesh::AddWeight(unsigned int vertexIndex, int boneIndex, float weight)
{
	if (vertexIndex >= m_VertexWeights.size() || weight <= 0.0f) return;

	VertexWeight& vertexWeight = m_VertexWeights[vertexIndex];
	for (int i = 0; i < 4; ++i)
	{
		if (vertexWeight.Weights[i] <= 0.0f)
		{
			vertexWeight.BoneIndices[i] = boneIndex;
			vertexWeight.Weights[i] = weight;
			return;
		}
	}

	int smallestIndex = 0;
	for (int i = 1; i < 4; ++i)
	{
		if (vertexWeight.Weights[i] < vertexWeight.Weights[smallestIndex])
		{
			smallestIndex = i;
		}
	}

	if (weight > vertexWeight.Weights[smallestIndex])
	{
		vertexWeight.BoneIndices[smallestIndex] = boneIndex;
		vertexWeight.Weights[smallestIndex] = weight;
	}
}

void CpuSkinnedMesh::NormalizeWeights()
{
	for (VertexWeight& vertexWeight : m_VertexWeights)
	{
		float totalWeight = 0.0f;
		for (float weight : vertexWeight.Weights)
		{
			totalWeight += weight;
		}

		if (totalWeight <= 0.0001f)
		{
			vertexWeight.BoneIndices[0] = 0;
			vertexWeight.Weights[0] = 1.0f;
			continue;
		}

		for (float& weight : vertexWeight.Weights)
		{
			weight /= totalWeight;
		}
	}
}

bool CpuSkinnedMesh::DiscardUnusedAnimationClip(const std::string& clipName)
{
    if(m_CurrentClipName==clipName)return false;
    m_Clips.erase(clipName);m_ClipSourcePaths.erase(clipName);m_PreparedClips.erase(clipName);return true;
}

bool CpuSkinnedMesh::CopyAnimationClip(
	const aiScene* scene,
	const std::string& clipName,
	bool alreadyRetargeted,
	bool lockHorizontalRootMotion,
	bool lockVerticalRootMotion,
	std::span<const char* const> requiredBones)
{
	if (!scene || !scene->HasAnimations()) return false;

	const aiAnimation* sourceAnimation = scene->mAnimations[0];
	AnimationClip clip;
	clip.Name = clipName;
    if(clipName=="WallAttack01" || clipName=="WallAttack02" || clipName=="WallAttack03" || clipName=="WallGuardCounter")
        clip.Name=clipName.substr(4); // Variant lookup key is separate from the logical gameplay clip.
	clip.BakedWeaponPose=HasAnimationFlag(scene->mRootNode,"game_weapon_pose_baked");
    clip.BakedAttackPose=HasAnimationFlag(scene->mRootNode,"game_attack_pose_baked");
    // These explicitly tagged source clips contain only centimetres of cyclic
    // pelvis weight transfer, never actor travel. Keep all legacy root locks.
    const bool inPlaceSway=HasAnimationFlag(scene->mRootNode,"game_in_place_pelvis_sway") &&
        (clipName=="Walk" || clipName=="Run" || clipName.starts_with("Backward") || clipName.starts_with("Strafe"));
	clip.DurationTicks = sourceAnimation->mDuration;
	clip.TicksPerSecond = sourceAnimation->mTicksPerSecond > 0.0 ? sourceAnimation->mTicksPerSecond : 30.0;
	clip.Channels.reserve(sourceAnimation->mNumChannels);

	for (unsigned int channelIndex = 0; channelIndex < sourceAnimation->mNumChannels; ++channelIndex)
	{
		const aiNodeAnim* sourceChannel = sourceAnimation->mChannels[channelIndex];
		AnimationChannel channel;
		channel.NodeName = sourceChannel->mNodeName.C_Str();
		channel.IsHips = channel.NodeName.find("Hips") != std::string::npos;
		channel.UseAbsoluteKeys = alreadyRetargeted;
		channel.LockHorizontalRootMotion = lockHorizontalRootMotion && !inPlaceSway;
		channel.LockVerticalRootMotion = lockVerticalRootMotion;

		// モーションFBX自身の基準姿勢を保存する。
		// Character本体とは体格やボーン軸が違う場合があるため、再生時はこの姿勢との差分だけを使う。
		const aiNode* sourceNode = scene->mRootNode
			? scene->mRootNode->FindNode(sourceChannel->mNodeName)
			: nullptr;
		if (sourceNode)
		{
			channel.SourceBindLocalTransform = ConvertMatrix(sourceNode->mTransformation);
			channel.HasSourceBindLocalTransform = true;
			Matrix sourceBind = channel.SourceBindLocalTransform;
			sourceBind.Decompose(channel.SourceNodeScale, channel.SourceNodeRotation, channel.SourceNodePosition);
		}

		channel.PositionKeys.reserve(sourceChannel->mNumPositionKeys);
		for (unsigned int keyIndex = 0; keyIndex < sourceChannel->mNumPositionKeys; ++keyIndex)
		{
			const aiVectorKey& key = sourceChannel->mPositionKeys[keyIndex];
			channel.PositionKeys.push_back({ key.mTime, Vector3(key.mValue.x, key.mValue.y, key.mValue.z) });
		}

		channel.RotationKeys.reserve(sourceChannel->mNumRotationKeys);
		for (unsigned int keyIndex = 0; keyIndex < sourceChannel->mNumRotationKeys; ++keyIndex)
		{
			const aiQuatKey& key = sourceChannel->mRotationKeys[keyIndex];
			channel.RotationKeys.push_back({ key.mTime, Quaternion(key.mValue.x, key.mValue.y, key.mValue.z, key.mValue.w) });
		}

		channel.ScalingKeys.reserve(sourceChannel->mNumScalingKeys);
		for (unsigned int keyIndex = 0; keyIndex < sourceChannel->mNumScalingKeys; ++keyIndex)
		{
			const aiVectorKey& key = sourceChannel->mScalingKeys[keyIndex];
			channel.ScalingKeys.push_back({ key.mTime, Vector3(key.mValue.x, key.mValue.y, key.mValue.z) });
		}

		// モデル側のノード名とアニメーション側のチャンネル名が一致しているかを数える。
		// 一致数が少ない時は、FBX差し替え時に名前や階層が合っていない可能性を疑える。
		const bool matchesBone = m_BoneIndexMap.find(channel.NodeName) != m_BoneIndexMap.end();
		const auto matchingNode = std::find_if(
			m_Nodes.begin(),
			m_Nodes.end(),
			[&channel](const NodeInfo& node)
			{
				return node.Name == channel.NodeName;
			});
		const bool matchesNode = matchingNode != m_Nodes.end();
		if (matchesNode)
		{
			Matrix targetBind = matchingNode->LocalTransform;
			targetBind.Decompose(channel.TargetBindScale, channel.TargetBindRotation, channel.TargetBindPosition);
		}
		if (matchesBone || matchesNode)
		{
			++clip.MatchedChannelCount;
		}

		clip.ChannelIndexMap[channel.NodeName] = clip.Channels.size();
		clip.Channels.emplace_back(std::move(channel));
	}

	if (!requiredBones.empty() && (!std::isfinite(clip.DurationTicks) || clip.DurationTicks <= 0.0 ||
		!std::isfinite(clip.TicksPerSecond))) return false;
	for (const char* bone : requiredBones)
	{
		const auto channel = clip.ChannelIndexMap.find(bone);
		if (!m_BoneIndexMap.contains(bone) || channel == clip.ChannelIndexMap.end() ||
			clip.Channels[channel->second].RotationKeys.empty()) return false;
	}
	m_Clips[clipName] = std::move(clip);
	return true;
}

void CpuSkinnedMesh::UpdateNodeTransform(int nodeIndex, const Matrix& parentTransform, const AnimationClip* clip, double animationTicks)
{
	const NodeInfo& node = m_Nodes[nodeIndex];
	Matrix localTransform = node.LocalTransform;

	if (clip)
	{
		const auto channelIt = clip->ChannelIndexMap.find(node.Name);
		if (channelIt != clip->ChannelIndexMap.end())
		{
			localTransform = BuildChannelTransform(clip->Channels[channelIt->second], animationTicks, node.LocalTransform);
		}
	}

	if (m_CurrentLocalPose.size() != m_Nodes.size())
	{
		m_CurrentLocalPose.resize(m_Nodes.size());
	}
	LocalBonePose displayedPose = DecomposeLocalPose(localTransform);
    bool frozenRecoilSupport=false;
    if(clip && clip->Name==m_ContactRecoilClip && m_ContactRecoilPose.size()==m_Nodes.size() && m_ContactRecoilFirst.size()==m_Nodes.size()){
        const auto& reference=m_ContactRecoilFirst[nodeIndex];
        const auto& interrupted=m_ContactRecoilPose[nodeIndex];
        const Matrix delta=Matrix::CreateFromQuaternion(displayedPose.Rotation)*Matrix::CreateFromQuaternion(reference.Rotation).Invert();
        displayedPose.Rotation=Quaternion::CreateFromRotationMatrix(delta*Matrix::CreateFromQuaternion(interrupted.Rotation));
        displayedPose.Rotation.Normalize();
        displayedPose.Position=interrupted.Position+(displayedPose.Position-reference.Position);
        displayedPose.Scale=interrupted.Scale;
        // Lower-limb IK deltas from one fixed authoring stance are not portable
        // to every knee bend at contact. Keep the live support chain intact;
        // chest/shoulder/arm deltas provide the recoil, without dragging feet.
        const bool support=node.Name.find("Hips")!=std::string::npos ||
            node.Name.find("UpLeg")!=std::string::npos || node.Name.find("Leg")!=std::string::npos ||
            node.Name.find("Foot")!=std::string::npos || node.Name.find("Toe")!=std::string::npos;
        if(support){displayedPose=interrupted;frozenRecoilSupport=m_ContactSupportFromDisplayed;}
        localTransform=ComposeLocalPose(displayedPose);
    }
	if (nodeIndex == m_AttackPelvisIndex)
	{
		displayedPose.Position += m_AttackPelvisOffset;
		localTransform = ComposeLocalPose(displayedPose);
	}
    if(nodeIndex==m_MotionPelvisIndex && m_MotionContact.Active){
        displayedPose.Position+=m_MotionPelvisOffset;
        displayedPose.Rotation=Quaternion::CreateFromRotationMatrix(
            Matrix::CreateFromQuaternion(m_MotionPelvisRotation)*Matrix::CreateFromQuaternion(displayedPose.Rotation));
        displayedPose.Rotation.Normalize();
        localTransform=ComposeLocalPose(displayedPose);
    }
	const auto chargeRotation = m_AttackPoseRotations.find(nodeIndex);
	if (chargeRotation != m_AttackPoseRotations.end())
	{
		displayedPose.Rotation = Quaternion::CreateFromRotationMatrix(
			Matrix::CreateFromQuaternion(chargeRotation->second) * Matrix::CreateFromQuaternion(displayedPose.Rotation));
		localTransform = ComposeLocalPose(displayedPose);
	}
	const bool useLocalPoseBlend = !frozenRecoilSupport && !m_SamplingSwordBase && !m_SamplingChargeBase && !m_SamplingImpactBase && !m_SamplingFootBase &&
		m_IsBlending &&
		m_CrossFadeMethod != 0 &&
		m_BlendSourceLocalPose.size() == m_Nodes.size();
	const auto carry=m_WeaponCarryRotations.find(nodeIndex);
	if(carry!=m_WeaponCarryRotations.end())
	{
		displayedPose.Rotation=carry->second;localTransform=ComposeLocalPose(displayedPose);
	}
	// The weapon's holding pose is the editable baseline. Explicit finger/arm keys
	// must not be erased or weakened by an absolute grip or locomotion carry pose.
	const auto grip = m_WeaponFingerRotations.find(nodeIndex);
	if (grip != m_WeaponFingerRotations.end() &&
        !(clip && PlayerAnimationProfile::IsOriginalMotionAttack(clip->Name,GetClipSourcePath(clip->Name))))
	{
		displayedPose.Rotation = grip->second;
		localTransform = ComposeLocalPose(displayedPose);
	}
	if (clip && clip->Name == "Idle" && ApplyIdleLeftFingerFlex(nodeIndex, displayedPose.Rotation))
		localTransform = ComposeLocalPose(displayedPose);
	// Procedural helpers sample fresh base motion only. Apply authored translation
	// and rotation exactly once to their result, before the normal local crossfade.
	if (m_PoseEditsEnabled && !m_SamplingChargeBase && clip)
	{
		const auto edit = m_PoseEdits.find(clip->Name);
		if (edit != m_PoseEdits.end())
		{
			const auto track = edit->second.Tracks.find(node.Name);
			if (track != edit->second.Tracks.end())
			{
				const auto offset = PlayerPoseAnimation::Evaluate(track->second,
					clip->DurationTicks > 0.0 ? static_cast<float>(animationTicks / clip->DurationTicks) : 0.0f);
				displayedPose.Position += offset.Position;
				displayedPose.Rotation = Quaternion::CreateFromRotationMatrix(
					Matrix::CreateFromQuaternion(offset.Rotation) * Matrix::CreateFromQuaternion(displayedPose.Rotation));
				localTransform = ComposeLocalPose(displayedPose);
			}
		}
	}
    if(auto impact=m_WeaponImpactRotations.find(nodeIndex);impact!=m_WeaponImpactRotations.end()){
        displayedPose.Rotation=impact->second;localTransform=ComposeLocalPose(displayedPose);
    }
#if defined(CODEX_LEGACY_FOOT_IK_QA)
    if(auto foot=m_FootGroundRotations.find(nodeIndex);foot!=m_FootGroundRotations.end()){
        displayedPose.Rotation=foot->second;localTransform=ComposeLocalPose(displayedPose);
    }
#endif
    const auto sword=m_SwordRotations.find(nodeIndex);
    if(sword!=m_SwordRotations.end()){
        displayedPose.Rotation=sword->second;localTransform=ComposeLocalPose(displayedPose);
    }
	if (useLocalPoseBlend)
	{
        LocalBonePose source=m_BlendSourceLocalPose[nodeIndex];
        float rate=GetBlendRate();
        if(m_CrossFadeMethod==2){
            const float time=m_BlendElapsedSeconds;
            const float prediction=time*std::exp(-4.f*rate);
            if(m_BlendSourceDeltaSec>1e-5f && m_BlendPreviousLocalPose.size()==m_Nodes.size()){
                const auto& previous=m_BlendPreviousLocalPose[nodeIndex];
                Vector3 extension=(source.Position-previous.Position)*(prediction/m_BlendSourceDeltaSec);
                const float limit=(std::max)(1.f,source.Position.Length()*.2f);
                if(extension.Length()>limit)extension*=limit/extension.Length();
                source.Position+=extension;
                const float dot=std::clamp(std::abs(previous.Rotation.Dot(source.Rotation)),0.f,1.f);
                const float angle=2.f*std::acos(dot);
                const float extrapolation=(std::min)(prediction/m_BlendSourceDeltaSec,angle>1e-5f?.35f/angle:0.f);
                source.Rotation=Quaternion::Slerp(previous.Rotation,source.Rotation,1.f+extrapolation);
                source.Rotation.Normalize();
            }
            rate=rate*rate*(3.f-2.f*rate);
        }
        // Upper-body inertial profile: preserve the already-validated pelvis /
        // support-leg interpolation. Predicting leg velocity during a direction
        // change can pull a planted shoe through the floor or cause catch-up.
        const bool velocityProfileBone=AnimationDeadBlend::UsesUpperBodyProfile(node.Name);
        if(m_CrossFadeMethod==AnimationTransition::WalkAttackQuintic && m_BlendQuintic.size()==m_Nodes.size())
        {
            using AnimationDeadBlend::Pose;
            const Pose incoming{displayedPose.Position,displayedPose.Scale,displayedPose.Rotation};
            auto asPose=[](const LocalBonePose& pose){return Pose{pose.Position,pose.Scale,pose.Rotation};};
            if(m_CaptureBlendQuintic && clip && clip->DurationTicks>0){
                const float phase=static_cast<float>(m_CurrentTicks/clip->DurationTicks);
                constexpr float h=1.f/240.f;
                const auto sample=[&](float time){
                    const float at=std::clamp(time,0.f,1.f);
                    const auto channel=clip->ChannelIndexMap.find(node.Name);
                    const Matrix local=channel==clip->ChannelIndexMap.end()?node.LocalTransform:
                        BuildChannelTransform(clip->Channels[channel->second],at*clip->DurationTicks,node.LocalTransform);
                    auto pose=DecomposeLocalPose(local);
                    if(m_PoseEditsEnabled){
                        if(auto edit=m_PoseEdits.find(clip->Name);edit!=m_PoseEdits.end()){
                            if(auto track=edit->second.Tracks.find(node.Name);track!=edit->second.Tracks.end()){
                                const auto offset=PlayerPoseAnimation::Evaluate(track->second,at);
                                pose.Position+=offset.Position;
                                pose.Rotation=Quaternion::CreateFromRotationMatrix(
                                    Matrix::CreateFromQuaternion(offset.Rotation)*Matrix::CreateFromQuaternion(pose.Rotation));
                            }
                        }
                    }
                    return asPose(pose);
                };
                const float phase1=phase+m_TransitionPhaseVelocity*h+.5f*m_TransitionPhaseAcceleration*h*h;
                const float phase2=phase+m_TransitionPhaseVelocity*(2*h)+.5f*m_TransitionPhaseAcceleration*(2*h)*(2*h);
                const auto& previous=m_BlendPreviousLocalPose.size()==m_Nodes.size()?m_BlendPreviousLocalPose[nodeIndex]:source;
                const auto& older=m_BlendOlderLocalPose.size()==m_Nodes.size()?m_BlendOlderLocalPose[nodeIndex]:previous;
                m_BlendQuintic[nodeIndex]=AnimationDeadBlend::QuinticPoseCorrection::Capture(
                    asPose(source),asPose(previous),asPose(older),incoming,
                    sample(phase),sample(phase1),sample(phase2),
                    m_BlendSourceDeltaSec,m_BlendOlderDeltaSec,h,m_BlendDurationSeconds);
            }
            const auto result=m_BlendQuintic[nodeIndex].Apply(incoming,m_BlendElapsedSeconds);
            displayedPose={result.Position,result.Rotation,result.Scale};
        }
        else if (m_CrossFadeMethod == AnimationTransition::IncomingMotionOffset && m_BlendIncomingOffsets.size() == m_Nodes.size())
        {
            using AnimationDeadBlend::IncomingOffset;
            using AnimationDeadBlend::Pose;
            const Pose incoming{displayedPose.Position, displayedPose.Scale, displayedPose.Rotation};
            auto& offset = m_BlendIncomingOffsets[nodeIndex];
            if (m_CaptureBlendIncomingOffsets)
                offset = IncomingOffset::Between({source.Position, source.Scale, source.Rotation}, incoming);
            const auto blended = offset.Apply(incoming, m_BlendElapsedSeconds, m_BlendDurationSeconds);
            displayedPose = {blended.Position, blended.Rotation, blended.Scale};
        }
        else if(m_CrossFadeMethod==3 && velocityProfileBone && m_BlendRotationPath.size()==m_Nodes.size()){
            using AnimationDeadBlend::Pose;
            const auto& previous=m_BlendPreviousLocalPose.size()==m_Nodes.size()?m_BlendPreviousLocalPose[nodeIndex]:source;
            const auto blended=AnimationDeadBlend::Evaluate(
                Pose{source.Position,source.Scale,source.Rotation},
                Pose{previous.Position,previous.Scale,previous.Rotation},
                Pose{displayedPose.Position,displayedPose.Scale,displayedPose.Rotation},
                m_BlendSourceDeltaSec,m_BlendElapsedSeconds,
                m_BlendDurationSeconds,m_BlendRotationPath[nodeIndex],m_NextBlendRotationPath[nodeIndex]);
            displayedPose.Position=blended.Position;displayedPose.Scale=blended.Scale;displayedPose.Rotation=blended.Rotation;
        }else{
            displayedPose = BlendLocalPose(source,displayedPose,rate);
        }
		if (m_TransitionCutOffsets.size() == m_Nodes.size())
		{
			// Use the chosen outgoing endpoint during the overlap. The cut
			// contributes zero at both ends, including an interrupted blend.
			const float progress = GetBlendRate();
			const float weight = AnimationDeadBlend::Weight(progress, .5f) *
				(1.0f - AnimationDeadBlend::Weight(progress, 1.0f));
			if (weight > 0.0f)
			{
				const auto pose = m_TransitionCutOffsets[nodeIndex].ApplyWeighted(
					{displayedPose.Position, displayedPose.Scale, displayedPose.Rotation}, weight);
				displayedPose = {pose.Position, pose.Rotation, pose.Scale};
			}
		}
		localTransform = ComposeLocalPose(displayedPose);
	}
	if(!m_StopSampling && !m_SamplingChargeBase && !m_SamplingImpactBase && !m_SamplingFootBase){
        const Quaternion swordRotation=displayedPose.Rotation;
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        if(auto stop=m_StopOverrides.find(nodeIndex);stop!=m_StopOverrides.end()){
            displayedPose=stop->second;localTransform=ComposeLocalPose(displayedPose);
        }
        if(auto hitGround=m_HitGroundOverrides.find(nodeIndex);hitGround!=m_HitGroundOverrides.end()){
            displayedPose=hitGround->second;localTransform=ComposeLocalPose(displayedPose);
        }
        if(auto guardGround=m_GuardEntryGroundOverrides.find(nodeIndex);guardGround!=m_GuardEntryGroundOverrides.end()){
            displayedPose=guardGround->second;localTransform=ComposeLocalPose(displayedPose);
        }
#endif
        if(auto terrain=m_TerrainOverrides.find(nodeIndex);terrain!=m_TerrainOverrides.end()){
            displayedPose=terrain->second;localTransform=ComposeLocalPose(displayedPose);
        }
        for(int joint=0;joint<m_WalkAttackOverrideCount;++joint)
            if(m_WalkAttackOverrideNode[joint]==nodeIndex){
                displayedPose=m_WalkAttackOverridePose[joint];localTransform=ComposeLocalPose(displayedPose);break;
            }
        if(sword!=m_SwordRotations.end()){
            displayedPose.Rotation=swordRotation;localTransform=ComposeLocalPose(displayedPose);
        }
    }
    // Replay the already evaluated pose after all authoring/IK/blend layers.
    // Applying those layers again would twist the recorded hand/sword twice.
    if(m_ContactReverseActive && clip && clip->Name==m_ContactRecoilClip &&
       !m_PoseOnlySample && !m_SamplingSwordBase && !m_StopSampling &&
       !m_SamplingChargeBase && !m_SamplingImpactBase && !m_SamplingFootBase &&
       m_ContactReversePose.size()==m_Nodes.size()){
        displayedPose=m_ContactReversePose[nodeIndex];
#if defined(CODEX_LEGACY_FOOT_IK_QA)
        if(m_FootGround.RecoveryTerrainOnly)
            if(auto terrain=m_TerrainOverrides.find(nodeIndex);terrain!=m_TerrainOverrides.end())displayedPose=terrain->second;
#endif
        localTransform=ComposeLocalPose(displayedPose);
    }
	// 次の遷移が途中で割り込んでも、現在画面へ出したPoseをFromとして保存できる。
	m_CurrentLocalPose[nodeIndex] = displayedPose;

	const Matrix globalTransform = localTransform * parentTransform;
	if (m_NodeModelTransforms.size() != m_Nodes.size()) m_NodeModelTransforms.resize(m_Nodes.size());
	m_NodeModelTransforms[nodeIndex] = globalTransform * m_GlobalInverseTransform;
	if (node.Name.find("Hips") != std::string::npos || node.Name == "Root")
	{
		// 水平Root Motion除去後を含む、実際に評価されたRoot Bone位置を記録する。
		m_DebugRootBoneName = node.Name;
		m_LastRootBoneModelPosition = globalTransform.Translation();
	}
	const auto boneIt = m_BoneIndexMap.find(node.Name);
	if (boneIt != m_BoneIndexMap.end())
	{
		auto& bone = m_Bones[boneIt->second];
		bone.FinalMatrix = MakeSkinningMatrix(bone.OffsetMatrix, globalTransform);
	}

	for (int childIndex : node.Children)
	{
		UpdateNodeTransform(childIndex, globalTransform, clip, animationTicks);
	}
}

Matrix CpuSkinnedMesh::BuildChannelTransform(
	const AnimationChannel& channel,
	double animationTicks,
	const Matrix& fallbackLocalTransform) const
{
	const Vector3& targetBindScale = channel.TargetBindScale;
	const Quaternion& targetBindRotation = channel.TargetBindRotation;
	const Vector3& targetBindPosition = channel.TargetBindPosition;

	// モーションFBXのノード姿勢を、キーが無い成分の補助基準として分解しておく。
	const Vector3& sourceNodeScale = channel.HasSourceBindLocalTransform ? channel.SourceNodeScale : targetBindScale;
	const Quaternion& sourceNodeRotation = channel.HasSourceBindLocalTransform ? channel.SourceNodeRotation : targetBindRotation;
	const Vector3& sourceNodePosition = channel.HasSourceBindLocalTransform ? channel.SourceNodePosition : targetBindPosition;

	// エクスポートされたモーションFBXでは、シーンノードの姿勢と実際のキーの基準が一致しないことがある。
	// 先頭キーを参照姿勢にすれば、クリップ開始時は必ずCharacter本体の正常な姿勢になり、以降の動きだけを移植できる。
	const Vector3 sourceReferencePosition = channel.PositionKeys.empty()
		? sourceNodePosition
		: channel.PositionKeys.front().Value;
	// このモーション群はFBXのノード基準軸がCharacter本体と一致しないため、回転も先頭キーを参照姿勢にする。
	// 絶対回転の移植による関節の折れを防ぎ、各クリップ内で実際に変化した回転だけを適用する。
	const Quaternion sourceReferenceRotation = channel.RotationKeys.empty()
		? sourceNodeRotation
		: channel.RotationKeys.front().Value;
	const Vector3 sourceReferenceScale = channel.ScalingKeys.empty()
		? sourceNodeScale
		: channel.ScalingKeys.front().Value;

	const Vector3 sourcePosition = InterpolateVector(channel.PositionKeys, animationTicks, sourceReferencePosition);
	const Quaternion sourceRotation = InterpolateQuaternion(channel.RotationKeys, animationTicks, sourceReferenceRotation);
	const Vector3 sourceScale = InterpolateVector(channel.ScalingKeys, animationTicks, sourceReferenceScale);
	const bool isHipsChannel = channel.IsHips;

	// モデルと同じ骨格のFBXは、Assimpでピボット統合済みの絶対ローカルキーをそのまま使う。
	if (channel.UseAbsoluteKeys)
	{
		Vector3 filteredPosition = sourcePosition;
		if (channel.LockHorizontalRootMotion && isHipsChannel)
		{
			// 水平移動はPlayer::m_Position / m_MoveVelocity / 攻撃・回避専用移動が担当する。
			// FBXのHips X/Zをそのまま足すとモデルだけがPlayer本体から先走りする。
			filteredPosition.x = targetBindPosition.x;
			filteredPosition.z = targetBindPosition.z;
		}
		if (channel.LockVerticalRootMotion && isHipsChannel)
		{
			// 接地はActor TransformとGround Rayが担当する。FBX側の上下Root Motionを二重適用しない。
			filteredPosition.y = targetBindPosition.y;
		}
		return Matrix::CreateScale(sourceScale) *
			Matrix::CreateFromQuaternion(sourceRotation) *
			Matrix::CreateTranslation(filteredPosition);
	}

	// 位置はモーションFBXの絶対値ではなく基準姿勢からの移動量だけを足す。
	// これにより、別体型FBXの骨の長さでCharacter本体が引き伸ばされることを防ぐ。
	Vector3 positionDelta = sourcePosition - sourceReferencePosition;
	if (isHipsChannel)
	{
		// 前後左右はゲーム側の移動処理に任せ、上下の揺れだけをアニメーションから受け取る。
		positionDelta.x = 0.0f;
		positionDelta.z = 0.0f;
	}
	const Vector3 retargetedPosition = targetBindPosition + positionDelta;

	// 回転も、モーションFBXの基準回転を一度打ち消してからCharacter本体の基準回転へ加える。
	// targetBind * inverse(sourceReference) * sourceCurrent の順にして、モデルの基準姿勢へクリップ内差分を加える。
	const Matrix sourceReferenceRotationMatrix = Matrix::CreateFromQuaternion(sourceReferenceRotation);
	const Matrix sourceRotationMatrix = Matrix::CreateFromQuaternion(sourceRotation);
	const Matrix retargetedRotationMatrix =
		Matrix::CreateFromQuaternion(targetBindRotation) *
		sourceReferenceRotationMatrix.Invert() *
		sourceRotationMatrix;

	Vector3 unusedScale = Vector3::One;
	Quaternion retargetedRotation = Quaternion::Identity;
	Vector3 unusedPosition = Vector3::Zero;
	Matrix rotationOnly = retargetedRotationMatrix;
	rotationOnly.Decompose(unusedScale, retargetedRotation, unusedPosition);
	retargetedRotation.Normalize();

	// スケールは絶対値をコピーせず、モーション側の基準値に対する倍率だけを適用する。
	Vector3 retargetedScale = targetBindScale;
	if (std::abs(sourceReferenceScale.x) > 0.0001f) retargetedScale.x *= sourceScale.x / sourceReferenceScale.x;
	if (std::abs(sourceReferenceScale.y) > 0.0001f) retargetedScale.y *= sourceScale.y / sourceReferenceScale.y;
	if (std::abs(sourceReferenceScale.z) > 0.0001f) retargetedScale.z *= sourceScale.z / sourceReferenceScale.z;

	return Matrix::CreateScale(retargetedScale) *
		Matrix::CreateFromQuaternion(retargetedRotation) *
		Matrix::CreateTranslation(retargetedPosition);
}

Vector3 CpuSkinnedMesh::InterpolateVector(const std::vector<VectorKey>& keys, double animationTicks, const Vector3& fallback) const
{
	if (keys.empty()) return fallback;
	if (keys.size() == 1) return keys.front().Value;
	if (animationTicks <= keys.front().Time) return keys.front().Value;
	if (animationTicks >= keys.back().Time) return keys.back().Value;

	const auto nextIt = std::lower_bound(keys.begin() + 1, keys.end(), animationTicks,
		[](const VectorKey& key, double ticks) { return key.Time < ticks; });
	const VectorKey& next = *nextIt;
	const VectorKey& current = *(nextIt - 1);
	const double range = (std::max)(next.Time - current.Time, 0.0001);
	const float rate = static_cast<float>((animationTicks - current.Time) / range);
	return Vector3::Lerp(current.Value, next.Value, rate);
}

Quaternion CpuSkinnedMesh::InterpolateQuaternion(
	const std::vector<QuaternionKey>& keys,
	double animationTicks,
	const Quaternion& fallback) const
{
	if (keys.empty()) return fallback;
	if (keys.size() == 1) return keys.front().Value;
	if (animationTicks <= keys.front().Time) return keys.front().Value;
	if (animationTicks >= keys.back().Time) return keys.back().Value;

	const auto nextIt = std::lower_bound(keys.begin() + 1, keys.end(), animationTicks,
		[](const QuaternionKey& key, double ticks) { return key.Time < ticks; });
	const QuaternionKey& next = *nextIt;
	const QuaternionKey& current = *(nextIt - 1);
	const double range = (std::max)(next.Time - current.Time, 0.0001);
	const float rate = static_cast<float>((animationTicks - current.Time) / range);
	Quaternion result = Quaternion::Slerp(current.Value, next.Value, rate);
	result.Normalize();
	return result;
}

CpuSkinnedMesh::LocalBonePose CpuSkinnedMesh::DecomposeLocalPose(const Matrix& transform) const
{
	LocalBonePose pose;
	Matrix local = transform;
	if (!local.Decompose(pose.Scale, pose.Rotation, pose.Position))
	{
		pose.Position = transform.Translation();
		pose.Rotation = Quaternion::Identity;
		pose.Scale = Vector3::One;
	}
	pose.Rotation.Normalize();
	return pose;
}

Matrix CpuSkinnedMesh::ComposeLocalPose(const LocalBonePose& pose) const
{
	return Matrix::CreateScale(pose.Scale) *
		Matrix::CreateFromQuaternion(pose.Rotation) *
		Matrix::CreateTranslation(pose.Position);
}

CpuSkinnedMesh::LocalBonePose CpuSkinnedMesh::BlendLocalPose(
	const LocalBonePose& from,
	const LocalBonePose& to,
	float rate) const
{
	const float blendRate = std::clamp(rate, 0.0f, 1.0f);
	LocalBonePose result;
	result.Position = Vector3::Lerp(from.Position, to.Position, blendRate);
	result.Scale = Vector3::Lerp(from.Scale, to.Scale, blendRate);
	// SimpleMathはXMQuaternionSlerpを使用し、q/-qの最短経路を内部で選択する。
	result.Rotation = Quaternion::Slerp(from.Rotation, to.Rotation, blendRate);
	result.Rotation.Normalize();
	return result;
}

void CpuSkinnedMesh::SkinVertices(const std::vector<Matrix>* renderedBones)
{
	if (m_BaseVertices.size() != m_VertexWeights.size())
	{
		return;
	}

	const bool canBlend =
		m_IsBlending &&
		m_CrossFadeMethod == 0 &&
		m_PreviousPoseMatrices.size() == m_Bones.size() &&
		m_BlendDurationSeconds > 0.0f;
	const float blendRate = canBlend ? GetBlendRate() : 1.0f;
	if (!m_BaseBoundsInitialized && !m_BaseVertices.empty())
	{
		m_BaseBoundsMin = m_BaseBoundsMax = m_BaseVertices.front().position;
		for (const VERTEX_3D& vertex : m_BaseVertices)
		{
			m_BaseBoundsMin.x = (std::min)(m_BaseBoundsMin.x, vertex.position.x);
			m_BaseBoundsMin.y = (std::min)(m_BaseBoundsMin.y, vertex.position.y);
			m_BaseBoundsMin.z = (std::min)(m_BaseBoundsMin.z, vertex.position.z);
			m_BaseBoundsMax.x = (std::max)(m_BaseBoundsMax.x, vertex.position.x);
			m_BaseBoundsMax.y = (std::max)(m_BaseBoundsMax.y, vertex.position.y);
			m_BaseBoundsMax.z = (std::max)(m_BaseBoundsMax.z, vertex.position.z);
		}
		m_BaseBoundsInitialized = true;
	}
	Vector3 skinnedMin = Vector3::Zero;
	Vector3 skinnedMax = Vector3::Zero;
	bool poseFinite = true;

	for (size_t vertexIndex = 0; vertexIndex < m_BaseVertices.size(); ++vertexIndex)
	{
		const VERTEX_3D& baseVertex = m_BaseVertices[vertexIndex];
		const VertexWeight& vertexWeight = m_VertexWeights[vertexIndex];
		Vector3 skinnedPosition = Vector3::Zero;
		Vector3 skinnedNormal = Vector3::Zero;
		Vector3 previousPosition = Vector3::Zero;
		Vector3 previousNormal = Vector3::Zero;

		for (int i = 0; i < 4; ++i)
		{
			const float weight = vertexWeight.Weights[i];
			const int boneIndex = vertexWeight.BoneIndices[i];
			if (weight <= 0.0f || boneIndex < 0 || boneIndex >= static_cast<int>(m_Bones.size())) continue;

			const Matrix& boneMatrix = renderedBones ? (*renderedBones)[boneIndex] : m_Bones[boneIndex].FinalMatrix;
			skinnedPosition += Vector3::Transform(baseVertex.position, boneMatrix) * weight;
			skinnedNormal += Vector3::TransformNormal(baseVertex.normal, boneMatrix) * weight;

			if (canBlend)
			{
				const Matrix& previousMatrix = m_PreviousPoseMatrices[boneIndex];
				previousPosition += Vector3::Transform(baseVertex.position, previousMatrix) * weight;
				previousNormal += Vector3::TransformNormal(baseVertex.normal, previousMatrix) * weight;
			}
		}

		if (canBlend)
		{
			skinnedPosition = Vector3::Lerp(previousPosition, skinnedPosition, blendRate);
			skinnedNormal = Vector3::Lerp(previousNormal, skinnedNormal, blendRate);
		}

		if (skinnedNormal.LengthSquared() > 0.0001f)
		{
			skinnedNormal.Normalize();
		}
		else
		{
			skinnedNormal = baseVertex.normal;
		}

		m_SkinnedVertices[vertexIndex] = baseVertex;
		m_SkinnedVertices[vertexIndex].position = skinnedPosition;
		m_SkinnedVertices[vertexIndex].normal = skinnedNormal;
		if (vertexIndex == 0) skinnedMin = skinnedMax = skinnedPosition;
		poseFinite = poseFinite && std::isfinite(skinnedPosition.x) && std::isfinite(skinnedPosition.y) && std::isfinite(skinnedPosition.z);
		skinnedMin.x = (std::min)(skinnedMin.x, skinnedPosition.x);
		skinnedMin.y = (std::min)(skinnedMin.y, skinnedPosition.y);
		skinnedMin.z = (std::min)(skinnedMin.z, skinnedPosition.z);
		skinnedMax.x = (std::max)(skinnedMax.x, skinnedPosition.x);
		skinnedMax.y = (std::max)(skinnedMax.y, skinnedPosition.y);
		skinnedMax.z = (std::max)(skinnedMax.z, skinnedPosition.z);
	}

	m_LastUsedBasePoseFallback = false;
	const Vector3 baseSize = m_BaseBoundsMax - m_BaseBoundsMin;
	const Vector3 skinnedSize = skinnedMax - skinnedMin;
	m_LastBaseDiagonal = (std::max)(baseSize.Length(), 0.0001f);
	m_LastSkinnedDiagonal = skinnedSize.Length();
	m_LastCenterMove = ((skinnedMin + skinnedMax) * 0.5f - (m_BaseBoundsMin + m_BaseBoundsMax) * 0.5f).Length();
	m_LastSkinnedMinimumY = skinnedMin.y;
	m_LastPoseDrawable = poseFinite && m_LastSkinnedDiagonal >= m_LastBaseDiagonal * 0.1f &&
		m_LastSkinnedDiagonal <= m_LastBaseDiagonal * 10.0f && m_LastCenterMove <= m_LastBaseDiagonal * 4.0f;
	if (!m_LastPoseDrawable)
	{
		// ボーン行列やFBX軸の相性で一時的に頂点が壊れた場合でも、
		// 画面からプレイヤーが消えるよりは元姿勢を表示した方が調整しやすい。
		m_SkinnedVertices = m_BaseVertices;
		m_LastUsedBasePoseFallback = true;
	}
}

bool CpuSkinnedMesh::IsSkinnedPoseDrawable()
{
	if (m_SkinnedVertices.empty())
	{
		m_LastBaseDiagonal = 0.0f;
		m_LastSkinnedDiagonal = 0.0f;
		m_LastCenterMove = 0.0f;
		m_LastSkinnedMinimumY = 0.0f;
		return false;
	}

	auto collectBounds = [](const std::vector<VERTEX_3D>& vertices, Vector3& minPosition, Vector3& maxPosition)
		{
			minPosition = vertices.front().position;
			maxPosition = vertices.front().position;
			for (const VERTEX_3D& vertex : vertices)
			{
				const Vector3& position = vertex.position;
				minPosition.x = (std::min)(minPosition.x, position.x);
				minPosition.y = (std::min)(minPosition.y, position.y);
				minPosition.z = (std::min)(minPosition.z, position.z);
				maxPosition.x = (std::max)(maxPosition.x, position.x);
				maxPosition.y = (std::max)(maxPosition.y, position.y);
				maxPosition.z = (std::max)(maxPosition.z, position.z);
			}
		};

	for (const VERTEX_3D& vertex : m_SkinnedVertices)
	{
		const Vector3& position = vertex.position;
		if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
		{
			m_LastBaseDiagonal = 0.0f;
			m_LastSkinnedDiagonal = 0.0f;
			m_LastCenterMove = 0.0f;
			m_LastSkinnedMinimumY = 0.0f;
			return false;
		}
	}

	Vector3 baseMin;
	Vector3 baseMax;
	Vector3 skinnedMin;
	Vector3 skinnedMax;
	collectBounds(m_BaseVertices, baseMin, baseMax);
	collectBounds(m_SkinnedVertices, skinnedMin, skinnedMax);

	const Vector3 baseSize = baseMax - baseMin;
	const Vector3 skinnedSize = skinnedMax - skinnedMin;
	const float baseDiagonal = (std::max)(baseSize.Length(), 0.0001f);
	const float skinnedDiagonal = skinnedSize.Length();
	const Vector3 baseCenter = (baseMin + baseMax) * 0.5f;
	const Vector3 skinnedCenter = (skinnedMin + skinnedMax) * 0.5f;
	const float centerMove = (skinnedCenter - baseCenter).Length();
	m_LastBaseDiagonal = baseDiagonal;
	m_LastSkinnedDiagonal = skinnedDiagonal;
	m_LastCenterMove = centerMove;
	m_LastSkinnedMinimumY = skinnedMin.y;

	const bool sizeIsNatural =
		skinnedDiagonal >= baseDiagonal * 0.1f &&
		skinnedDiagonal <= baseDiagonal * 10.0f;
	const bool centerIsNatural = centerMove <= baseDiagonal * 4.0f;

	// 極端に小さい場合は全頂点が潰れている、極端に大きい場合は画面外へ飛んでいる可能性が高い。
	return sizeIsNatural && centerIsNatural;
}

void CpuSkinnedMesh::StartBlend(float blendSeconds)
{
    m_RunStepArcPlanned=false;m_RunStepArcEnabled=false;
	m_BlendIncomingOffsets.clear();
	m_BlendQuintic.clear();
	m_CaptureBlendQuintic=false;
	m_TransitionCutOffsets.clear();
	m_TransitionSourceEnd = -1.0f;
	const bool hasCurrentPose = !m_CurrentClipName.empty() && !m_Bones.empty();
	if (!hasCurrentPose || blendSeconds <= 0.0f)
	{
		m_IsBlending = false;
		m_PreviousPoseMatrices.clear();
		m_BlendSourceLocalPose.clear();
		m_BlendDurationSeconds = 0.0f;
		m_BlendElapsedSeconds = 0.0f;
		return;
	}

	if (m_CrossFadeMethod == 0)
	{
		m_PreviousPoseMatrices.resize(m_Bones.size());
		for (size_t boneIndex = 0; boneIndex < m_Bones.size(); ++boneIndex)
		{
			m_PreviousPoseMatrices[boneIndex] = m_Bones[boneIndex].FinalMatrix;
		}
		m_BlendSourceLocalPose.clear();
	}
	else if (m_CurrentLocalPose.size() == m_Nodes.size())
	{
		// Four-direction locomotion renders a second, combined pose. Capture that
		// actual displayed pose when an attack interrupts the gait blend.
		m_BlendSourceLocalPose = m_WalkAttackContact.Active && m_LocomotionBlendApplied &&
			m_LocomotionDisplayedLocalPose.size()==m_Nodes.size() ?
			m_LocomotionDisplayedLocalPose : m_CurrentLocalPose;
        m_BlendPreviousLocalPose=m_PreviousLocalPose;m_BlendSourceDeltaSec=m_LastPoseDeltaSec;
        m_BlendOlderLocalPose=m_OlderLocalPose;m_BlendOlderDeltaSec=m_OlderPoseDeltaSec;
        m_BlendRotationPath.assign(m_Nodes.size(),AnimationDeadBlend::RotationPath{});
        m_NextBlendRotationPath=m_BlendRotationPath;
		m_PreviousPoseMatrices.clear();
	}
	else
	{
		// 初回評価前などSnapshotが無い場合は、不完全なPoseを混ぜず即時切替する。
		m_IsBlending = false;
		m_PreviousPoseMatrices.clear();
		m_BlendSourceLocalPose.clear();
		m_BlendDurationSeconds = 0.0f;
		m_BlendElapsedSeconds = 0.0f;
		return;
	}

	m_BlendDurationSeconds = blendSeconds;
	m_BlendElapsedSeconds = 0.0f;
	m_IsBlending = true;
}

void CpuSkinnedMesh::CaptureTransitionSourceCut(float normalized)
{
	if (!m_IsBlending || m_CrossFadeMethod == 0) return;
	const auto found = m_Clips.find(m_CurrentClipName);
	if (found == m_Clips.end() || found->second.DurationTicks <= 0.0) return;
	const auto& clip = found->second;
	const auto edit = m_PoseEdits.find(clip.Name);
	const bool hasEdit = m_PoseEditsEnabled && edit != m_PoseEdits.end();
	m_TransitionSourceEnd = std::clamp(normalized, 0.0f, 1.0f);
	m_TransitionCutOffsets.reserve(m_Nodes.size());
	for (const auto& node : m_Nodes)
	{
		const auto channel = clip.ChannelIndexMap.find(node.Name);
		const auto sample = [&](float phase) {
			const Matrix local = channel == clip.ChannelIndexMap.end() ? node.LocalTransform :
				BuildChannelTransform(clip.Channels[channel->second], phase * clip.DurationTicks, node.LocalTransform);
			auto pose = DecomposeLocalPose(local);
			if (hasEdit)
			{
				const auto track = edit->second.Tracks.find(node.Name);
				if (track != edit->second.Tracks.end())
				{
					const auto offset = PlayerPoseAnimation::Evaluate(track->second, phase);
					pose.Position += offset.Position;
					pose.Rotation = Quaternion::CreateFromRotationMatrix(
						Matrix::CreateFromQuaternion(offset.Rotation) * Matrix::CreateFromQuaternion(pose.Rotation));
				}
			}
			return AnimationDeadBlend::Pose{pose.Position, pose.Scale, pose.Rotation};
		};
		// Apply the authored change to the live blend rather than replacing its
		// starting pose, which can already contain grounding and other offsets.
		m_TransitionCutOffsets.push_back(AnimationDeadBlend::IncomingOffset::Between(
			sample(m_TransitionSourceEnd), sample(m_VisualNormalizedTime)));
	}
}

void CpuSkinnedMesh::CreateBuffers()
{
	m_VertexBuffer.Create(m_SkinnedVertices);
	m_IndexBuffer.Create(m_Indices);
	if (!m_WeaponlessIndices.empty()) m_WeaponlessIndexBuffer.Create(m_WeaponlessIndices);
	m_BufferCreated = true;
}

void CpuSkinnedMesh::PrepareStageMesh(bool enemy, bool mainMotions)
{
    PrepareStageMesh(enemy, PlayerModelAssets::CoreProfile{mainMotions, false, false});
}

void CpuSkinnedMesh::PrepareStageMesh(bool enemy, const PlayerModelAssets::CoreProfile& profile)
{
    auto mesh=std::make_unique<CpuSkinnedMesh>();
    auto importer=StageResourceCache::Model("assets/model/PlayerAnimated/Model/Character.fbx");
    const auto* scene=importer->GetScene();
    mesh->m_GlobalInverseTransform=mesh->ConvertMatrix(scene->mRootNode->mTransformation).Invert();
    mesh->m_RootNodeIndex=mesh->CopyNodeHierarchy(scene->mRootNode);
    mesh->LoadMeshes(scene);
    mesh->NormalizeWeights();
    mesh->BuildWeaponlessDrawRanges();
    if(mesh->m_BaseVertices.empty() || mesh->m_Indices.empty()) throw std::runtime_error("Empty prepared character");
    mesh->m_SkinnedVertices=mesh->m_BaseVertices;
    mesh->BloodSurface();
    if(scene->HasAnimations()) mesh->CopyAnimationClip(scene,"Idle",true,true);
    for (int i = 0; i < PlayerModelAssets::BaseClipCount; ++i) {
        const char* clip = PlayerModelAssets::Clips[i];
        if (enemy && !EnemyAnimationAssets::HasClip(clip)) continue;
        const std::string file = PlayerModelAssets::SelectCoreClipFile(0, clip, profile.MainSet, profile.Historical, profile.Inherited);
        if(!mesh->AddAnimationClip(clip,file,true,true,enemy)) throw std::runtime_error("Invalid animation: "+file);
        mesh->m_PreparedClips[clip]=file;
    }
    if(!enemy)
        for(const char* clip:MainPlayerMotionPaths::Extras)
        {
            if(!profile.MainSet && !MainPlayerMotionPaths::DefenseClip(clip) && !MainPlayerMotionPaths::ContactClip(clip))continue;
            auto file=MainPlayerMotionPaths::File(clip);
            if(MainPlayerMotionPaths::ContactClip(clip) && std::filesystem::exists(MainPlayerMotionPaths::ContactFile(clip)))file=MainPlayerMotionPaths::ContactFile(clip);
            if(std::filesystem::exists(file) && mesh->AddAnimationClip(clip,file,true,true))mesh->m_PreparedClips[clip]=file;
        }
    if(!enemy)for(const char* clip:{"AttackDeflected02","AttackDeflected03"}){
        const auto file=MainPlayerMotionPaths::ContactFile(clip);
        if(std::filesystem::exists(file) && mesh->AddAnimationClip(clip,file,true,true))mesh->m_PreparedClips[clip]=file;
    }
    g_PreparedAnimated[enemy].push_back(std::move(mesh));
}
void CpuSkinnedMesh::ClearPreparedMeshes()
{
    for (auto& prepared : g_PreparedAnimated) prepared.clear();
}
