#pragma once

#include "Camera.h"
#include "CpuSkinnedMesh.h"
#include "AttackMotionBlur.h"
#include "Material.h"
#include "MeshRenderer.h"
#include "Object.h"
#include "Shader.h"
#include "StaticMesh.h"
#include "Texture.h"
#include "utility.h"
#include "PlayerDefense.h"
#include "AnimationTransition.h"
#include "ActionFeedback.h"
#include "WeaponContact.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

class Enemy;
enum class EnemyNoiseType;
struct AttackHitboxTuning;
struct AnimationTuning;

// アクションの種類。
// アニメーションを追加する時は、この状態に応じて再生するモーションを切り替える。
enum class PlayerActionState
{
	Idle,
	Attack1Anticipation,
	Attack1Active,
	Attack1Recovery,
	Attack2Anticipation,
	Attack2Active,
	Attack2Recovery,
	Attack3Anticipation,
	Attack3Active,
	Attack3Recovery,
	HitReaction,
	DodgeRecovery,
	Dead
};

enum class PlayerJumpState
{
	Grounded,
	Prepare,
	Airborne,
	Landing
};

// 右クリックで開始する溜め攻撃1の見た目とGameplayの進行段階。
// PlayerActionStateは通常攻撃1～3との共通制御を維持し、こちらで溜め攻撃だけを4段階化する。
enum class ChargeAttackPhase
{
	None,
	Raise,
	ChargeHold,
	Active,
	Recovery
};

enum class PlayerLockOnState
{
	None,
	LockedVisible,
	LockedOccluded
};

// PlayerCharacterを操作するプレイヤー本体。
// WASD移動、カメラ方向へのゆっくりした向き追従、モデル描画をここで管理する。
class Player : public Object
{
#if defined(_DEBUG)
	friend struct AttackPolishReview;
	friend struct ChargeDrawbackRestoreChecks;
    friend struct ParryRegressionReview;
    friend struct GameplayContactReview;
    friend struct BloodImpactReview;
    friend struct BodyBloodReview;
    friend struct GripClearReview;
    friend struct WeaponSlowReview;
    friend struct Attack12Review20261101;
    friend struct SwordVisibilityReview;
    friend struct MovementTurningReview;
    friend struct StickyUIStaminaReview;
    friend struct FeedbackSprintReview;
    friend struct WallReverseReview20261105;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
private:
    int GetAttackResponseIndex() const;
    double m_EarlyComboExpires = -1.0;
    double m_ComboInputTimestamp = -1.0;
    double m_DodgeInputExpires = -1.0;
    bool m_GuardPressBufferedDuringHitStop = false;
    // Gameplay-time lifetime: a short early counter is executed only after dodge recovery.
    float m_DodgeCounterRemainingSec = -1.0f;
    float m_AttackAssistDistance = 0.0f;
	// FBXから読み込んだPlayerCharacterを描画するためのメッシュ情報。
	MeshRenderer m_MeshRenderer;

	// ボーン付きFBXをCPUスキニングで再生するためのメッシュ。
	// シェーダーを作り直す前段階として、まず実際に動くモーション確認を可能にする。
	CpuSkinnedMesh m_AnimatedMesh;

	// アニメーション版モデルが読み込めたかどうか。
	// 失敗した時は静的モデル描画へ戻して、起動不能にならないようにする。
	bool m_UseAnimatedMesh = false;
	bool m_UseHunterMotionV2 = false;
    bool m_UseMainMotionSet = false;
    int m_LoadedAnimationSourceMode = 0;
    bool m_MainTurnMotionsAvailable=false;
    bool m_MainTurnActive=false;
    float m_MainTurnElapsed=0,m_MainTurnStartYaw=0,m_MainTurnAngle=0,m_MainTurnDuration=.4f;
    std::string m_MainTurnClip;
    Enemy* m_MainTurnTarget=nullptr;
    bool UpdateMainTurnMotion(float deltaTime);
    float MainTurnNormalized() const;
    bool m_DefenseMotionsAvailable=false;
    PlayerDefense::Phase m_DefensePhase=PlayerDefense::Phase::None;
    PlayerDefense::Reason m_LastDefenseReason=PlayerDefense::Reason::None;
    float m_DefenseTime=0, m_GuardAge=0, m_GuardRearm=0, m_CounterBuffer=-1;
    float m_JustCounterRemaining=0;
    bool m_DefenseSwingSoundPlayed=false;
    bool m_ParryFollowUpActive = false;
    bool m_HasPendingParryStun = false;
    bool m_ParryGuardReleaseRequired = false;
    double m_ParryAttackExpires = -1;
    double m_ParryAttackAfter = -1;
    Enemy* m_ParriedEnemy = nullptr;
    bool m_ParryRiposteConsumed = false;
    bool m_ParryRiposteActive = false;
    bool m_RiposteContactPaused = false;
    DirectX::SimpleMath::Vector3 m_ParryDirection=DirectX::SimpleMath::Vector3::UnitZ;
    void TraceDefense(const char* event,const Enemy* enemy=nullptr,float damage=0) const;
    bool UpdateDefense(bool guardHeld, bool guardPressed, float dt);
	int m_LoadedPlayerModel = -1;
	int m_RenderedPlayerModel = 0; // Includes fallback to Original; used for the matching weapon grip.
	bool m_LocomotionBlendSpaceSamplesChecked = false;
	AnimationTuning GetModelAnimationTuning() const;

