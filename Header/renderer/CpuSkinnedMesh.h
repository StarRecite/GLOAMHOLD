#pragma once

#include "IndexBuffer.h"
#include "Material.h"
#include "Renderer.h"
#include "Shader.h"
#include "Texture.h"
#include "VertexBuffer.h"
#include "PlayerPoseAnimation.h"
#include "LocomotionBlendSpace.h"
#include "BodyBloodSurface.h"

#include <SimpleMath.h>
#include "AnimationDeadBlend.h"
#include "AnimationTransition.h"
#include "MotionConnection.h"
#include <assimp/scene.h>

#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include <functional>
#include <array>
#include <cmath>

namespace PlayerModelAssets { struct CoreProfile; }

// CPU側でボーンアニメーションを計算して、既存のVERTEX_3Dへ焼き込んで描画するクラス。
// 既存シェーダーを大きく変更せず、まず「モーションが目で見える状態」を作るための入口。
class CpuSkinnedMesh
{
#if defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
#if defined(_DEBUG)
    friend struct WeaponSlowReview;
    friend struct ChargeDrawbackRestoreChecks;
#endif
public:
	// モデル本体を読み込む。ここでボーン、頂点ウェイト、マテリアル、テクスチャもまとめて準備する。
	static void PrepareStageMesh(bool enemy, bool mainMotions = false);
	static void PrepareStageMesh(bool enemy, const PlayerModelAssets::CoreProfile& profile);
    static void ClearPreparedMeshes();
    bool Load(const std::string& filename, const std::string& textureDirectory, bool grounded = false);

	// FBX内のアニメーションを1本のクリップとして追加する。
	// モデル本体と別FBXのモーションを後から差し替えやすくするため、読み込みを分けている。
	bool AddAnimationClip(
		const std::string& clipName,
		const std::string& filename,
		bool alreadyRetargeted = false,
		bool lockHorizontalRootMotion = false,
		bool lockVerticalRootMotion = false,
		std::span<const char* const> requiredBones = {});

	// 現在再生するクリップを切り替える。同じ名前を指定した時は再スタートしない。
	// blendSecondsには、直前姿勢から新しい姿勢へ混ぜる時間を渡す。
	void Play(
		const std::string& clipName,
		bool loop,
		float speed,
		bool restart = false,
		float blendSeconds = 0.0f,
		float startNormalizedTime = 0.0f,
		float outgoingCut = -1.0f,
		float visualPhaseOffset = 0.0f);
	float GetVisualNormalizedTime() const { return m_VisualNormalizedTime; }
	float GetActiveTransitionSourceEnd() const { return m_TransitionSourceEnd; }
    const LocomotionBlendSpace::Weights& SetLocomotionBlendSpace(const LocomotionBlendSpace::Request& request);
    void ClearLocomotionBlendSpace();
    const LocomotionBlendSpace::Weights& GetLocomotionBlendSpaceWeights() const { return m_LocomotionBlendWeights; }
    bool IsLocomotionBlendSpaceApplied() const { return m_LocomotionBlendApplied; }

	// 再生時間を進め、現在姿勢で頂点バッファを更新する。
	// skinningMatrixModeはFBXごとのボーン行列の掛け順をDebug中に切り替えるための値。
	void Update(float deltaTime, int skinningMatrixMode = 0,bool contactsOnly=false);
	// 0=スキニング後頂点、1=Local Pose、2=速度を減衰外挿するLocal。
	// Playより前に設定し、遷移開始時のSnapshot方式を確定する。
	void SetCrossFadeMethod(int method) { m_CrossFadeMethod = std::clamp(method, 0, AnimationTransition::WalkAttackQuintic); }
	void SetTransitionPhaseDynamics(float velocity,float acceleration)
	{m_TransitionPhaseVelocity=std::isfinite(velocity)?velocity:0.f;
	 m_TransitionPhaseAcceleration=std::isfinite(acceleration)?acceleration:0.f;}
	void ResetTransitionHistory(){m_PreviousLocalPose.clear();m_OlderLocalPose.clear();m_LastPoseDeltaSec=m_OlderPoseDeltaSec=0;m_TerrainAnchorClip.clear();m_TerrainAnchorValid[0]=m_TerrainAnchorValid[1]=false;m_WalkAttackContact.Active=false;m_WalkAttackOverrideCount=0;}

	// ワールド行列やカメラ行列は外側で設定済みとして、サブセット単位で描画する。
	void Draw(ModelPbrTarget armorTarget);
    // Draw the body indices with a caller-supplied snapshot vertex buffer and shader.
    bool DrawMotionBlurBody();

    // Per-instance marks, anchored to final draw triangles (including pose edits,
    // IK, CrossFade and fallback). No second skinning pass is performed.
    BodyBlood::Surface& BloodSurface();
    const std::vector<VERTEX_3D>& GetDrawVertices() const { return m_SkinnedVertices; }
    void SetCompactOffHand(bool enabled) { m_CompactOffHand=enabled; }
    void SetCompactWallAttack(bool enabled) {
        if(enabled!=m_CompactWallAttack)m_Attack1ReferencesReady=false;
        m_CompactWallAttack=enabled;
    }
    bool IsCompactWallAttack() const { return m_CompactWallAttack; }
    void ResetBlood() { m_BodyBlood.ClearMarks(); }
    int GetBodyBloodCount() const { return m_BodyBlood.Count(); }
    void UpdateBodyBlood(float dt) { m_BodyBlood.Update(dt); }
    const BodyBlood::Surface& GetBodyBlood() const { return m_BodyBlood; }

	// 所有しているGPU/CPUリソースを解放する。
	void Uninit();

	// デバッグ表示用。アニメーションメッシュとして有効に使えるかを返す。
	bool IsLoaded() const { return m_Loaded; }

	// デバッグ表示用。現在再生しているクリップ名を返す。
	const char* GetCurrentClipName() const { return m_CurrentClipName.c_str(); }

	// デバッグ表示用。現在クリップの再生秒数を返す。
	float GetCurrentTimeSeconds() const;