	// サブセットごとのマテリアル。unique_ptrで所有して、終了時にまとめて解放する。
	std::vector<std::unique_ptr<Material>> m_Materials;

	// モデル内の描画単位。サブセットごとにマテリアルとテクスチャを切り替える。
	std::vector<SUBSET> m_Subsets;

	// モデルが参照するテクスチャ。マテリアル番号と対応させて使う。
	std::vector<std::unique_ptr<Texture>> m_Textures;

	// Hunter SwordはキャラクターFBXへ焼き込まず、右手ボーンへ追従する独立メッシュとして描画する。
	// これにより既存の骨格・モーションを変更せず、武器だけ安全に交換できる。
	MeshRenderer m_WeaponMeshRenderer;
	Shader m_WeaponShader;
	std::vector<std::unique_ptr<Material>> m_WeaponMaterials;
	std::vector<SUBSET> m_WeaponSubsets;
	std::vector<std::unique_ptr<Texture>> m_WeaponTextures;
	bool m_WeaponLoaded = false;
	float m_WeaponVisualTip = 0.0f;
	AttackMotionBlur m_AttackMotionBlur;
	void LoadWeaponModel();
	void DrawWeaponModel();

	// 直前フレームの移動量。アニメーション選択とデバッグ表示に使う。
	float m_LastMoveLength = 0.0f;

	// 水平方向の現在速度。入力を離しても急停止せず、減速で自然に止めるために持つ。
	DirectX::SimpleMath::Vector3 m_MoveVelocity = DirectX::SimpleMath::Vector3::Zero;

	// 直前フレームの速度変化量。Debug表示で加速/減速の効き具合を確認するために使う。
	DirectX::SimpleMath::Vector3 m_MoveAcceleration = DirectX::SimpleMath::Vector3::Zero;

	// WASDから作った入力方向。入力がない時はZeroにし、現在入力している向きを見える化する。
	DirectX::SimpleMath::Vector3 m_InputDirection = DirectX::SimpleMath::Vector3::Zero;
	// 入力目標とは別に、実際の曲線移動に使う方向を保持する。
	DirectX::SimpleMath::Vector3 m_MoveDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);

	// WASDの横入力。A=-1、D=+1として、Debugで入力と移動方向の関係を見るために持つ。
	float m_RawMoveInputX = 0.0f;

	// WASDの前後入力。S=-1、W=+1として、Debugで入力と移動方向の関係を見るために持つ。
	float m_RawMoveInputZ = 0.0f;

	// そのフレームで移動計算に使ったカメラ前方向。カメラ基準移動の確認用。
	DirectX::SimpleMath::Vector3 m_DebugCameraForward = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);

	// そのフレームで移動計算に使ったカメラ右方向。A/D移動の確認用。
	DirectX::SimpleMath::Vector3 m_DebugCameraRight = DirectX::SimpleMath::Vector3(1.0f, 0.0f, 0.0f);

	// プレイヤーが目指している移動方向。急な180度反転を避けるため、現在速度とは別に持つ。
	DirectX::SimpleMath::Vector3 m_TargetDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);

	// 入力とWalk/Run速度から計算した目標速度。現在速度がここへ補間される。
	DirectX::SimpleMath::Vector3 m_TargetVelocity = DirectX::SimpleMath::Vector3::Zero;

	// 現在の水平方向速度の大きさ。Idle/Walk/Run判定やDebug表示で使う。
	float m_CurrentSpeed = 0.0f;

	// Shiftで走り入力をしているか。将来Runアニメーションへ接続するために保持する。
	bool m_IsRunInput = false;

	// 左スティックが境界付近にある時にWalk/Runが往復しないためのラッチ。
	bool m_ControllerRunLatched = false;

	// 通常の接地移動で大きく反対入力された時だけ、減速→旋回→再加速を分ける軽量なラッチ。
	// LockOn、Attack、Dodge、空中では使用しない。
	bool m_IsReverseTurn = false;
	bool m_ReverseStartedInGait = false;
	float m_InputVelocityAngleDeg = 0.0f;
	float m_CurrentTurnSpeed = 0.0f;
	float m_CurrentAccelerationRate = 0.0f;
	float m_CurrentDecelerationRate = 0.0f;

	// 直近のReverse TurnをBefore / After確認できるようにする実行時Telemetry。
	bool m_ReverseTurnMeasurementActive = false;
	float m_ReverseTurnElapsedSec = 0.0f;
	float m_ReverseTurnStartSpeed = 0.0f;
	float m_ReverseTurnMinimumSpeed = 0.0f;
	float m_ReverseTurnFacingCompleteSec = -1.0f;
	float m_ReverseTurnReacceleratedSec = -1.0f;
	float m_ReverseTurnTargetSpeed = 0.0f;

	// 通常移動のStart / Stopを同じ実行条件で計測するTelemetry。
	// Gameplayの状態制御には使わず、調整値と見た目を比較するためだけに保持する。
	float m_MoveInputMagnitude = 0.0f;
	bool m_IsMovementStarting = false;
	bool m_IsMovementStopping = false;
	float m_StartElapsedSec = 0.0f;
	float m_StartTargetSpeed = 0.0f;
	float m_StartHalfSpeedSec = -1.0f;
	float m_StartNinetySpeedSec = -1.0f;
	float m_StopElapsedSec = 0.0f;
	float m_StopStartSpeed = 0.0f;
	float m_StopHalfSpeedSec = -1.0f;
	float m_StopCompleteSec = -1.0f;
	bool m_LocomotionRunLatched = false;

	// ジャンプ中の上下速度。重力で毎フレーム減らして地面へ戻す。
	float m_VerticalVelocity = 0.0f;

	// 足の接地補正とアクション制御に使う接地フラグ。
	bool m_IsGrounded = true;
	PlayerJumpState m_JumpState = PlayerJumpState::Grounded;
	float m_JumpPhaseElapsedSec = 0.0f;
	float m_LastLandingSpeed = 0.0f;
	bool m_JumpAnimationRestartPending = false;

	// HPとスタミナ。HUD表示とアクション制限に使う。
	float m_Hp = 100.0f;
	unsigned int m_SuccessfulParries = 0;
	unsigned int m_DamageTakenCount = 0;
	float m_Stamina = 100.0f;
    ActionFeedback::Notice m_ActionNotice;

	// 攻撃開始時は残量を確認するだけ。振り終わり(Active→Recovery)で一段分を清算する。
	float m_PendingAttackStaminaCost = 0.0f;
	bool m_AttackStaminaSwingStarted = false;

	// 最後にスタミナを消費してからのゲーム内経過秒数。
	double m_StaminaRecoveryElapsedSec = 0.0;

	// 攻撃/回避の簡易状態。今はアニメーションなしだが、後でモーションを接続するための土台。
	PlayerActionState m_ActionState = PlayerActionState::Idle;
	int m_ActionFrame = 0;

	// 現在フェーズの実経過秒。FPSが落ちてもSec調整値とAnimation時間をずらさない。
	float m_ActionPhaseElapsedSec = 0.0f;
	float m_AttackFacingOriginYaw = 0.0f;
	float m_AttackTurnDelaySec = 0.0f;
	float m_AttackTurnFromYaw = 0.0f;
	float m_AttackTurnStartSec = 0.0f;
	float m_AttackTurnDurationSec = 0.0f;

	// 現在の攻撃段数。0は攻撃していない状態、1～3は通常攻撃の段数を表す。
	int m_AttackStep = 0;

	// 攻撃中に次の攻撃入力を受けたかどうか。硬直後に次段へ派生するために使う。
	bool m_ComboInputBuffered = false;
	struct SavedAttackPair
	{
		AnimationTransition::Trim Cut;
		float BlendSec = -1.0f;
	};
	SavedAttackPair m_SavedComboPairs[3]{};
	SavedAttackPair m_SavedIdlePairs[3]{};
	SavedAttackPair GetAttackIdlePair(int step) const;
	struct ComboMotionState
	{
		float EntryStart = -1.0f;
		float EntryBlendSec = -1.0f;
		float ExitAnchorSec = -1.0f;
		float ExitEndSec = 0.0f;
		float ExitSampleEndSec = 0.0f;
		float ExitStartPose = -1.0f;
		float ExitEndPose = 0.0f;
		float TravelBlendSec = -1.0f;
		float TravelBlendElapsed = 0.0f;
		bool SmoothTravelBlend = false;
	};
	ComboMotionState m_ComboMotion;

	// Release during Raise is remembered; the common minimum startup still completes.
	bool m_AttackInputHeld = false;
	bool m_ResumeChargeAfterHelp = false;
	bool m_AttackReleaseRequested = false;
	bool m_AttackUsesChargeInput = false;
	bool m_ChargeReleaseTurnPending = false;
	ChargeAttackPhase m_ChargeAttackPhase = ChargeAttackPhase::None;
	float m_CurrentChargeTimeSec = 0.0f;
	float m_AttackChargeRatio = 0.0f;
	float m_AttackChargePowerRatio = 0.0f;
	bool m_CurrentAttackFullCharged = false;
	float m_Attack1CommittedAnticipationSec = 0.0f;
	float m_Attack1SwingStartNormalizedTime = -1.0f;
	float m_AttackReleaseTimeSec = -1.0f;
	float m_Attack1ReleaseDrawback = 0.0f;
	float m_CurrentDrawbackAmount = 0.0f;
	DirectX::SimpleMath::Matrix m_AttackPoseOrigin = DirectX::SimpleMath::Matrix::Identity;
	float m_AttackPlantTravelRatio = -1.0f;
	DirectX::SimpleMath::Vector3 m_AttackPreviewVisualOffset = DirectX::SimpleMath::Vector3::Zero;
	float m_AttackBodyTwist = 0.0f;
	bool m_FullChargeEffectPlayed = false;
	float m_FullChargeEffectElapsedSec = 0.0f;

	// ImGuiの攻撃アニメーション確認専用。Gameplay Stateを進めず、同じ姿勢評価だけを使う。
	bool m_AttackAnimationPreviewEnabled = false;
	int m_AttackAnimationPreviewStep = 1;
	bool m_AttackAnimationPreviewCharged = false;
	float m_AttackAnimationPreviewElapsedSec = 0.0f;
	float m_AttackAnimationPreviewReleaseSec = 0.0f;

	// 1回の攻撃で既に命中した敵。武器軌道を毎フレーム調べても同じ敵へ多重ヒットさせない。
	std::vector<Enemy*> m_AttackHitTargets;
	std::vector<const Enemy*> m_UnawareRearTargets;
	DirectX::SimpleMath::Vector3 m_AttackBladeRoot = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_AttackBladeTip = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_PreviousAttackBladeRoot = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_PreviousAttackBladeTip = DirectX::SimpleMath::Vector3::Zero;
	bool m_AttackBladeSampleValid = false;
	bool m_AttackHitWindowActive = false;
	bool m_AttackNoiseEmitted = false;

	// 攻撃開始時の前方向。攻撃中に入力が変わっても、攻撃移動の向きがぶれないようにする。
	DirectX::SimpleMath::Vector3 m_AttackDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);

	// 攻撃移動カーブの現在値。Debug表示で「今どれくらい前へ出るタイミングか」を確認する。
	float m_AttackMoveValue = 0.0f;

	// 現在の攻撃中に、カーブ移動で実際に進んだ合計距離。
	float m_CurrentAttackMoveDistance = 0.0f;

	// 回避開始時の位置。瞬間移動ではなく、時間をかけて補間移動するために保持する。
	DirectX::SimpleMath::Vector3 m_DodgeStartPosition = DirectX::SimpleMath::Vector3::Zero;

	// 回避で到達したい位置。回避時間中にm_DodgeStartPositionからここへ近づける。
	DirectX::SimpleMath::Vector3 m_DodgeEndPosition = DirectX::SimpleMath::Vector3::Zero;

	// 回避方向。Debug描画や後で回避アニメーションの向き合わせに使う。
	DirectX::SimpleMath::Vector3 m_DodgeDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);

	// ロックオン中は向きを敵へ維持したまま、実際の回避方向に合うFBXを選ぶ。
	std::string m_DodgeAnimationClip = "DodgeForward";
	bool m_DodgeNoiseEmitted = false;
	bool m_DodgeSoundPlayed = false;

	// Walk/Runの実アニメーション時間が接地点を跨いだ瞬間だけ、左右1回ずつ足音を鳴らす。
	std::string m_LastFootstepClip;
	float m_PreviousFootstepNormalizedTime = 0.0f;
	unsigned int m_FootstepEventCount = 0;
	std::string m_LastFootContact = "None";
	float m_LastFootstepNormalizedTime = 0.0f;
	int m_NextFootstepVariation = 0;
	unsigned int m_FootstepRandomState = 0xA341316Cu;

	// Eキーロック中の敵。Playerは移動方向とは独立してこの敵へ向き続ける。
	Enemy* m_LockOnTarget = nullptr;
	float m_TargetLockDistance = 0.0f;
	float m_TargetLockViewAngleDeg = 0.0f;
	PlayerLockOnState m_LockOnState = PlayerLockOnState::None;
	bool m_LockOnTargetVisible = false;
	bool m_LockOnTargetInCamera = false;
	bool m_LockOnTargetInFrontOfCamera = false;
	float m_LockOnOcclusionElapsedSec = 0.0f;
	float m_LockOnScore = 0.0f;
	float m_TargetLockHeightDifference = 0.0f;
	DirectX::SimpleMath::Vector3 m_LockOnRayStart = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_LockOnRayEnd = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_LockOnRayHit = DirectX::SimpleMath::Vector3::Zero;
	std::string m_LockOnRayHitName;

	// 被弾時の短いノックバックを、Hitアニメーションと同じ時間軸で補間する。
	DirectX::SimpleMath::Vector3 m_HitKnockbackStartPosition = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_HitKnockbackEndPosition = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_LastHitAwayDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, -1.0f);
	bool m_HitAnimationRestartPending = false;
	bool m_DeathAnimationRestartPending = false;

	// PlayerCharacterのFBX、マテリアル、テクスチャ、シェーダーをまとめて準備する。
	void LoadPlayerModel();
	void LoadSavedAttackPairs();
	void PrepareLocomotionBlendSpaceSamples();

	// サブセット単位でマテリアル/テクスチャをGPUへ渡して描画する。
	void DrawModelSubset();

	// カメラの左右方向へ少し遅れて向く。TPSらしい追従感を作るための処理。
	void RotateToward(float targetYaw, float inputFollowRate = 0.0f);

	// WASD入力をもとに、速度・加速度・減速度を使った水平方向移動を更新する。
	bool UpdateMove(const DirectX::SimpleMath::Vector3& cameraForward, const DirectX::SimpleMath::Vector3& cameraRight);
	bool UsesMotionDrivenGait() const;
	float ApplyLocomotionFrame(const std::string& clip, float phase,
		float playbackRate, float blendSeconds, float deltaTime, float turnTravelScale);

	// 地形に合わせた接地追従（旧検証との互換名）。
	void UpdateJump();

	// 右クリック攻撃、マウスホイール回避、スタミナ回復をまとめて更新する。
	void UpdateAction();
	void ResolveMovementContact();
	DirectX::SimpleMath::Vector3 m_ContactFrameStart{};
	bool m_ContactResolved = false;

	// スタミナを消費できるか確認し、成功したら消費時間を記録する。
	bool ConsumeStamina(float amount);
	void CommitPendingAttackStamina();

	// 指定した段数の攻撃状態へ入る。後で段数ごとにアニメーションを接続するための入口。
	enum class AttackStart { Normal, ParryFollowUp, ParryRiposte };
	bool CanStartParryRiposte() const;
	bool StartAttack(int attackStep, bool bufferedHeld = false, AttackStart start = AttackStart::Normal);

	// 現在の攻撃段数から、ため/判定/硬直の秒数を取得する。
	float GetAttackAnticipationSec(int attackStep) const;
	float GetAttackStartupSeconds(int attackStep, bool charged) const;
	float GetRawAttackActiveSec(int attackStep) const;
	float CalculateAttack1ChargePoseNormalized(
		float elapsedSec,
		bool useChargeInput,
		int responseIndex) const;
	float CalculateAttackSwingPoseNormalized(int attackStep, float elapsedSec,
		float startNormalized, bool useChargeInput, int responseIndex) const;
	float CalculateAttackPreviewPoseNormalized(
		int attackStep,
		bool charged,
		float elapsedSec,
		float releaseSec) const;
	void UpdateAttackAnimationPreview();
	float CalculateChargeDrawback(float heldSeconds) const;
	float CalculateDrawbackRelease(float releaseAmount, float swingSeconds) const;
	void SetChargePoseLayer(float amount);
	void UpdateAttack1BodyPose(bool preview);
	DirectX::SimpleMath::Matrix GetAttackPoseWorld() const;
	float GetAttackActiveSec(int attackStep) const;
	float GetAttackRecoverySec(int attackStep) const;
    float GetRawAttackRecoverySec(int attackStep) const;
    AnimationTimeMap::Map GetRecoveryTimeMap(int attackStep,bool charged,int responseIndex) const;
    AnimationTimeMap::Map GetRecoveryTimeMap(int attackStep) const;
    float RecoverySourceRate(int attackStep,float seconds) const;
    float RecoveryEditedRate(int attackStep,float originalRate) const;
    float MapAttackEventRate(int attackStep,float originalRate) const;
    float m_LastRecoverySourceRate=0;
	float GetAttackMoveDistance(int attackStep) const;
	const AttackHitboxTuning& GetAttackHitboxTuning(int attackStep) const;
	float GetComboInputStartRate(int attackStep) const;
	float GetComboInputEndRate(int attackStep) const;
	float GetComboTransitionRate(int attackStep) const;

	// 攻撃状態の段数とフェーズに応じてPlayerActionStateを設定する。
	void SetAttackState(int attackStep, int phaseIndex);
	void ResetAttackChargeState(bool settleStartedSwing = true);
	void BeginAttack1Swing();
	void UpdateAttackDirectionFromInput();
	void CommitAttackFacingAtSwing();
	bool PrepareChargeReleaseFacing();
	void UpdateAttackFacing();
	void TriggerFullChargeEffect();

	// 現在が攻撃中かどうか。コンボ入力やTimeline表示に使う。
	bool IsAttackState() const;

	// Active中の武器根元・先端・前フレームからの軌跡をカプセルとして命中判定する。
	void UpdateAttackHitDetection();

	// 攻撃中だけ、時間カーブに従って少し前進する。
	void UpdateAttackMove();
	void FinishAttackActiveFrame();
	float GetAttackMotionNormalized(float* recoveryRate = nullptr) const;
	float GetAttackRecoveryTimeAtPose(float sourcePose) const;
	float GetAttackVisualMotionNormalized(float& recoveryRate);
	AnimationTransition::Trim GetComboPairCut(int from, int to) const;
	float GetAttackMotionStartNormalized() const;
	float GetAttackRecoveryMotionNormalized(float recoveryRate) const;
	float GetAttackTravelLimit(int step) const;
	float EvaluateAttackTravelProgress(float motionTime, float swingProgress) const;

	// 攻撃開始から終了までの経過フレームを返す。
	int GetAttackElapsedFrames() const;
	float GetAttackElapsedSeconds() const;

	// 0.0～1.0の攻撃時間から、前進の強さを返す。

	// 回避状態へ入り、カメラ前方向へ座標を移動する。
	void StartDodge();

	// 回避中の位置補間を更新する。
	void UpdateDodgeMove();
	void UpdateTargetLock();
	void ClearTargetLock();
	bool HasLockOnLineOfSight(
		const Enemy& enemy,
		DirectX::SimpleMath::Vector3* hitPosition = nullptr,
		std::string* hitName = nullptr) const;
	bool TryCalculateLockOnScore(
		const Enemy& enemy,
		const Camera& camera,
		float maxDistance,
		float maxAngleDeg,
		float& score,
		float& distance,
		float& angleDeg,
		float& heightDifference) const;
	void UpdateHitKnockback();

	// 秒数を60FPS基準のフレーム数に変換する。
	int SecondsToFrames(float seconds) const;

	// 現在アクションの全体フレーム数。Timeline表示で使う。
	int GetCurrentActionTotalFrames() const;

	// 現在の移動/アクション状態から、再生したいアニメーションクリップ名を決める。
	const char* SelectAnimationClipName() const;

	// 現在状態に合わせてアニメーションクリップを切り替え、再生時間を進める。
	void UpdateAnimation(float poseDeltaTime = -1.0f, bool contactsOnly = false, bool advanceGait = false);
    bool GetWeaponBlade(WeaponContact::Blade& blade) const;
    bool UpdateWeaponWallContact();
    void StartWeaponRecoil(const SurfaceCollision::Hit& contact);
    float m_WeaponRecoilElapsed=-1,m_WeaponRecoilDuration=.32f;
    int m_WeaponRecoilAttackStep=1; // Preserve interrupted strike before resetting gameplay attack state.
    double m_WeaponRecoilAttackExpires=-1;
    WeaponContact::Blade m_PreviousContactBlade;
    bool m_PreviousContactBladeValid=false;
    unsigned m_WeaponWallEvents=0;
    DirectX::SimpleMath::Vector3 m_LastWeaponContact{},m_LastWeaponContactNormal{};
    float m_WeaponImpactAge=.2f;
    DirectX::SimpleMath::Vector3 m_WeaponImpactDirection{};
	void UpdateFootstepAndActionAudio();
	void TriggerFootstep(bool running, const char* footName, float normalizedTime);
	void EmitActionNoise(EnemyNoiseType type, float radius);
	void EmitAttackNoise();