	// デバッグ表示用。現在クリップ全体の長さを秒数で返す。
	float GetCurrentDurationSeconds() const;
	float GetClipDurationSeconds(const std::string& clipName) const;
    // The authored Hips translation removed from the displayed pose by the
    // horizontal lock. Returns a model-space difference within one cycle.
    DirectX::SimpleMath::Vector3 GetClipRootDisplacement(
        const std::string& clipName, float fromNormalized, float toNormalized) const;
    AnimationTimeMap::Map GetClipTimeMap(const std::string& clipName) const;
    AnimationTimeMap::Map GetClipCutMap(const std::string& clipName) const;
    const AnimationTimeMap::Map* GetGameplaySpeedMap(const std::string& clipName) const;
    void SetUsePlaybackKeys(bool enabled) { m_UsePlaybackKeys = enabled; }
    const PlayerPoseAnimation::Clip* GetPoseEdit(const std::string& name) const
    {auto it=m_PoseEdits.find(name);return it==m_PoseEdits.end()?nullptr:&it->second;}
    void BlendFromCurrentPose(float seconds){m_PreviousClipName=m_CurrentClipName;StartBlend(seconds);}
    float GetEditedClipDurationSeconds(const std::string& clipName) const;
    // Select a gait entry by both ankles/knees, without changing clocks/pose.
    float FindClosestLocomotionPhase(const std::string& clipName,float seedNormalizedTime=-1.f) const;
    // Explicit edited-clock sampling; the legacy API retains SOURCE semantics.
    void SetEditedNormalizedTime(float normalizedTime);
    const std::string& GetClipSourcePath(const std::string& clipName) const
    { static const std::string empty;auto it=m_ClipSourcePaths.find(clipName);return it==m_ClipSourcePaths.end()?empty:it->second; }
    bool ClipHasBakedWeaponPose(const std::string& clipName) const
    {auto it=m_Clips.find(clipName);return it!=m_Clips.end() && it->second.BakedWeaponPose;}
    bool ClipHasBakedAttackPose(const std::string& clipName) const
    {auto it=m_Clips.find(clipName);return it!=m_Clips.end() && it->second.BakedAttackPose;}
    bool DiscardUnusedAnimationClip(const std::string& clipName);

	// ゲーム側タイムラインへFBX姿勢を厳密に同期するため、現在クリップの再生位置を直接設定する。
	void SetCurrentNormalizedTime(float normalizedTime);

	// 現在の最終再生倍率。Walk / Runの実速度同期結果をDebugで確認する。
	float GetPlaybackRate() const { return m_CurrentSpeed; }

	// デバッグ表示用。アニメーション遷移の混ざり具合を0.0～1.0で返す。
	float GetBlendRate() const;
	float GetBlendDurationSeconds() const { return m_BlendDurationSeconds; }
	const char* GetPreviousClipName() const { return m_PreviousClipName.c_str(); }
	int GetCrossFadeMethod() const { return m_CrossFadeMethod; }
	const char* GetCrossFadeMethodName() const;

	// デバッグ表示用。最後に作ったスキニング姿勢が描画に使えたかを返す。
	bool IsLastPoseDrawable() const { return m_LastPoseDrawable; }

	// デバッグ表示用。姿勢が壊れた時に元姿勢へ戻したかを返す。
	bool DidUseBasePoseFallback() const { return m_LastUsedBasePoseFallback; }

	// デバッグ表示用。モデル元姿勢の大きさを返す。
	float GetLastBaseDiagonal() const { return m_LastBaseDiagonal; }

	// デバッグ表示用。スキニング後姿勢の大きさを返す。
	float GetLastSkinnedDiagonal() const { return m_LastSkinnedDiagonal; }

	// デバッグ表示用。元姿勢中心からスキニング後中心がどれだけ動いたかを返す。
	float GetLastCenterMove() const { return m_LastCenterMove; }
	float GetLastSkinnedMinimumY() const { return m_LastSkinnedMinimumY; }

	// デバッグ表示用。現在使っているボーン行列モードを返す。
	int GetSkinningMatrixMode() const { return m_SkinningMatrixMode; }

	// デバッグ表示用。現在クリップが持つチャンネル数を返す。
	size_t GetCurrentClipChannelCount() const;

	// 指定名のクリップが既に読み込まれているか返す。
	// モデル本体に骨格専用Idleがある場合、別FBXで上書きしないために使う。
	bool HasAnimationClip(const std::string& clipName) const { return m_Clips.find(clipName) != m_Clips.end(); }

	// デバッグ表示用。現在クリップのうちモデル階層と名前が一致したチャンネル数を返す。
	size_t GetCurrentClipMatchedChannelCount() const;

	// デバッグ表示用。モデルが持っているボーン数を返す。
	size_t GetBoneCount() const { return m_Bones.size(); }
	size_t GetVertexCount() const { return m_BaseVertices.size(); }
	size_t GetIndexCount() const { return m_Indices.size(); }
	size_t GetSubsetCount() const { return m_Subsets.size(); }
	// Visibility filters only draw ranges; the skeleton, skinning and hit sockets remain intact.
	void SetEmbeddedWeaponVisible(bool visible) { m_EmbeddedWeaponVisible = visible; }
	bool IsEmbeddedWeaponVisible() const { return m_EmbeddedWeaponVisible; }
	size_t GetEmbeddedWeaponTriangleCount() const { return m_EmbeddedWeaponTriangleCount; }
	size_t GetEmbeddedWeaponVertexCount() const { return m_EmbeddedWeaponVertexCount; }
	size_t GetVisibleDrawRangeCount() const
	{
		return !m_EmbeddedWeaponVisible && m_EmbeddedWeaponTriangleCount > 0 ?
			m_WeaponlessSubsets.size() : m_Subsets.size();
	}
	size_t GetMaterialCount() const { return m_Materials.size(); }
	size_t GetTextureCount() const { return m_Textures.size(); }

	// デバッグ表示用。評価後のRoot Bone（Hips）をモデルローカル座標で返す。
	DirectX::SimpleMath::Vector3 GetRootBoneModelPosition() const { return m_LastRootBoneModelPosition; }
	const char* GetRootBoneName() const { return m_DebugRootBoneName.c_str(); }
	// Gameplay socket, including ordinary action/locomotion blends.
	bool GetBoneModelTransform(const std::string& name, DirectX::SimpleMath::Matrix& result) const;
    // The opt-in Blend Space affects rendering only, including weapon attachments.
    bool GetRenderedBoneModelTransform(const std::string& name, DirectX::SimpleMath::Matrix& result) const;
	// Explicit per-instance weapon layer; only right finger rotations, never wrist/arm.
	void SetRightHandWeaponGrip(bool enabled);
	size_t GetWeaponGripBoneCount() const { return m_WeaponFingerRotations.size(); }
	void SetWeaponCarryPoseEnabled(bool enabled) { m_WeaponCarryPoseEnabled = enabled; }
    void SetWeaponImpactOffset(const DirectX::SimpleMath::Vector3& modelOffset){m_WeaponImpactOffset=modelOffset;}
    float GetWeaponImpactSolveError()const{return m_WeaponImpactError;}
    // Apply authored recoil deltas to the actual interrupted pose, not a
    // fixed source keyframe. Workshop playback remains ordinary absolute FK.
    bool CaptureContactRecoilReference(const std::string& clip);
    const std::string& GetContactRecoilReferenceClip()const{return m_ContactRecoilClip;}
    // Main-player displayed-pose history; never rewinds gameplay or source assets.
    void RecordContactReversePose(float deltaTime);
    bool BeginContactReverseRecoil(const std::string& clip);
    void SampleContactReverseRecoil(float elapsed,float reverseSec,float lookbackSec);
    bool IsContactReverseRecoilActive()const{return m_ContactReverseActive;}
    const std::string& GetContactReverseSourceClip()const{return m_ContactReverseSource;}
    float GetContactReverseSourceNormalizedTime()const{return m_ContactReverseNormalized;}
    struct FootGroundContext {
        bool TerrainEnabled=false;
        bool RecoveryTerrainOnly=false;
        bool PreserveAuthoredKneePlane=false;
        bool Enabled=false;
        bool HitTransitionEnabled=false;
        bool GuardEntryTransitionEnabled=false;
        bool LocomotionEntryTransitionEnabled=false;
        bool DodgeEntryTransitionEnabled=false;
        bool JumpLandingTransitionEnabled=false;
        bool DirectionalGait=false;
        bool BlendSpaceSupport=false;
        float GaitTurn=0.0f;
        std::array<float, 2> GaitContacts{};
        bool PlantEnabled=false;
        float PlantStrength=.85f,PlantMaxDistance=.45f;
        float PlantTimeSec=0;
        DirectX::SimpleMath::Matrix ModelToWorld=DirectX::SimpleMath::Matrix::Identity;
        float Strength=.65f,MaxCorrection=.30f,ActivationHeight=.25f;
        std::function<bool(const DirectX::SimpleMath::Vector3&,DirectX::SimpleMath::Vector3&,DirectX::SimpleMath::Vector3&)> Probe;
        std::function<DirectX::SimpleMath::Vector3(const DirectX::SimpleMath::Vector3&)> ConstrainFoot;
    };
    void SetFootGroundContext(const FootGroundContext& context){m_FootGround=context;}
    // Capture the displayed Walk stance before Play switches to Attack01.
    bool BeginWalkAttackContact(const DirectX::SimpleMath::Matrix& modelToWorld,
        float sourcePhase,float leftContactPhase,float rightContactPhase,float startupSeconds,
        int supportOverride=-1,float stepLift=.12f,
        const std::function<bool(const DirectX::SimpleMath::Vector3&,
            DirectX::SimpleMath::Vector3&,DirectX::SimpleMath::Vector3&)>& groundProbe={});
    void SetWalkAttackContactWorld(const DirectX::SimpleMath::Matrix& modelToWorld)
    {
        if(!m_WalkAttackContact.Active)return;
        if(DirectX::SimpleMath::Vector3::DistanceSquared(m_WalkAttackContact.ModelToWorld.Translation(),
            modelToWorld.Translation())>2.25f){m_WalkAttackContact.Active=false;return;}
        m_WalkAttackContact.ModelToWorld=modelToWorld;
    }
    void CancelWalkAttackContact(){m_WalkAttackContact.Active=false;}
    int GetWalkAttackSupport()const{return m_WalkAttackContact.Active?m_WalkAttackContact.Support:-1;}
    bool IsWalkAttackContactAdjusted(int side)const
    {return m_WalkAttackContact.Active&&side>=0&&side<2&&m_WalkAttackContact.Adjusted[side];}
    // Captures the final displayed pose before a grounded one-shot exits.
    // The layer changes bones only; actor movement and collision stay outside.
    bool BeginMotionConnection(const DirectX::SimpleMath::Matrix& world,
        const MotionConnection::Entry& entry,float sourceSeconds);
    void SetMotionConnectionWorld(const DirectX::SimpleMath::Matrix& world);
    void CancelMotionConnection(){m_MotionContact.Active=false;}
    bool IsMotionConnectionActive()const{return m_MotionContact.Active;}
    int GetMotionConnectionSupport()const{return m_MotionContact.Active?m_MotionContact.Support:-1;}
    bool GetMotionConnectionAnchor(int side,DirectX::SimpleMath::Vector3& point)const;
    bool GetMotionConnectionCurrentContact(int side,DirectX::SimpleMath::Vector3& point);
    bool GetMotionConnectionLanding(DirectX::SimpleMath::Vector3& point)const;
    // A stoppable, displayed-pose foot placement layer. It never owns gameplay state.
    bool BeginLocomotionStop(const DirectX::SimpleMath::Matrix& world, bool preserveUpperBlend = false,
        float idlePhase = 0.0f);
    void CancelLocomotionStop();
    bool IsLocomotionStopActive()const{return m_StopActive;}
    float GetLocomotionStopTime()const{return m_StopElapsed;}
    bool IsLocomotionStopSupporting(int side)const{return side>=0 && side<2 && m_StopSupporting[side];}
    float GetLocomotionStopSolveError(int side)const{return side>=0 && side<2?m_StopError[side]:0;}
    float GetFootMinimumWorldHeight(int side,const DirectX::SimpleMath::Matrix& world,float* terrainGap=nullptr);
    bool GetFootSoleModelPoint(int side,const DirectX::SimpleMath::Vector3& modelUp,DirectX::SimpleMath::Vector3& point);
    float GetFootGroundSolveError(int side)const{return side>=0 && side<2?m_FootGroundError[side]:0;}
    bool IsFootGroundAdjusted(int side)const{return side>=0 && side<2 && m_FootGroundAdjusted[side];}
    bool IsFootPlantAdjusted(int side)const{return side>=0 && side<2 && m_FootPlantAdjusted[side];}
    bool IsDirectionalFootPlantAdjusted(int side) const;
    bool GetDirectionalFootPlant(int side, DirectX::SimpleMath::Vector3& rawAnkle,
        DirectX::SimpleMath::Vector3& anchor) const;
    void SetNeutralPreview(bool enabled){m_NeutralPreview=enabled;}
	bool IsWeaponCarryPoseEnabled() const { return m_WeaponCarryPoseEnabled; }