public:
    bool UsesMainMotionSet() const {return m_UseMainMotionSet;}
    int GetLoadedAnimationSourceMode() const {return m_AnimatedMesh.GetClipSourcePath("Idle").find("PlayerOriginal20261010/")!=std::string::npos?1:0;}
    const std::string& GetAnimationSourcePath(const std::string& clip) const {return m_AnimatedMesh.GetClipSourcePath(clip);}
    const std::string& GetAnimationSourcePath() const {return m_AnimatedMesh.GetClipSourcePath(m_AnimatedMesh.GetCurrentClipName());}
	// Explicit model selection; reload on next scene entry to preserve gameplay state.
	bool UsesHunterMotionV2() const { return m_UseHunterMotionV2; }
	// モデル読み込みと初期位置の設定。
	void Init() override;
	// Evaluate the initial render pose without input, movement, AI, SE or time advancement.
	void PrepareForFirstDraw();
	void ResumeFromControlsHelp(bool preserveBufferedInput = false);

	// 入力、移動、ジャンプ、向き追従、将来用アニメーション更新を行う。
	void Update() override;

	// 現在の位置/回転/モデル軸補正をワールド行列にして描画する。
	void Draw(Camera* cam) override;
    void DrawAttackMotionBlur(Camera* cam, bool paused, bool frozen);
    int GetAttackMotionBlurSwordSegments() const { return m_AttackMotionBlur.SwordSegments(); }
    bool IsAttackMotionBlurBodyVisible() const { return m_AttackMotionBlur.BodyVisible(); }
    DirectX::SimpleMath::Matrix GetRenderWorld() const;
    CpuSkinnedMesh* GetBloodMesh();

	// 所有している描画リソースを解放する。
	void Uninit() override;

	// Debug Stage traversal only. Release gameplay never calls this entry point.
	void SetDebugPosition(const DirectX::SimpleMath::Vector3& position);
	void SetSpawnTransform(const DirectX::SimpleMath::Vector3& position, float yawRadians);
	void SetDebugPositionPreserveTargetLock(const DirectX::SimpleMath::Vector3& position);

	// カメラがプレイヤーを追うために現在位置を返す。
	DirectX::SimpleMath::Vector3 GetPosition() const;
	DirectX::SimpleMath::Vector3 GetModelPosition() const;
	DirectX::SimpleMath::Vector3 GetRootBonePosition() const;
	DirectX::SimpleMath::Vector3 GetRootBoneModelLocalPosition() const;
	const char* GetRootBoneName() const;

	// HUD表示用の現在HP。
	float GetHp() const;
	unsigned int GetSuccessfulParries() const { return m_SuccessfulParries; }
	unsigned int GetDamageTakenCount() const { return m_DamageTakenCount; }
	bool IsAlive() const;

	// HUD表示用の現在スタミナ。
	float GetStamina() const;
    const ActionFeedback::Notice& GetActionNotice() const {return m_ActionNotice;}

	// 敵攻撃の実経路からHP、Hitアニメーション、攻撃元と逆方向のノックバックを開始する。
	void ApplyDamage(float damage, const DirectX::SimpleMath::Vector3& attackerPosition);
    PlayerDefense::Result ReceiveEnemyAttack(float damage,const DirectX::SimpleMath::Vector3& attackerPosition);
    void SetParriedEnemy(Enemy* enemy);
    PlayerDefense::Reason GetLastDefenseReason() const { return m_LastDefenseReason; }

	// HUD表示用の現在アクション状態。
	PlayerActionState GetActionState() const;

	// Timeline表示用の現在アクション名。
	const char* GetActionName() const;

	// Timeline表示用の現在アクション経過フレーム。
	int GetActionFrame() const;
    float GetActionPhaseSeconds() const {return m_ActionPhaseElapsedSec;}

	// Timeline表示用の現在アクション全体フレーム。
	int GetActionTotalFrames() const;

	// Timeline表示用の正規化時間。0.0～1.0で現在位置を表す。
	float GetActionNormalizedTime() const;

	// Debug表示用。攻撃判定が出ているフレームかどうか。
	bool IsAttackActiveFrame() const;

	// Debug表示用。回避無敵として扱うフレームかどうか。
	bool IsInvincibleFrame() const;

	// Debug描画用。プレイヤーが向いている水平方向を返す。
	DirectX::SimpleMath::Vector3 GetForwardXZ() const;

	// Debug描画用。現在の攻撃判定の横幅を返す。
	float GetAttackDebugRadius() const;

	// Debug描画用。現在の攻撃判定の前方距離を返す。
	float GetAttackDebugRange() const;
	DirectX::SimpleMath::Vector3 GetAttackBladeRoot() const;
	DirectX::SimpleMath::Vector3 GetAttackBladeTip() const;
	DirectX::SimpleMath::Vector3 GetPreviousAttackBladeRoot() const;
	DirectX::SimpleMath::Vector3 GetPreviousAttackBladeTip() const;
	bool IsAttackHitWindowActive() const;

	// Debug描画用。回避補間中かどうかを返す。
	bool IsDodging() const;

	// Debug描画用。回避の移動割合を0.0～1.0で返す。
	float GetDodgeNormalizedTime() const;

	// Debug表示用。水平方向の現在速度の大きさを返す。
	float GetCurrentSpeed() const;

	// Debug表示用。水平方向の現在速度ベクトルを返す。
	DirectX::SimpleMath::Vector3 GetMoveVelocity() const;

	// Debug表示用。直前フレームの速度変化量を返す。
	DirectX::SimpleMath::Vector3 GetMoveAcceleration() const;

	// Debug表示用。現在WASDで入力している方向を返す。
	DirectX::SimpleMath::Vector3 GetInputDirection() const;

	// Debug表示用。WASDの横入力を返す。
	float GetRawMoveInputX() const;

	// Debug表示用。WASDの前後入力を返す。
	float GetRawMoveInputZ() const;

	// Debug表示用。移動計算に使ったカメラ前方向を返す。
	DirectX::SimpleMath::Vector3 GetDebugCameraForward() const;

	// Debug表示用。移動計算に使ったカメラ右方向を返す。
	DirectX::SimpleMath::Vector3 GetDebugCameraRight() const;

	// Debug表示用。プレイヤーが目指している移動方向を返す。
	DirectX::SimpleMath::Vector3 GetTargetDirection() const;
	DirectX::SimpleMath::Vector3 GetMoveDirection() const;

	// Debug表示用。入力から作った目標速度を返す。
	DirectX::SimpleMath::Vector3 GetTargetVelocity() const;

	// Debug表示用。地面に接しているかどうかを返す。
	bool IsGrounded() const;

	// Debug表示用。ジャンプ中の上下速度を返す。
	float GetVerticalVelocity() const;
	PlayerJumpState GetJumpState() const;
	const char* GetJumpPhaseName() const;
	float GetJumpNormalizedTime() const;
	float GetLastLandingSpeed() const;

	// Debug表示用。現在向きと目標向きの角度差を度数で返す。
	float GetTurnAngleDegrees() const;

	// Debug表示用。Shiftによる走り入力中かどうかを返す。
	bool IsRunInput() const;

	// Debug表示用。Reverse Turnの角度・選択中の速度・直近計測値を返す。
	DirectX::SimpleMath::Vector3 GetVelocityDirection() const;
	float GetInputVelocityAngleDegrees() const;
	float GetFacingInputAngleDegrees() const;
	float GetCurrentTurnSpeed() const;
	float GetCurrentAccelerationRate() const;
	float GetCurrentDecelerationRate() const;
	bool IsReverseTurn() const;
	float GetReverseTurnElapsedSeconds() const;
	float GetReverseTurnStartSpeed() const;
	float GetReverseTurnMinimumSpeed() const;
	float GetReverseTurnFacingCompleteSeconds() const;
	float GetReverseTurnReacceleratedSeconds() const;
	float GetMoveInputMagnitude() const;
	bool IsMovementStarting() const;
	bool IsMovementStopping() const;
	float GetStartTargetSpeed() const;
	float GetStartHalfSpeedSeconds() const;
	float GetStartNinetySpeedSeconds() const;
	float GetStopStartSpeed() const;
	float GetStopHalfSpeedSeconds() const;
	float GetStopCompleteSeconds() const;

	// Debug表示用。攻撃前進カーブの現在値を返す。
	float GetAttackMoveValue() const;

	// Debug表示用。攻撃中に実際に前進した距離を返す。
	float GetCurrentAttackMoveDistance() const;
	float GetCurrentAttackMoveTargetDistance() const;
	int GetAttackStep() const; // Attack identity used by motion and tuning.
	bool IsParryFollowUpPlaying() const { return m_ParryFollowUpActive && IsAttackState(); }
	bool IsParryRiposteReady() const { return m_ActionState == PlayerActionState::Idle && CanStartParryRiposte(); }
	bool IsParryRipostePlaying() const { return m_ParryRiposteActive && IsAttackState(); }
	int GetComboStage() const;
	int GetNextComboAttack() const;
	bool IsComboInputBuffered() const;
	void ClearBufferedControlInput();
	void BufferGuardPressDuringHitStop();
	float GetCurrentComboAcceptStartRate() const;
	float GetCurrentComboAcceptEndRate() const;
	float GetCurrentComboTransitionRate() const;
	bool IsChargingAttack() const;
	ChargeAttackPhase GetChargeAttackPhase() const;
	const char* GetChargeAttackPhaseName() const;
	float GetCurrentChargeTimeSec() const;
	float GetAttackChargeRatio() const;
	float GetAttackChargePowerRatio() const;
	bool IsCurrentAttackFullCharged() const;
	float GetCurrentAttackDamageMultiplier() const;
	bool IsFullChargeEffectActive() const;
	float GetFullChargeEffectNormalizedTime() const;

	// Debug表示用。ボーンアニメーション描画が有効かどうかを返す。
	bool IsAnimationMeshEnabled() const;

	// Debug表示用。実際に再生しているクリップ名を返す。
	const char* GetCurrentAnimationClipName() const;

	// Debug表示用。現在クリップの再生秒数を返す。
	float GetAnimationTimeSeconds() const;

	// Debug表示用。現在クリップ全体の秒数を返す。
	float GetAnimationDurationSeconds() const;
	float GetAnimationPlaybackRate() const;
	float GetAnimationNormalizedTime() const;
	unsigned int GetFootstepEventCount() const;
	const char* GetLastFootContact() const;
	float GetLastFootstepNormalizedTime() const;
	const char* GetAnimationPhaseName() const;
	float GetAnimationPhaseSpeedMultiplier() const;

	// 攻撃調整ImGui用。Preview中は移動・判定・SE・スタミナ消費を行わず、Poseだけを評価する。
	void SetAttackAnimationPreview(
		bool enabled,
		int attackStep = 1,
		bool charged = false,
		float elapsedSec = 0.0f,
		float releaseSec = 0.0f);
	bool IsAttackAnimationPreviewEnabled() const;
    // Workshop-only actor: never added to the scene's combat object list.
    void InitWorkshopPreview(int model,const PlayerPoseAnimation::Clip& clip);
    float GetAttackPreviewSourcePosition(int step,bool charged,float seconds,float release) const
    {return CalculateAttackPreviewPoseNormalized(step,charged,seconds,release);}
	bool UsesChargeDrawback() const;
	bool UsesAttack1FullBody() const;
	float GetAttack1RaiseProgress(float normalizedTime, float* rate = nullptr) const;
	float GetAttack1RaisePlaybackRate() const;
	float GetAttack1BodyTwist() const { return m_AttackBodyTwist; }
	struct Attack1LegDebug
	{
		bool Valid = false;
		DirectX::SimpleMath::Vector3 Pelvis, Hip[2], Knee[2], Ankle[2], Contact[2];
		bool Supporting[2] = {};
		float Flex[2] = {}, ForwardSeparation = 0;
		float RightStride = 0, ActorTravel = 0;
	};
	Attack1LegDebug GetAttack1LegDebug() const;
    bool IsRecoveryFootPlanted(int side) const {return m_AnimatedMesh.IsFootPlantAdjusted(side);}
	float GetChargePreviewStartupSeconds(float releaseSeconds) const;
    float GetEffectiveAttackRecoverySeconds(int step) const {return GetAttackRecoverySec(step);}
    float GetEffectiveAttackStartupSeconds(int step) const {return GetAttackAnticipationSec(step);}
    float GetEffectiveAttackSwingSeconds(int step) const {return GetAttackActiveSec(step);}
    float GetAttackPreviewStartupSeconds(int step, bool charged, float release) const;
    float GetAttackPreviewRaiseSeconds() const { return GetAttackStartupSeconds(1, true); }
    float GetAttackPreviewRecoverySeconds(int step,bool charged,float release) const;
    float GetAttackPreviewEventSeconds(int step,bool charged,float release,float originalRate) const;
	float GetChargeDrawbackAmount() const { return m_CurrentDrawbackAmount; }
	// Seconds from attack start; uses the same pose mapping as gameplay collision.
	void GetAttackPreviewHitWindowSeconds(int attackStep, bool charged, float releaseSec,
		float& beginSec, float& endSec) const;

	// Debug表示用。現在のアニメーション遷移率を0.0～1.0で返す。
	float GetAnimationBlendRate() const;
	float GetAnimationBlendDurationSeconds() const;
	const char* GetPreviousAnimationClipName() const;
	const char* GetAnimationCrossFadeMethodName() const;

	// Hit FBXからIdleへの遷移を実機確認するためのDebug入口。
	void TriggerDebugHitReaction();
	bool IsTargetLocked() const;
	Enemy* GetLockOnTarget() const;
	float GetTargetLockDistance() const;
	float GetTargetLockViewAngleDegrees() const;
	PlayerLockOnState GetLockOnState() const;
	const char* GetLockOnStateName() const;
	bool IsLockOnTargetVisible() const;
	bool IsLockOnTargetInCamera() const;
	bool IsLockOnTargetInFrontOfCamera() const;
	bool IsLockOnTargetOccluded() const;
	bool IsLockOnHpBarVisible() const;
	// Enemy頭上HP表示でもLockOnと同じPlayer基準LOS判定を再利用する。
	bool IsEnemyVisibleForHud(
		const Enemy& enemy,
		DirectX::SimpleMath::Vector3* hitPosition = nullptr,
		std::string* hitName = nullptr) const;
	float GetLockOnOcclusionElapsedSeconds() const;
	float GetLockOnScore() const;
	float GetTargetLockHeightDifference() const;
	DirectX::SimpleMath::Vector3 GetLockOnRayStart() const;
	DirectX::SimpleMath::Vector3 GetLockOnRayEnd() const;
	DirectX::SimpleMath::Vector3 GetLockOnRayHit() const;
	const std::string& GetLockOnRayHitName() const;
	DirectX::SimpleMath::Vector3 GetLastHitAwayDirection() const;

	// Debug表示用。最後のスキニング姿勢が描画に使えたかを返す。
	bool IsAnimationPoseDrawable() const;

	// Debug表示用。姿勢が崩れた時に元姿勢へ戻したかを返す。
	bool DidAnimationUseBasePoseFallback() const;

	// Debug表示用。元姿勢とスキニング後姿勢の大きさ確認に使う。
	float GetAnimationBaseDiagonal() const;
	float GetAnimationSkinnedDiagonal() const;

	// Debug表示用。スキニング後の中心が元姿勢からどれだけ動いたかを返す。
	float GetAnimationCenterMove() const;

	// Debug表示用。現在使っているスキニング行列モードを返す。
	int GetAnimationSkinningMatrixMode() const;

	// Debug表示用。現在クリップのチャンネル数と、モデル階層に一致した数を返す。
	size_t GetAnimationClipChannelCount() const;
	size_t GetAnimationClipMatchedChannelCount() const;

	// Debug表示用。モデルが持つボーン数を返す。
	size_t GetAnimationBoneCount() const;
	size_t GetAnimationVertexCount() const;
	size_t GetAnimationIndexCount() const;
	size_t GetAnimationSubsetCount() const;
	size_t GetAnimationMaterialCount() const;
	size_t GetAnimationTextureCount() const;
	const char* GetAnimationModelKindName() const;
};