	// Animation editor and gameplay share the same pose evaluation path.
	size_t GetNodeCount() const { return m_Nodes.size(); }
	const std::string& GetNodeName(int index) const { return m_Nodes.at(index).Name; }
	int GetNodeParent(int index) const { return m_Nodes.at(index).Parent; }
	DirectX::SimpleMath::Vector3 GetNodeModelPosition(int index) const;
	bool GetNodeModelTransform(int index, DirectX::SimpleMath::Matrix& result) const;
	std::string GetSkeletonSignature() const;
	bool SetPoseEdit(const PlayerPoseAnimation::Clip& clip);
    // Pose-only evaluation for cached frame points; no skinning/upload or clock advance.
    void SampleWorkshopPose(float editedNormalizedTime,int skinningMatrixMode=0);
    bool GetEmbeddedSwordGeometry(std::string& node,DirectX::SimpleMath::Vector3& grip,DirectX::SimpleMath::Vector3& tip) const;
    bool ReadSwordArmChain(const SwordTrajectory::Segment& path,SwordTrajectory::Chain& chain) const;
    const std::vector<SwordTrajectory::Result>& GetSwordPathResults() const { return m_SwordPathResults; }
	void LoadPlayerPoseEdits(int model,bool mainMotionProfile=false,bool workshop=false);
	void SetPoseEditsEnabled(bool enabled) { if (enabled != m_PoseEditsEnabled) m_Attack1ReferencesReady=false; m_PoseEditsEnabled = enabled; }
	// Transient, rotation-only layer; applied to fresh local poses before CrossFade.
	// Model-space directions come from the player's model-axis correction, not world yaw.
	void SetChargeDrawback(float amount, const DirectX::SimpleMath::Vector3& back,
		const DirectX::SimpleMath::Vector3& down,float torsoTwistDegrees=0);
	DirectX::SimpleMath::Vector3 GetChargeHandDisplacement() const { return m_ChargeHandDisplacement; }
	// Attack01-only footstep and torso profile, evaluated before the existing arm layer.
	struct Attack1BodyPose
	{
		bool Enabled = false;
		int Phase = 0; // 0: raise/hold, 1: swing, 2: recovery
		float Raise = 0, Swing = 0, Recovery = 0;
		float ChestDegrees = 0, HipDegrees = 0;
		float StepStart = 0, StepPlant = 0.60f;
		float StepLead = 0, StepLift = 0, HipShift = 0, Travel = 0, TravelRatio = 1;
		bool SupportTransfer = false;
		float PelvisHeight = 0, LeftSupportEnd = 0.28f, ActualTravel = 0, HipSideShift = 0;
		float LandingForward = 0;
		DirectX::SimpleMath::Vector3 AnchorForward = -DirectX::SimpleMath::Vector3::UnitZ;
		DirectX::SimpleMath::Matrix AnchorToModel = DirectX::SimpleMath::Matrix::Identity;
		DirectX::SimpleMath::Vector3 Forward = -DirectX::SimpleMath::Vector3::UnitZ;
		DirectX::SimpleMath::Vector3 Up = DirectX::SimpleMath::Vector3::UnitY;
		bool SolveFootPlacement = true;
	};
	void SetAttack1BodyPose(const Attack1BodyPose& pose) { m_Attack1Body = pose; }
	float GetAttack1FootSolveError() const { return m_Attack1FootError; }
	float GetAttack1StrideModelUnits() const { return m_AttackStrideModelUnits; }
	const DirectX::SimpleMath::Vector3& GetAttack1Contact(int side) const { return m_AttackContacts[side]; }
	bool IsAttack1Supporting(int side) const { return m_Attack1Body.Enabled && m_AttackSupporting[side]; }

private:
    std::unordered_map<std::string,std::string> m_PreparedClips;
	struct VertexWeight
	{
		int BoneIndices[4] = { 0, 0, 0, 0 };
		float Weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	};

	struct BoneInfo
	{
		std::string Name;
		DirectX::SimpleMath::Matrix OffsetMatrix = DirectX::SimpleMath::Matrix::Identity;
		DirectX::SimpleMath::Matrix FinalMatrix = DirectX::SimpleMath::Matrix::Identity;
	};

	struct NodeInfo
	{
		std::string Name;
		int Parent = -1;
		DirectX::SimpleMath::Matrix LocalTransform = DirectX::SimpleMath::Matrix::Identity;
		std::vector<int> Children;
	};

	struct VectorKey
	{
		double Time = 0.0;
		DirectX::SimpleMath::Vector3 Value = DirectX::SimpleMath::Vector3::Zero;
	};

	struct QuaternionKey
	{
		double Time = 0.0;
		DirectX::SimpleMath::Quaternion Value = DirectX::SimpleMath::Quaternion::Identity;
	};

	struct AnimationChannel
	{
		std::string NodeName;
		DirectX::SimpleMath::Vector3 TargetBindPosition = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Quaternion TargetBindRotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 TargetBindScale = DirectX::SimpleMath::Vector3::One;
		DirectX::SimpleMath::Vector3 SourceNodePosition = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Quaternion SourceNodeRotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 SourceNodeScale = DirectX::SimpleMath::Vector3::One;
		bool IsHips = false;
		// モーションFBX側の基準ローカル姿勢。
		// 別体型の絶対姿勢をモデルへ上書きせず、ここからの差分だけを適用するため保持する。
		DirectX::SimpleMath::Matrix SourceBindLocalTransform = DirectX::SimpleMath::Matrix::Identity;
		bool HasSourceBindLocalTransform = false;
		// BlenderなどでCharacter骨格へ焼き直し済みなら、差分化せずキーをそのまま使う。
		bool UseAbsoluteKeys = false;
		// Player Transformを水平移動の正とするクリップでは、HipsのX/Z Root Motionを固定する。
		bool LockHorizontalRootMotion = false;
		bool LockVerticalRootMotion = false;
		std::vector<VectorKey> PositionKeys;
		std::vector<QuaternionKey> RotationKeys;
		std::vector<VectorKey> ScalingKeys;
	};

	struct AnimationClip
	{
		std::string Name;
		bool BakedWeaponPose=false;
        bool BakedAttackPose=false;
		double DurationTicks = 0.0;
		double TicksPerSecond = 30.0;
		size_t MatchedChannelCount = 0;
		std::vector<AnimationChannel> Channels;
		std::unordered_map<std::string, size_t> ChannelIndexMap;
	};

	struct LocalBonePose
	{
		DirectX::SimpleMath::Vector3 Position = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Quaternion Rotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 Scale = DirectX::SimpleMath::Vector3::One;
	};
    bool m_PoseOnlySample=false,m_SamplingSwordBase=false;
    std::unordered_map<int,DirectX::SimpleMath::Quaternion> m_SwordRotations;
    std::vector<SwordTrajectory::Result> m_SwordPathResults;
    void PrepareSwordPaths(const AnimationClip* clip);
    std::string m_ContactRecoilClip;
    bool m_ContactSupportFromDisplayed=false;
    std::vector<LocalBonePose> m_ContactQueryPose,m_ContactRecoilPose,m_ContactRecoilFirst;
    struct ContactPoseSample {
        float Time=0,Normalized=0;
        std::vector<LocalBonePose> Pose;
    };
    static constexpr size_t ContactHistoryCapacity=64;
    std::array<ContactPoseSample,ContactHistoryCapacity> m_ContactHistory;
    size_t m_ContactHistoryHead=0,m_ContactHistoryCount=0;
    float m_ContactHistoryClock=0,m_ContactReverseEnd=0,m_ContactReverseNormalized=0;
    bool m_LastEvaluationWasContactQuery=false,m_ContactReverseActive=false;
    std::string m_ContactHistorySource,m_ContactReverseSource;
    std::vector<LocalBonePose> m_ContactReversePose;
    void AppendContactPose(const std::vector<LocalBonePose>& pose,float time,float normalized);
    FootGroundContext m_FootGround;
    struct WalkAttackContact {
        bool Active=false;
        bool Valid[2]{};
        bool Adjusted[2]{};
        int Support=0;
        float Elapsed=0.f,Duration=.18f,StepLift=.12f;
          float GroundCorrection=0.f;
        DirectX::SimpleMath::Vector3 WorldAnkle[2]{};
        DirectX::SimpleMath::Matrix ModelToWorld=DirectX::SimpleMath::Matrix::Identity;
    } m_WalkAttackContact;
    void ApplyWalkAttackContact(const AnimationClip* clip);
    struct MotionContact
    {
        bool Active=false,Valid[2]{};
        int Support=-1;
        std::string Target;
        MotionConnection::Settings Settings;
        float Elapsed=0;
        DirectX::SimpleMath::Vector3 WorldAnkle[2]{};
        DirectX::SimpleMath::Vector3 WorldContact[2]{},LocalContact[2]{};
        DirectX::SimpleMath::Vector3 GroundNormal=DirectX::SimpleMath::Vector3::UnitY;
        DirectX::SimpleMath::Vector3 SwingLandingWorld{};
        bool SwingLandingReady=false;
        DirectX::SimpleMath::Quaternion FootLocalRotation[2]{};
        DirectX::SimpleMath::Quaternion FootWorldRotation[2]{};
        float GroundY=0,SoleOffset[2]{};
        bool SoleValid[2]{};
        DirectX::SimpleMath::Matrix ModelToWorld=DirectX::SimpleMath::Matrix::Identity;
    } m_MotionContact;
    void ApplyMotionConnection(const AnimationClip* clip);
    void ApplyIdleFloorRecovery(const AnimationClip* clip);
    int m_MotionPelvisIndex=-1;
    DirectX::SimpleMath::Vector3 m_MotionPelvisOffset=DirectX::SimpleMath::Vector3::Zero;
    DirectX::SimpleMath::Quaternion m_MotionPelvisRotation=DirectX::SimpleMath::Quaternion::Identity;
    std::array<int,6> m_WalkAttackOverrideNode{};
    std::array<LocalBonePose,6> m_WalkAttackOverridePose{};
    int m_WalkAttackOverrideCount=0;
    std::unordered_map<int,LocalBonePose> m_TerrainOverrides;
    DirectX::SimpleMath::Vector3 m_TerrainAnchor[2]{};
    bool m_TerrainAnchorValid[2]{};
    std::string m_TerrainAnchorClip;
    void PrepareTerrainContact(const AnimationClip* clip);
    struct DirectionalFoot
    {
        DirectX::SimpleMath::Vector3 LastAnkle{}, RawAnkle{}, Anchor{};
        DirectX::SimpleMath::Vector3 RawModelAnkle{}, RawModelKnee{};
        float LastSupport = 0.0f;
        bool Anchored = false, Adjusted = false;
    };
    std::array<DirectionalFoot, 2> m_DirectionalFeet{};
    std::array<std::array<int, 3>, 2> m_DirectionalFootJoints{};
    DirectX::SimpleMath::Vector3 m_DirectionalLastRoot{};
    int m_DirectionalGait = 0;
    bool m_DirectionalJointsReady = false;
    bool ResolveDirectionalFootJoints();
    bool SolvePlantedLeg(std::array<LocalBonePose, 3>& poses,
        const std::array<DirectX::SimpleMath::Matrix, 3>& joints,
        const DirectX::SimpleMath::Matrix& parent, const DirectX::SimpleMath::Vector3& otherHip,
        DirectX::SimpleMath::Vector3 target, const DirectX::SimpleMath::Vector3& up) const;
    void ApplyDirectionalFootPlant(const AnimationClip* clip);
    bool m_CompactOffHand=false;
    bool m_CompactWallAttack=false;
    void PrepareCompactOffHand(const AnimationClip* clip);
    std::vector<size_t> m_FootSoleIndices[2];bool m_FootSoleCacheReady=false,m_SamplingFootBase=false;
    bool SampleFootSoleModelPoint(int side, const DirectX::SimpleMath::Vector3& modelUp,
        DirectX::SimpleMath::Vector3& point, const std::vector<DirectX::SimpleMath::Matrix>* renderedBones);
    std::unordered_map<int,DirectX::SimpleMath::Quaternion> m_FootGroundRotations;
    float m_FootGroundError[2]{};bool m_FootGroundAdjusted[2]{};
    DirectX::SimpleMath::Vector3 m_FootPlantAnchor[2]{};
    bool m_FootPlantValid[2]{},m_FootPlantReleased[2]{},m_FootPlantAdjusted[2]{};
    std::string m_FootPlantClip;
    DirectX::SimpleMath::Vector3 m_FootPlantPreviousLocal[2]{};
    float m_FootPlantLastTime[2]{-1,-1};int m_FootPlantStableSamples[2]{};
    void PrepareFootGrounding(const AnimationClip* clip);
    bool m_StopActive=false,m_StopSampling=false,m_StopPreserveUpperBlend=false;
    float m_StopElapsed=0,m_StopDuration=.66f,m_StopFirstStepDuration=.28f,m_StopInitialDuration=.10f,m_StopSecondStepStart=.38f,m_StopSecondStepDuration=.28f,m_StopError[2]{};
    DirectX::SimpleMath::Vector3 m_StopSupportLanding{};
    bool m_StopSupporting[2]{};int m_StopSupport=0,m_StopHips=-1,m_StopJoint[2][3]{};
    DirectX::SimpleMath::Matrix m_StopWorld=DirectX::SimpleMath::Matrix::Identity;
    std::vector<LocalBonePose> m_StopSource,m_StopTarget;
    std::vector<DirectX::SimpleMath::Matrix> m_StopSourceModel,m_StopTargetModel;
    std::unordered_map<int,LocalBonePose> m_StopOverrides;
    DirectX::SimpleMath::Vector3 m_StopStartFoot[2]{},m_StopEndFoot[2]{},m_StopStartKnee[2]{},m_StopEndKnee[2]{};
    DirectX::SimpleMath::Vector3 m_StopStartPole[2]{},m_StopEndPole[2]{},m_StopPreviousPole[2]{};
    DirectX::SimpleMath::Quaternion m_StopStartRotation[2]{},m_StopEndRotation[2]{};
    float m_StopStartGap[2]{},m_StopEndGap[2]{},m_StopGround[2]{};
    float m_StopFootLift[2]{},m_StopStartKneeAngle[2]{},m_StopEndKneeAngle[2]{};
    DirectX::SimpleMath::Vector3 m_StopStepDetour[2]{};
    bool m_StopHasRecoveryStep=false;
    DirectX::SimpleMath::Vector3 m_StopTemporaryLanding{};
    DirectX::SimpleMath::Vector3 m_StopLastHorizontalShift{},m_StopReturnShift{};
    float m_StopShiftSampleTime=-1.f;
    void PrepareLocomotionStop(const AnimationClip* clip,float deltaTime);
    std::unordered_map<int,LocalBonePose> m_HitGroundOverrides;
    void PrepareHitGrounding(const AnimationClip* clip);
    std::unordered_map<int,LocalBonePose> m_GuardEntryGroundOverrides;
    void PrepareGuardEntryGrounding(const AnimationClip* clip);
    bool m_RunStepArcPlanned=false,m_RunStepArcEnabled=false;

	// Assimpの行列をSimpleMathの行列へ変換する。
	DirectX::SimpleMath::Matrix ConvertMatrix(const aiMatrix4x4& matrix) const;

	// Assimpのシーンノード階層をコピーする。Importer破棄後も再生計算に使えるように自前保持する。
	int CopyNodeHierarchy(const aiNode* node);

	// メッシュの頂点、インデックス、ボーンウェイトを読み込む。
	void LoadMeshes(const aiScene* scene);
	void BuildWeaponlessDrawRanges(bool legacyHunter = false, bool hunterMotionV2 = false);
    void BuildEmbeddedSwordGeometry(const std::vector<bool>& swordVertices, bool legacyHunter);

	// マテリアルとテクスチャを読み込み、既存のMaterial/Textureクラスで描画できる状態にする。
	void LoadMaterials(const aiScene* scene, const std::string& textureDirectory, const std::string& asset);

	// 1頂点へボーンウェイトを追加する。5個以上ある場合は影響の小さいものから省く。
	void AddWeight(unsigned int vertexIndex, int boneIndex, float weight);

	// 各頂点のウェイト合計を1.0にそろえ、スキニング時に膨らみ/縮みが出にくいようにする。
	void NormalizeWeights();

	// アニメーションクリップを自前形式へコピーする。
	bool CopyAnimationClip(
		const aiScene* scene,
		const std::string& clipName,
		bool alreadyRetargeted = false,
		bool lockHorizontalRootMotion = false,
		bool lockVerticalRootMotion = false,
		std::span<const char* const> requiredBones = {});

	// 現在時刻のノード姿勢を再帰的に計算し、ボーン行列へ反映する。
	void UpdateNodeTransform(int nodeIndex, const DirectX::SimpleMath::Matrix& parentTransform, const AnimationClip* clip, double animationTicks);

	// チャンネル情報から現在時刻のローカル行列を作る。
	// キーが存在しない成分は元のローカル姿勢を使い、ボーンの親子位置が潰れないようにする。
	DirectX::SimpleMath::Matrix BuildChannelTransform(
		const AnimationChannel& channel,
		double animationTicks,
		const DirectX::SimpleMath::Matrix& fallbackLocalTransform) const;

	// キー配列から現在時刻に対応する値を補間して返す。
	DirectX::SimpleMath::Vector3 InterpolateVector(const std::vector<VectorKey>& keys, double animationTicks, const DirectX::SimpleMath::Vector3& fallback) const;
	DirectX::SimpleMath::Quaternion InterpolateQuaternion(
		const std::vector<QuaternionKey>& keys,
		double animationTicks,
		const DirectX::SimpleMath::Quaternion& fallback) const;
	LocalBonePose DecomposeLocalPose(const DirectX::SimpleMath::Matrix& transform) const;
	DirectX::SimpleMath::Matrix ComposeLocalPose(const LocalBonePose& pose) const;
	LocalBonePose BlendLocalPose(const LocalBonePose& from, const LocalBonePose& to, float rate) const;
	void PrepareAttackPose(const AnimationClip* clip);
	void PrepareAttack1Body(const AnimationClip* clip);

	// 計算済みボーン行列を使って、描画用頂点を毎フレーム作り直す。
	void SkinVertices(const std::vector<DirectX::SimpleMath::Matrix>* renderedBones = nullptr);
    DirectX::SimpleMath::Matrix MakeSkinningMatrix(const DirectX::SimpleMath::Matrix& offset,
        const DirectX::SimpleMath::Matrix& global) const;
    const std::vector<DirectX::SimpleMath::Matrix>* PrepareLocomotionBlendBones(const AnimationClip* driver);
    LocomotionBlendSpace::Weights m_LocomotionBlendWeights;
    std::vector<DirectX::SimpleMath::Matrix> m_LocomotionBlendGlobals, m_LocomotionBlendBones;
    std::vector<LocalBonePose> m_LocomotionDisplayedLocalPose;
    std::vector<LocalBonePose> m_LocomotionBlendLocalPose;
    struct BlendSpaceFoot
    {
        DirectX::SimpleMath::Vector3 LastSole{}, RawSole{}, Anchor{};
        float Gain = 0.0f, LastConfidence = 0.0f, LastGap = 0.0f;
        bool Seen = false, Anchored = false;
    };
    std::array<BlendSpaceFoot, 2> m_LocomotionBlendFeet{};
    DirectX::SimpleMath::Vector3 m_LocomotionBlendLastRoot{}, m_LocomotionBlendLastForward{};
    bool m_LocomotionBlendSupportReady = false;
    void ResetBlendSpaceSupport();
    bool ApplyBlendSpaceSupport(const std::array<float, 2>& confidence, bool baseEndpoint);
    void UpdateBlendSpaceLeg(int node);
    bool m_LocomotionBlendApplied = false;
	void PrepareWeaponCarryPose(const AnimationClip* clip);
	void ConfigureIdleLeftFingerFlex();
	bool ApplyIdleLeftFingerFlex(int nodeIndex, DirectX::SimpleMath::Quaternion& rotation) const;
	float MeasureIdleElbowGap(const std::vector<LocalBonePose>& pose, float time) const;
	void StabilizeLocomotionElbow(const AnimationClip* clip);
    void PrepareWeaponImpact(const AnimationClip* clip);
    DirectX::SimpleMath::Vector3 m_WeaponImpactOffset{};
    std::unordered_map<int,DirectX::SimpleMath::Quaternion> m_WeaponImpactRotations;
    bool m_SamplingImpactBase=false;
    float m_WeaponImpactError=0;

	// スキニング後の頂点が画面に出せる範囲か確認する。
	// FBXごとのボーン行列差で姿勢が壊れた時も、モデル自体は表示し続けるための保険。
	bool IsSkinnedPoseDrawable();

	// 現在のボーン行列を保存し、次のクリップへ滑らかにつなぐ準備をする。
	void StartBlend(float blendSeconds);
	void CaptureTransitionSourceCut(float normalized);

	// 描画に必要な頂点/インデックスバッファをGPU側へ作る。
	void CreateBuffers();

	std::vector<VERTEX_3D> m_BaseVertices;
    BodyBlood::Surface m_BodyBlood;
    std::uint64_t m_BloodPoseRevision=0;
	std::vector<VERTEX_3D> m_SkinnedVertices;
	std::vector<unsigned int> m_Indices;
	std::vector<VertexWeight> m_VertexWeights;
	std::vector<SUBSET> m_Subsets;
	std::vector<SUBSET> m_WeaponlessSubsets;
	std::vector<SUBSET> m_EmbeddedWeaponSubsets;
	// The weaponless and embedded sword subsets share this index buffer.
	std::vector<unsigned int> m_WeaponlessIndices;
	bool m_EmbeddedWeaponVisible = true;
	size_t m_EmbeddedWeaponTriangleCount = 0;
	size_t m_EmbeddedWeaponVertexCount = 0;
    std::string m_EmbeddedSwordNode;
    DirectX::SimpleMath::Vector3 m_EmbeddedSwordGrip{},m_EmbeddedSwordTip{};
	std::vector<std::unique_ptr<Material>> m_Materials;
	std::vector<std::unique_ptr<Texture>> m_Textures;

	std::vector<BoneInfo> m_Bones;
	std::unordered_map<std::string, int> m_BoneIndexMap;
	std::vector<NodeInfo> m_Nodes;
	std::vector<DirectX::SimpleMath::Matrix> m_NodeModelTransforms;
	std::map<std::string, PlayerPoseAnimation::Clip> m_PoseEdits;
	struct PlaybackMaps { AnimationTimeMap::Map Speed, Edited; };
	std::map<std::string, PlaybackMaps> m_PlaybackMaps;
	bool m_UsePlaybackKeys = true;
	bool m_PoseEditsEnabled = true;
	float m_ChargeDrawbackAmount = 0.0f;
	float m_ChargeTorsoTwistDegrees = 0.0f;
	DirectX::SimpleMath::Vector3 m_ChargeBack = DirectX::SimpleMath::Vector3::UnitZ;
	DirectX::SimpleMath::Vector3 m_ChargeDown = -DirectX::SimpleMath::Vector3::UnitY;
	DirectX::SimpleMath::Vector3 m_ChargeHandDisplacement = DirectX::SimpleMath::Vector3::Zero;
	bool m_SamplingChargeBase = false;
	std::unordered_map<int, DirectX::SimpleMath::Quaternion> m_AttackPoseRotations;
	std::unordered_map<int, DirectX::SimpleMath::Quaternion> m_WeaponFingerRotations;
	std::unordered_map<int, DirectX::SimpleMath::Quaternion> m_IdleLeftFingerFlex;
	std::unordered_map<int, DirectX::SimpleMath::Quaternion> m_WeaponGuardRotations;
	std::unordered_map<int, DirectX::SimpleMath::Quaternion> m_WeaponCarryRotations;
	bool m_WeaponCarryPoseEnabled = false;
	float m_LocomotionIdleElbowGap = 0.0f;
    std::unordered_map<std::string,std::string> m_ClipSourcePaths;
	Attack1BodyPose m_Attack1Body;
	DirectX::SimpleMath::Vector3 m_AttackPelvisOffset = DirectX::SimpleMath::Vector3::Zero;
	int m_AttackPelvisIndex = -1;
	bool m_Attack1ReferencesReady = false;
	DirectX::SimpleMath::Vector3 m_AttackFeetStart[2], m_AttackFeetEnd[2], m_AttackKneePole[2], m_AttackEndPole[2];
	DirectX::SimpleMath::Quaternion m_AttackFeetRotation[2], m_AttackEndRotation[2];
	DirectX::SimpleMath::Quaternion m_AttackToeStartRotation[2], m_AttackToeEndRotation[2];
	float m_Attack1FootError = 0;
	float m_AttackPelvisStartHeight = 0;
	float m_AttackStrideModelUnits = 0;
	DirectX::SimpleMath::Vector3 m_AttackContacts[2];
	bool m_AttackSupporting[2] = {};
	int m_RootNodeIndex = -1;
	DirectX::SimpleMath::Matrix m_GlobalInverseTransform = DirectX::SimpleMath::Matrix::Identity;

	std::unordered_map<std::string, AnimationClip> m_Clips;
	std::string m_CurrentClipName;
	std::string m_PreviousClipName;
	double m_CurrentTicks = 0.0;
	bool m_CurrentLoop = true;
	float m_CurrentSpeed = 1.0f;
	float m_VisualPhaseOffset = 0.0f, m_VisualNormalizedTime = 0.0f;
	float m_TransitionSourceEnd = -1.0f;
	std::vector<AnimationDeadBlend::IncomingOffset> m_TransitionCutOffsets;
	std::vector<DirectX::SimpleMath::Matrix> m_PreviousPoseMatrices;
	// 最後に画面へ出したLocal Poseを保持する。遷移割り込み時も、この表示Poseから次へつなぐ。
	std::vector<LocalBonePose> m_CurrentLocalPose;
    std::vector<LocalBonePose> m_PreviousLocalPose, m_OlderLocalPose, m_BlendPreviousLocalPose, m_BlendOlderLocalPose;
    float m_LastPoseDeltaSec=0, m_OlderPoseDeltaSec=0, m_BlendSourceDeltaSec=0, m_BlendOlderDeltaSec=0;
    float m_TransitionPhaseVelocity=0, m_TransitionPhaseAcceleration=0;
    std::vector<AnimationDeadBlend::QuinticPoseCorrection> m_BlendQuintic;
    bool m_CaptureBlendQuintic=false;
    float m_PoseEvaluationDeltaSec=0;
    std::vector<AnimationDeadBlend::RotationPath> m_BlendRotationPath, m_NextBlendRotationPath;
	std::vector<AnimationDeadBlend::IncomingOffset> m_BlendIncomingOffsets;
	bool m_CaptureBlendIncomingOffsets = false;
	std::vector<LocalBonePose> m_BlendSourceLocalPose;
	float m_BlendDurationSeconds = 0.0f;
	float m_BlendElapsedSeconds = 0.0f;
	bool m_IsBlending = false;
	int m_CrossFadeMethod = 1;
	int m_SkinningMatrixMode = 0;
	bool m_LastPoseDrawable = true;
	bool m_LastUsedBasePoseFallback = false;
	float m_LastBaseDiagonal = 0.0f;
	float m_LastSkinnedDiagonal = 0.0f;
	float m_LastCenterMove = 0.0f;
	float m_LastSkinnedMinimumY = 0.0f;
	DirectX::SimpleMath::Vector3 m_BaseBoundsMin = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_BaseBoundsMax = DirectX::SimpleMath::Vector3::Zero;
	bool m_BaseBoundsInitialized = false;
	DirectX::SimpleMath::Vector3 m_LastRootBoneModelPosition = DirectX::SimpleMath::Vector3::Zero;
	std::string m_DebugRootBoneName;

	VertexBuffer<VERTEX_3D> m_VertexBuffer;
	IndexBuffer m_IndexBuffer;
	IndexBuffer m_WeaponlessIndexBuffer;
	Shader m_Shader;
    Shader m_NeutralPreviewShader;bool m_NeutralPreview=false,m_NeutralPreviewReady=false;
	bool m_Loaded = false;
	bool m_BufferCreated = false;
};
