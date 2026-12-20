#include "BloodEffect.h"
#include "PlayerModelAssets.h"
#include "WeaponContactEffect.h"
#include "HunterPlayer.h"
#include "WalkAttackConnection.h"
#include "MotionConnection.h"
#include "development/AttackResponseMetrics.h"
#include "Application.h"
#include "DebugTuningOverlay.h"
#include "Enemy.h"
#include "FieldGround.h"
#include "Game.h"
#include "GameTuning.h"
#include "Renderer.h"
#include "PlayerWeaponAttachment.h"
#include "PlayerTurning.h"
#include "PlayerCombo.h"
#include "ActionTimeWindow.h"
#include "LocomotionPhase.h"
#include "PlayerLocomotion.h"
#include "SwordImpactShake.h"
#include "Input.h"
#include "development/PerformanceProfiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <cfloat>
#if defined(_DEBUG)
#include <iostream>
#endif

using namespace DirectX::SimpleMath;

namespace
{
	// 0 degrees: 0 sec, 90 degrees: 0.1 sec, 180 degrees: 0.2 sec.
	constexpr float AttackTurnMaxDelaySec = 0.2f;
	float AttackTurnSeconds(float delta)
	{
		const float t = std::clamp(std::fabs(std::remainder(delta, DirectX::XM_2PI)) / DirectX::XM_PI, 0.0f, 1.0f);
		return AttackTurnMaxDelaySec * t * t * (3.0f - 2.0f * t);
	}

	bool IsBehindEnemy(const Vector3& playerPosition, const Enemy& enemy)
	{
		Vector3 fromEnemy = playerPosition - enemy.GetPosition();
		fromEnemy.y = 0.0f;
		if (fromEnemy.LengthSquared() <= 0.0001f) return false;
		fromEnemy.Normalize();
		return enemy.GetForwardXZ().Dot(fromEnemy) <= -0.65f;
	}

	const char* AttackClipName(int step)
	{
		return PlayerCombo::ClipName(step);
	}

	const AnimationPhaseTuning& GetAnimationPhaseTuning(
		const char* clipName,
		const AnimationTuning& animation)
	{
		if (std::strcmp(clipName, "Walk") == 0) return animation.WalkPhase;
		if (std::strcmp(clipName, "Run") == 0) return animation.RunPhase;
		if (std::strcmp(clipName, "Jump") == 0) return animation.JumpPhase;
		if (std::strcmp(clipName, "Attack01") == 0) return animation.Attack1Phase;
		if (std::strcmp(clipName, "Attack02") == 0) return animation.Attack2Phase;
		if (std::strcmp(clipName, "Attack03") == 0) return animation.Attack3Phase;
		if (std::strncmp(clipName, "Dodge", 5) == 0) return animation.DodgePhase;
		if (std::strcmp(clipName, "Hit") == 0) return animation.HitPhase;
		if (std::strcmp(clipName, "Death") == 0) return animation.DeathPhase;
		return animation.IdlePhase;
	}

	bool IsLocomotionClipName(const std::string& clipName)
	{
		return clipName == "Idle" || clipName == "Walk" || clipName == "Run" || clipName.starts_with("Strafe") || clipName.starts_with("Backward");
	}

	bool IsAttackClipName(const std::string& clipName)
	{
		return clipName == "Attack01" || clipName == "Attack02" || clipName == "Attack03";
	}

	bool IsDodgeClipName(const std::string& clipName)
	{
		return clipName == "DodgeForward" || clipName == "DodgeBack" ||
			clipName == "DodgeLeft" || clipName == "DodgeRight";
	}

	float GetAnimationPhaseSpeedMultiplier(
		const char* clipName,
		float normalizedTime,
		const AnimationTuning& animation)
	{
		const AnimationPhaseTuning& phase = GetAnimationPhaseTuning(clipName, animation);
		const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		const float bEnd = std::clamp(phase.BEnd, aEnd + 0.01f, 0.99f);
		const float aSpeed = std::clamp(phase.ASpeed, 0.10f, 4.0f);
		const float bSpeed = std::clamp(phase.BSpeed, 0.10f, 4.0f);
		const float cSpeed = std::clamp(phase.CSpeed, 0.10f, 4.0f);
		// 個別速度で配分を変えつつ、クリップ全体の完走時間は元の基準を維持する。
		const float durationNormalizer =
			aEnd / aSpeed +
			(bEnd - aEnd) / bSpeed +
			(1.0f - bEnd) / cSpeed;
		const float phaseSpeed = normalizedTime < aEnd ? aSpeed : normalizedTime < bEnd ? bSpeed : cSpeed;
		return std::clamp(phaseSpeed * durationNormalizer, 0.10f, 4.0f);
	}

	// Enemy Attackと同じカーブ。速度を変えても0と1の終端を維持するため、
	// ゲーム側のStartup時間・攻撃判定・コンボ受付をずらさない。
	float ShapeAttackPhaseProgress(float progress, float speed)
	{
		return AnimationTransition::AttackPhaseProgress(progress, speed);
	}

    float ShapeAttackRecoveryProgress(float progress, float speed, bool settleTail)
    {
        const float t=std::clamp(progress,0.f,1.f);
        // The speed<1 power curve accelerates without bound at its endpoint.
        // Preserve C through 85% (including the ordinary combo exit), then
        // match its value/tangent and arrive at finite slope 1. A zero arrival
        // slope moved too much recovery into the middle and sped up the sword.
        // For speed<=1 both tangents/remaining-distance are <=1: monotone.
        // At speed=1 this is the original linear curve; faster curves stay intact.
        constexpr float join=.85f;
        if(!settleTail || t<=join || t>=1.f || speed>=1.f)
            return ShapeAttackPhaseProgress(t,speed);
        const float start=ShapeAttackPhaseProgress(join,speed);
        const float tangent=speed*(1.f-start);
        const float u=(t-join)/(1.f-join),u2=u*u,u3=u2*u;
        return std::clamp((2*u3-3*u2+1)*start+(u3-2*u2+u)*tangent+(-2*u3+3*u2)+(u3-u2)*(1.f-join),0.f,1.f);
    }

	const char* GetAnimationPhaseName(
		const char* clipName,
		float normalizedTime,
		const AnimationTuning& animation)
	{
		const AnimationPhaseTuning& phase = GetAnimationPhaseTuning(clipName, animation);
		const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		const float bEnd = std::clamp(phase.BEnd, aEnd + 0.01f, 0.99f);
		return normalizedTime < aEnd ? "Phase A" : normalizedTime < bEnd ? "Phase B" : "Phase C";
	}

	// 角度を -π ～ +π に収めるための一周分の値。
	constexpr float TwoPi = DirectX::XM_2PI;

	// 角度差を短い方向で扱うための正規化。
	// 359度から0度へ回る時に遠回りしない。
	float NormalizeRadian(float value)
	{
		while (value > DirectX::XM_PI) value -= TwoPi;
		while (value < -DirectX::XM_PI) value += TwoPi;
		return value;
	}

	// 値を目標値へ一定量だけ近づける。
	// 速度や旋回を一瞬で変えず、加速/減速の理由を残すために使う。
	float MoveToward(float current, float target, float maxDelta)
	{
		const float diff = target - current;
		if (std::fabs(diff) <= maxDelta)
		{
			return target;
		}

		return current + (diff > 0.0f ? maxDelta : -maxDelta);
	}

	// ベクトルを目標ベクトルへ一定距離だけ近づける。
	// 180度入力を受けても速度方向が急反転しないようにする。
	Vector3 MoveVectorToward(const Vector3& current, const Vector3& target, float maxDelta)
	{
		Vector3 diff = target - current;
		const float distance = diff.Length();
		if (distance <= maxDelta || distance <= 0.0001f)
		{
			return target;
		}

		diff /= distance;
		return current + diff * maxDelta;
	}

	// 水平Velocityの速さを保ったまま、方向だけを短い角度ずつ入力方向へ回す。
	// Reverse Turnで一度0速にしてから旋回する見た目を避けるために使う。
	Vector3 RotateHorizontalDirectionToward(
		const Vector3& currentDirection,
		const Vector3& targetDirection,
		float maxRadians)
	{
		const float currentYaw = static_cast<float>(std::atan2(currentDirection.x, currentDirection.z));
		const float targetYaw = static_cast<float>(std::atan2(targetDirection.x, targetDirection.z));
		const float yaw = currentYaw + MoveToward(
			0.0f, NormalizeRadian(targetYaw - currentYaw), (std::max)(0.0f, maxRadians));
		return Vector3(std::sin(yaw), 0.0f, std::cos(yaw));
	}

	// 向きベクトルをYaw角へ変換する。
	float DirectionToYaw(const Vector3& direction)
	{
		return static_cast<float>(std::atan2(direction.x, direction.z));
	}

	// Yを除いた2方向の角度差。長さがほぼ0の時は反転判定を行わない。
	float HorizontalAngleDegrees(const Vector3& first, const Vector3& second)
	{
		Vector3 a(first.x, 0.0f, first.z);
		Vector3 b(second.x, 0.0f, second.z);
		if (a.LengthSquared() <= 0.0001f || b.LengthSquared() <= 0.0001f) return 0.0f;
		a.Normalize();
		b.Normalize();
		const float dot = std::clamp(a.Dot(b), -1.0f, 1.0f);
		return DirectX::XMConvertToDegrees(std::acos(dot));
	}

	float Smooth01(float value)
	{
		const float t = std::clamp(value, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// Thresholdを跨いだフレーム内の時刻を線形補間し、30/60FPSの計測量子化を抑える。
	float InterpolateThresholdTime(
		float frameEndTime, float deltaTime,
		float beforeValue, float afterValue, float threshold)
	{
		const float difference = afterValue - beforeValue;
		if (std::abs(difference) <= 0.000001f) return frameEndTime;
		const float frameRate = std::clamp((threshold - beforeValue) / difference, 0.0f, 1.0f);
		return (std::max)(0.0f, frameEndTime - deltaTime + deltaTime * frameRate);
	}

	Vector3 ClosestPointOnSegment(const Vector3& point, const Vector3& start, const Vector3& end)
	{
		const Vector3 segment = end - start;
		const float lengthSquared = segment.LengthSquared();
		if (lengthSquared <= 0.000001f) return start;
		const float rate = std::clamp((point - start).Dot(segment) / lengthSquared, 0.0f, 1.0f);
		return start + segment * rate;
	}

	float LocomotionPlaybackRate(
		float currentSpeed,
		float referenceSpeed,
		float minimumRate,
		float normalRate,
		float maximumRate)
	{
		minimumRate = std::clamp(minimumRate, 0.1f, 3.0f);
		normalRate = std::clamp(normalRate, minimumRate, 3.0f);
		maximumRate = std::clamp(maximumRate, normalRate, 3.0f);
		const float speedRatio = currentSpeed / (std::max)(referenceSpeed, 0.01f);
		if (speedRatio <= 1.0f)
		{
			return minimumRate + (normalRate - minimumRate) * Smooth01(speedRatio);
		}

		// 調整中の慣性や速度変更で基準速度を超えた時も、1.5倍でMaxに到達する緩やかな変化にする。
		const float overSpeedRate = Smooth01((speedRatio - 1.0f) / 0.5f);
		return normalRate + (maximumRate - normalRate) * overSpeedRate;
	}

	bool HasKeyboardMovementInput()
	{
		return !DebugTuningOverlay::WantsKeyboardCapture() &&
			(Input::GetKeyPress(VK_W) || Input::GetKeyPress(VK_A) ||
			 Input::GetKeyPress(VK_S) || Input::GetKeyPress(VK_D));
	}

	// Walk / RunはPlayer実速度から最終再生倍率を作る。極端な早送り・スローはMin / Normal / Maxで防ぐ。
	float AnimationSpeedForClip(const char* clipName, float currentSpeed)
	{
		const AnimationTuning& animation = GameTuning::Animation();
		const PlayerTuning& player = GameTuning::Player();
		if (std::strcmp(clipName, "Walk") == 0)
		{
			return LocomotionPlaybackRate(
				currentSpeed, player.WalkSpeed,
				animation.WalkSpeedMin, animation.WalkSpeedNormal, animation.WalkSpeedMax);
		}
		if (std::strcmp(clipName, "Run") == 0)
		{
			return LocomotionPlaybackRate(
				currentSpeed, player.RunSpeed,
				animation.RunSpeedMin, animation.RunSpeedNormal, animation.RunSpeedMax);
		}
		if (std::strcmp(clipName, "Jump") == 0) return animation.JumpSpeed;
		if (std::strcmp(clipName, "Attack01") == 0) return animation.Attack1Speed;
		if (std::strcmp(clipName, "Attack02") == 0) return animation.Attack2Speed;
		if (std::strcmp(clipName, "Attack03") == 0) return animation.Attack3Speed;
		if (std::strncmp(clipName, "Dodge", 5) == 0) return animation.DodgeSpeed;
		if (std::strcmp(clipName, "Hit") == 0) return 1.0f;
		if (std::strcmp(clipName, "Death") == 0) return 1.0f;
		return animation.IdleSpeed;
	}
}

void Player::Init()
{
    m_DefensePhase=PlayerDefense::Phase::None;m_DefenseTime=m_GuardAge=m_GuardRearm=m_JustCounterRemaining=0;
    m_CounterBuffer=-1;m_DefenseSwingSoundPlayed=false;
    m_ParryFollowUpActive = false;
    m_ParryRiposteActive=false;m_ParriedEnemy=nullptr;m_ParryRiposteConsumed=false;
    m_ParryGuardReleaseRequired=false;m_ParryAttackExpires=m_ParryAttackAfter=-1;
    m_HasPendingParryStun = false;
    m_WeaponRecoilElapsed=-1;m_WeaponRecoilAttackExpires=-1;m_PreviousContactBladeValid=false;m_WeaponWallEvents=0;
    m_WeaponImpactAge=.2f;m_WeaponImpactDirection={};
	// 先にモデルを読み込み、描画に必要なメッシュ/マテリアル/テクスチャを用意する。
	LoadPlayerModel();
	LoadWeaponModel();
    m_AttackMotionBlur.Initialize();

	// Playerを原点に立たせる。Yは地面高さとして扱う。
	m_Position = Vector3(0.0f, 0.0f, 0.0f);

	// 初期向きはカメラ初期値と合わせる。モデル自体の軸ズレはDraw側で別に補正する。
	m_Rotation = Vector3(0.0f, DirectX::XM_PI, 0.0f);
	m_Scale = Vector3::One * GameTuning::Player().ModelScale;
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_InputDirection = Vector3::Zero;
	m_RawMoveInputX = 0.0f;
	m_RawMoveInputZ = 0.0f;
	m_DebugCameraForward = Vector3(0.0f, 0.0f, 1.0f);
	m_DebugCameraRight = Vector3(1.0f, 0.0f, 0.0f);
	m_TargetDirection = Vector3(0.0f, 0.0f, 1.0f);
	m_TargetVelocity = Vector3::Zero;
	m_CurrentSpeed = 0.0f;
	m_IsRunInput = false;
	m_ControllerRunLatched = false;
	m_IsReverseTurn = false;
	m_ReverseStartedInGait = false;
	m_MainTurnActive=false;m_MainTurnElapsed=0;m_MainTurnTarget=nullptr;m_MainTurnClip.clear();
	m_InputVelocityAngleDeg = 0.0f;
	m_CurrentTurnSpeed = 0.0f;
	m_CurrentAccelerationRate = 0.0f;
	m_CurrentDecelerationRate = 0.0f;
	m_ReverseTurnMeasurementActive = false;
	m_ReverseTurnElapsedSec = 0.0f;
	m_ReverseTurnStartSpeed = 0.0f;
	m_ReverseTurnMinimumSpeed = 0.0f;
	m_ReverseTurnFacingCompleteSec = -1.0f;
	m_ReverseTurnReacceleratedSec = -1.0f;
	m_ReverseTurnTargetSpeed = 0.0f;
	m_MoveInputMagnitude = 0.0f;
	m_IsMovementStarting = false;
	m_IsMovementStopping = false;
	m_StartElapsedSec = 0.0f;
	m_StartTargetSpeed = 0.0f;
	m_StartHalfSpeedSec = -1.0f;
	m_StartNinetySpeedSec = -1.0f;
	m_StopElapsedSec = 0.0f;
	m_StopStartSpeed = 0.0f;
	m_StopHalfSpeedSec = -1.0f;
	m_StopCompleteSec = -1.0f;
	m_LocomotionRunLatched = false;
	m_VerticalVelocity = 0.0f;
	m_IsGrounded = true;
	m_JumpState = PlayerJumpState::Grounded;
	m_JumpPhaseElapsedSec = 0.0f;
	m_LastLandingSpeed = 0.0f;
	m_JumpAnimationRestartPending = false;
	m_Hp = GameTuning::Action().MaxHp;
	m_SuccessfulParries = 0;
	m_DamageTakenCount = 0;
	m_Stamina = GameTuning::Action().MaxStamina;
    m_ActionNotice.Clear();
	m_PendingAttackStaminaCost = 0.0f;
	m_AttackStaminaSwingStarted = false;
	m_StaminaRecoveryElapsedSec = 0.0;
	m_ActionState = PlayerActionState::Idle;
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_AttackStep = 0;
	m_ComboInputBuffered = false;
	m_AttackAnimationPreviewEnabled = false;
	m_AttackAnimationPreviewStep = 1;
	m_AttackAnimationPreviewCharged = false;
	m_AttackAnimationPreviewElapsedSec = 0.0f;
	m_AttackAnimationPreviewReleaseSec = 0.0f;
	ResetAttackChargeState();
	m_AttackHitTargets.clear();
	m_AttackBladeRoot = m_Position;
	m_AttackBladeTip = m_Position;
	m_PreviousAttackBladeRoot = m_Position;
	m_PreviousAttackBladeTip = m_Position;
	m_AttackBladeSampleValid = false;
	m_AttackHitWindowActive = false;
	m_AttackNoiseEmitted = false;
	m_AttackDirection = Vector3(0.0f, 0.0f, 1.0f);
	m_AttackMoveValue = 0.0f;
	m_CurrentAttackMoveDistance = 0.0f;
	m_DodgeStartPosition = m_Position;
	m_DodgeEndPosition = m_Position;
	m_DodgeDirection = Vector3(0.0f, 0.0f, 1.0f);
	m_DodgeAnimationClip = "DodgeForward";
	m_DodgeNoiseEmitted = false;
	m_DodgeSoundPlayed = false;
	m_LastFootstepClip.clear();
	m_PreviousFootstepNormalizedTime = 0.0f;
	m_FootstepEventCount = 0;
	m_LastFootContact = "None";
	m_LastFootstepNormalizedTime = 0.0f;
	m_NextFootstepVariation = -1;
	m_FootstepRandomState = 0xA341316Cu;
	m_LockOnTarget = nullptr;
	m_TargetLockDistance = 0.0f;
	m_TargetLockViewAngleDeg = 0.0f;
	m_LockOnState = PlayerLockOnState::None;
	m_LockOnTargetVisible = false;
	m_LockOnTargetInCamera = false;
	m_LockOnTargetInFrontOfCamera = false;
	m_LockOnOcclusionElapsedSec = 0.0f;
	m_LockOnScore = 0.0f;
	m_TargetLockHeightDifference = 0.0f;
	m_LockOnRayStart = m_Position;
	m_LockOnRayEnd = m_Position;
	m_LockOnRayHit = m_Position;
	m_LockOnRayHitName.clear();
	m_HitKnockbackStartPosition = m_Position;
	m_HitKnockbackEndPosition = m_Position;
	m_LastHitAwayDirection = Vector3(0.0f, 0.0f, -1.0f);
	m_HitAnimationRestartPending = false;
	m_DeathAnimationRestartPending = false;
    PrepareForFirstDraw();
}

void Player::PrepareForFirstDraw()
{
    const auto& tuning = GameTuning::Player();
    m_Scale = Vector3::One * (m_UseAnimatedMesh && tuning.UseAnimatedModel >= .5f ?
        (m_UseHunterMotionV2 ? 3.2f : tuning.AnimatedModelScale) : tuning.ModelScale);
    if (m_UseAnimatedMesh && tuning.UseAnimatedModel >= .5f)
    {
        m_AnimatedMesh.Play("Idle", true, 1, true, 0);
        UpdateAnimation(0);
    }
}

void Player::ResumeFromControlsHelp(bool preserveBufferedInput)
{
    if (!preserveBufferedInput) ClearBufferedControlInput();
    // Releases made while the menu owns input must not initiate a new swing.
    // Already requested short attacks and active swings retain their phase.
    if (m_ActionState == PlayerActionState::Attack1Anticipation &&
        m_AttackUsesChargeInput && !m_AttackReleaseRequested && !Input::IsAttackPhysicallyHeld())
    {
        m_ActionState = PlayerActionState::Idle;
        m_ActionFrame = 0; m_ActionPhaseElapsedSec = 0; m_AttackStep = 0;
        ResetAttackChargeState();
        m_AttackHitWindowActive = false; m_AttackBladeSampleValid = false;
    }
    else if (m_ActionState == PlayerActionState::Attack1Anticipation && m_AttackUsesChargeInput)
        m_ResumeChargeAfterHelp = true;
}

void Player::Update()
{
    m_ActionNotice.Tick(Application::GetDeltaTime());
    m_WeaponImpactAge=(std::min)(.2f,m_WeaponImpactAge+Application::GetDeltaTime());
	const int requestedModel = std::clamp(static_cast<int>(GameTuning::Player().UseTemporaryPlayerModel), 0, 2);
	const int requestedAnimationSource=GameTuning::Player().AnimationSourceMode>=.5f?1:0;
	const bool safeAnimationSwitch=m_ActionState==PlayerActionState::Idle && m_DefensePhase==PlayerDefense::Phase::None && !m_MainTurnActive && !m_AttackAnimationPreviewEnabled;
	if (requestedModel != m_LoadedPlayerModel || (requestedModel==0 && requestedAnimationSource!=m_LoadedAnimationSourceMode && safeAnimationSwitch))
	{
		LoadPlayerModel();
		LoadWeaponModel();
		// Never sweep a weapon between poses from different skeletons.
		m_AttackBladeSampleValid = false;
		m_LastFootstepClip.clear();
        m_WeaponRecoilElapsed=-1;m_WeaponRecoilAttackExpires=-1;m_PreviousContactBladeValid=false;
        m_WeaponImpactAge=.2f;m_WeaponImpactDirection={};
		m_PreviousFootstepNormalizedTime = 0.0f;
	}
	const auto& modelTuning = GameTuning::Player();
	m_Scale = Vector3::One * (m_UseAnimatedMesh && modelTuning.UseAnimatedModel >= 0.5f
		? (m_UseHunterMotionV2 ? 3.2f : modelTuning.AnimatedModelScale) : modelTuning.ModelScale);

	if (m_AttackAnimationPreviewEnabled)
	{
		m_MainTurnActive=false;
		// 調整Previewは本番の入力・移動・攻撃判定・スタミナ・SEを一切進めない。
		// World座標も固定し、UpdateAnimation内の本番と同じPose評価だけを実行する。
		m_MoveVelocity = Vector3::Zero;
		m_MoveAcceleration = Vector3::Zero;
		m_TargetVelocity = Vector3::Zero;
		m_CurrentSpeed = 0.0f;
		m_AttackHitWindowActive = false;
		UpdateAttackAnimationPreview();
		return;
	}

	if (!IsAlive())
	{
		m_MainTurnActive=false;
		++m_ActionFrame;
		m_ActionPhaseElapsedSec += Application::GetDeltaTime();
		m_MoveVelocity = Vector3::Zero;
		m_MoveAcceleration = Vector3::Zero;
		m_TargetVelocity = Vector3::Zero;
		m_CurrentSpeed = 0.0f;
		m_IsReverseTurn = false;
		m_ReverseStartedInGait = false;
		m_ReverseTurnMeasurementActive = false;
		m_CurrentTurnSpeed = 0.0f;
		m_CurrentAccelerationRate = 0.0f;
		m_CurrentDecelerationRate = 0.0f;
		m_IsMovementStarting = false;
		m_IsMovementStopping = false;
		UpdateAnimation();
		return;
	}
	m_ContactFrameStart = m_Position;
	m_ContactResolved = false;

	// E/R3での切り替えや距離・遮蔽の解除条件を、移動方向計算より先に更新する。
	UpdateTargetLock();

	// カメラ基準の前後左右を取得して、WASDをTPSらしい移動方向に変換する。
	Camera* camera = Game::GetInstance()->GetCamera();
	const Vector3 cameraForward = camera ? camera->GetForwardXZ() : Vector3(0.0f, 0.0f, 1.0f);
	const Vector3 cameraRight = camera ? camera->GetRightXZ() : Vector3(1.0f, 0.0f, 0.0f);

	// 読み取った移動意図を、アクションと歩行のどちらが使うか先に決める。
	const bool hasMovementInput = UpdateMove(cameraForward, cameraRight);

	// 攻撃、回避、スタミナ回復を更新する。
	UpdateAction();

	const bool gaitOwnsMovement = UsesMotionDrivenGait() &&
		m_ActionState == PlayerActionState::Idle && m_DefensePhase == PlayerDefense::Phase::None &&
		m_WeaponRecoilElapsed < 0.0f && m_InputDirection.LengthSquared() > .0001f;
	if (!gaitOwnsMovement) ResolveMovementContact();

	// プレイヤーの向きはカメラ方向ではなく、実際の移動目標方向へだけ追従する。
	// カメラを回しただけで身体が勝手に回ると、カメラ操作とキャラ操作の意味が混ざるため。
	const bool freeGroundFacing = hasMovementInput && !m_LockOnTarget &&
		m_ActionState == PlayerActionState::Idle && m_DefensePhase == PlayerDefense::Phase::None &&
		m_IsGrounded && m_JumpState == PlayerJumpState::Grounded;
	if (!freeGroundFacing)
	{
		m_IsReverseTurn = false;
		m_ReverseStartedInGait = false;
	}
    if(m_DefensePhase!=PlayerDefense::Phase::None || m_ParryFollowUpActive){
        m_TargetDirection=m_ParryDirection;
        m_Rotation.y=NormalizeRadian(DirectionToYaw(m_ParryDirection));
    }
	else if (UpdateMainTurnMotion(Application::GetDeltaTime()))
	{
        // The authored support-foot curve owns yaw only while this optional turn is active.
	}
	else if (IsAttackState())
	{
		// Blend yaw during the preparation clock shared by animation and hits.
		m_TargetDirection = m_AttackDirection;
		UpdateAttackFacing();
	}
	else if (m_WeaponRecoilElapsed>=0)
	{
		m_TargetDirection = m_AttackDirection;
		RotateToward(DirectionToYaw(m_AttackDirection));
	}
	else if (m_LockOnTarget && m_LockOnTargetVisible)
	{
		Vector3 toEnemy = m_LockOnTarget->GetPosition() - m_Position;
		toEnemy.y = 0.0f;
		if (toEnemy.LengthSquared() > 0.0001f)
		{
			toEnemy.Normalize();
            Vector3 facing=toEnemy;
            if(UsesMotionDrivenGait() && GameTuning::Animation().UseLocomotionBlendSpace < .5f &&
				m_ActionState==PlayerActionState::Idle &&
                m_DefensePhase==PlayerDefense::Phase::None && m_CurrentSpeed>.05f &&
                m_MoveVelocity.LengthSquared()>.0001f)
            {
                const Vector3 right(toEnemy.z,0,-toEnemy.x);
                const bool backward=PlayerLocomotion::BackwardTravel(m_MoveVelocity.Dot(toEnemy),
                    m_MoveVelocity.Dot(right),PlayerLocomotion::BackwardClip(m_AnimatedMesh.GetCurrentClipName()));
                // With sideways gait disabled, allow the whole body to follow
                // travel. The lock/camera/input axes still refer to the enemy.
                // Backward gait faces opposite travel, including rear diagonals.
                facing=backward?-m_MoveVelocity:m_MoveVelocity;
                facing.y=0;facing.Normalize();
            }
			m_TargetDirection = facing;
			RotateToward(DirectionToYaw(facing));
		}
	}
	else if (freeGroundFacing)
	{
		// Travel responds to the input immediately. The body uses the same turn limits for both devices.
		const float yaw = DirectionToYaw(m_InputDirection);
		const float facingError = std::abs(DirectX::XMConvertToDegrees(NormalizeRadian(yaw - m_Rotation.y)));
		const auto& tuning = GameTuning::Player();
		const float enter = std::clamp(tuning.ReverseTurnEnterAngleDeg, 1.0f, 180.0f);
		const float exit = std::clamp(tuning.ReverseTurnExitAngleDeg, 0.0f, enter);
		const bool wasReversing = m_IsReverseTurn;
		m_IsReverseTurn = wasReversing ? facingError > exit : facingError >= enter;
		if (!m_IsReverseTurn)
			m_ReverseStartedInGait = false;
		else if (!wasReversing)
			m_ReverseStartedInGait = PlayerLocomotion::MovingClip(m_AnimatedMesh.GetCurrentClipName());
		RotateToward(yaw);
	}
	else if (m_CurrentSpeed > 0.05f &&
		m_TargetDirection.LengthSquared() > 0.0001f)
	{
		RotateToward(DirectionToYaw(m_TargetDirection));
	}

	// Reverse Turnの見た目と実速度を同じ試行で計測する。
	// FacingはRotateToward後、再加速はUpdateMove後の値を使うため、ここで確定させる。
	if (m_ReverseTurnMeasurementActive)
	{
		m_ReverseTurnMinimumSpeed = (std::min)(m_ReverseTurnMinimumSpeed, m_CurrentSpeed);
		const float facingAngle = GetFacingInputAngleDegrees();
		if (m_ReverseTurnFacingCompleteSec < 0.0f && facingAngle <= 10.0f)
		{
			m_ReverseTurnFacingCompleteSec = m_ReverseTurnElapsedSec;
		}

		const float reacceleratedSpeed = m_ReverseTurnTargetSpeed * 0.90f;
		if (!m_IsReverseTurn && m_ReverseTurnFacingCompleteSec >= 0.0f &&
			m_CurrentSpeed >= reacceleratedSpeed)
		{
			m_ReverseTurnReacceleratedSec = m_ReverseTurnElapsedSec;
			m_ReverseTurnMeasurementActive = false;
#if defined(_DEBUG)
			std::cout << "[ReverseTurn] Complete start=" << m_ReverseTurnStartSpeed
				<< " min=" << m_ReverseTurnMinimumSpeed
				<< " facing=" << m_ReverseTurnFacingCompleteSec
				<< " reaccel=" << m_ReverseTurnReacceleratedSec << " sec\n" << std::flush;
#endif
		}
		else if (m_ActionState != PlayerActionState::Idle || m_LockOnTarget ||
			m_JumpState != PlayerJumpState::Grounded || m_ReverseTurnElapsedSec > 3.0f)
		{
			// Action等で中断された試行は未完了値のまま残し、Gameplay側へ影響させない。
			m_ReverseTurnMeasurementActive = false;
		}
	}

	// ツールでスケールを変えたら即座に見た目へ反映する。
	const PlayerTuning& playerTuning = GameTuning::Player();
	const bool drawAnimatedModel = m_UseAnimatedMesh && playerTuning.UseAnimatedModel >= 0.5f;
	m_Scale = Vector3::One * (drawAnimatedModel ? (m_UseHunterMotionV2 ? 3.2f : playerTuning.AnimatedModelScale) : playerTuning.ModelScale);

	UpdateAnimation(-1.0f, false, gaitOwnsMovement);
	// The weapon socket belongs to the final pose at the resolved actor position.
	// A wall hit cancels this frame's enemy hit and captures that same pose for recoil.
	if (!UpdateWeaponWallContact()) UpdateAttackHitDetection();
	FinishAttackActiveFrame();
	UpdateFootstepAndActionAudio();

	// プレイヤー本体はY軸回転だけに固定する。
	// モデル読み込み時の軸補正はDrawで別に掛けるので、移動処理側では倒れないようにする。
	m_Rotation.x = 0.0f;
	m_Rotation.z = 0.0f;
}

Matrix Player::GetRenderWorld() const
{
	const PlayerTuning& tuning = GameTuning::Player();
	const bool drawAnimatedModel = m_UseAnimatedMesh && tuning.UseAnimatedModel >= 0.5f;
	const float modelYawOffsetDeg = drawAnimatedModel ? (m_UseHunterMotionV2 ? 180.0f : tuning.AnimatedModelYawOffsetDeg) : tuning.ModelYawOffsetDeg;
	const float modelPitchOffsetDeg = drawAnimatedModel ? (m_UseHunterMotionV2 ? 0.0f : tuning.AnimatedModelPitchOffsetDeg) : tuning.ModelPitchOffsetDeg;
	const float modelRollOffsetDeg = drawAnimatedModel ? (m_UseHunterMotionV2 ? 0.0f : tuning.AnimatedModelRollOffsetDeg) : tuning.ModelRollOffsetDeg;

	// ワールド行列は「スケール → モデル軸補正 → プレイヤーの向き → 位置」の順に作る。
	// モデル軸補正を分けることで、FBXの向きが違っても移動ロジックを変更せずに済む。
	const Matrix scale = Matrix::CreateScale(m_Scale);
	const Matrix modelAxisFix = Matrix::CreateFromYawPitchRoll(
		DirectX::XMConvertToRadians(modelYawOffsetDeg),
		DirectX::XMConvertToRadians(modelPitchOffsetDeg),
		DirectX::XMConvertToRadians(modelRollOffsetDeg));
	const Matrix actorYaw = Matrix::CreateRotationY(m_Rotation.y);
	const Matrix translation = Matrix::CreateTranslation(m_Position + m_AttackPreviewVisualOffset);
	return scale * modelAxisFix * actorYaw * translation;

}

CpuSkinnedMesh* Player::GetBloodMesh()
{
    return m_UseAnimatedMesh && GameTuning::Player().UseAnimatedModel >= .5f ? &m_AnimatedMesh : nullptr;
}

void Player::Draw(Camera* cam)
{
    if(!cam)return;
    const PbrTuning::ObjectScope pbrScope("Player");
    cam->SetCamera();
    Matrix world=GetRenderWorld();
    Renderer::SetWorldMatrix(&world);
    if(GetBloodMesh())
    {
        m_AnimatedMesh.SetEmbeddedWeaponVisible(GameTuning::Player().ShowSwordModel >= 0.5f);
        m_AnimatedMesh.Draw(ModelPbrTarget::PlayerArmor);
    }
	else
	{
		Renderer::SetModelPbrTarget(ModelPbrTarget::PlayerArmor);
		m_Shader.SetGPU();
		DrawModelSubset();
	}
	DrawWeaponModel();
}

void Player::DrawAttackMotionBlur(Camera* cam, bool paused, bool frozen)
{
    auto* mesh = GetBloodMesh();
    if (paused || !cam || !mesh || !IsAlive() || GameTuning::Action().AttackMotionBlurEnabled < .5f)
    {
        m_AttackMotionBlur.Reset();
        return;
    }
    const int attack = m_AttackAnimationPreviewEnabled ? m_AttackAnimationPreviewStep + 3 :
        IsAttackState() && m_WeaponRecoilElapsed < 0.0f ? m_AttackStep : 0;
    if (!attack && !m_AttackMotionBlur.HasHistory()) return;

    const Matrix world = GetRenderWorld();
    AttackMotionBlur::Blade blade{};
    if (GameTuning::Player().ShowSwordModel >= .5f && GameTuning::Action().AttackMotionBlurSwordStrength > 0.0f)
    {
        Matrix socket;
        if (m_WeaponLoaded && m_WeaponVisualTip > 0.0f && mesh->GetBoneModelTransform("mixamorig:RightHand", socket))
        {
            const Matrix weapon = PlayerWeaponAttachment::PaladinHunterSword() * socket * world;
            blade = {weapon.Translation(), Vector3::Transform(Vector3(0, m_WeaponVisualTip, 0), weapon)};
        }
        else
        {
            std::string node;
            Vector3 grip, tip;
            if (mesh->GetEmbeddedSwordGeometry(node, grip, tip) && mesh->GetBoneModelTransform(node, socket))
            {
                const Matrix weapon = socket * world;
                blade = {Vector3::Transform(grip, weapon), Vector3::Transform(tip, weapon)};
            }
        }
    }
    const float bladeLength = Vector3::DistanceSquared(blade.Grip, blade.Tip);
    cam->SetCamera();
    m_AttackMotionBlur.Draw(*mesh, world, std::isfinite(bladeLength) && bladeLength > .0001f ? &blade : nullptr,
        attack, frozen, Application::GetDeltaTime());
}

void Player::Uninit()
{
	m_AttackMotionBlur.Reset();
	ClearTargetLock();
	// unique_ptrやvectorが持っているリソースを明示的に空にして、シーン切り替え時の残りを防ぐ。
	m_Textures.clear();
	m_Materials.clear();
	m_Subsets.clear();
	m_WeaponTextures.clear();
	m_WeaponMaterials.clear();
	m_WeaponSubsets.clear();
	m_WeaponLoaded = false;
	m_AnimatedMesh.Uninit();
	m_UseAnimatedMesh = false;
}

void Player::SetDebugPosition(const Vector3& position)
{
    m_AttackMotionBlur.Reset();
    m_WeaponRecoilElapsed=-1;m_WeaponRecoilAttackExpires=-1;m_PreviousContactBladeValid=false;
    m_WeaponImpactAge=.2f;m_WeaponImpactDirection={};
	ClearTargetLock();
	m_Position = position;
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_TargetVelocity = Vector3::Zero;
	m_CurrentSpeed = 0.0f;
	m_VerticalVelocity = 0.0f;
	m_IsGrounded = true;
	m_JumpState = PlayerJumpState::Grounded;
	m_JumpPhaseElapsedSec = 0.0f;
	m_ActionState = PlayerActionState::Idle;
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_AttackStep = 0;
	m_ComboInputBuffered = false;
	ResetAttackChargeState();
	m_AttackHitTargets.clear();
	m_DodgeStartPosition = position;
	m_DodgeEndPosition = position;
	m_HitKnockbackStartPosition = position;
	m_HitKnockbackEndPosition = position;
}

void Player::SetDebugPositionPreserveTargetLock(const Vector3& position)
{
    m_AttackMotionBlur.Reset();
	// 壁越しGrace Time検証専用。通常のゲーム移動やRelease進行からは呼ばない。
	Enemy* preservedTarget = m_LockOnTarget;
	SetDebugPosition(position);
	m_LockOnTarget = preservedTarget;
}

void Player::SetSpawnTransform(const Vector3& position, float yawRadians)
{
	SetDebugPosition(position);
	m_Rotation.y = NormalizeRadian(yawRadians);
}

Vector3 Player::GetPosition() const
{
	return m_Position;
}

Vector3 Player::GetModelPosition() const
{
	// 描画モデルの原点はPlayerと同じWorld行列を使い、独立した位置を持たない。
	return m_Position;
}

Vector3 Player::GetRootBoneModelLocalPosition() const
{
	return IsAnimationMeshEnabled()
		? m_AnimatedMesh.GetRootBoneModelPosition()
		: Vector3::Zero;
}

Vector3 Player::GetRootBonePosition() const
{
	if (!IsAnimationMeshEnabled()) return m_Position;

	const PlayerTuning& tuning = GameTuning::Player();
	const Matrix modelWorld =
		Matrix::CreateScale(m_Scale) *
		Matrix::CreateFromYawPitchRoll(
			DirectX::XMConvertToRadians(m_UseHunterMotionV2 ? 180.0f : tuning.AnimatedModelYawOffsetDeg),
			DirectX::XMConvertToRadians(m_UseHunterMotionV2 ? 0.0f : tuning.AnimatedModelPitchOffsetDeg),
			DirectX::XMConvertToRadians(m_UseHunterMotionV2 ? 0.0f : tuning.AnimatedModelRollOffsetDeg)) *
		Matrix::CreateRotationY(m_Rotation.y) *
		Matrix::CreateTranslation(m_Position);
	return Vector3::Transform(m_AnimatedMesh.GetRootBoneModelPosition(), modelWorld);
}

const char* Player::GetRootBoneName() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetRootBoneName() : "None";
}

float Player::GetHp() const
{
	return m_Hp;
}

bool Player::IsAlive() const
{
	return m_Hp > 0.0f;
}

float Player::GetStamina() const
{
	return m_Stamina;
}

bool Player::IsTargetLocked() const
{
	return m_LockOnTarget != nullptr;
}

Enemy* Player::GetLockOnTarget() const
{
	return m_LockOnTarget;
}

float Player::GetTargetLockDistance() const
{
	return m_TargetLockDistance;
}

float Player::GetTargetLockViewAngleDegrees() const
{
	return m_TargetLockViewAngleDeg;
}

PlayerLockOnState Player::GetLockOnState() const { return m_LockOnState; }

const char* Player::GetLockOnStateName() const
{
	switch (m_LockOnState)
	{
	case PlayerLockOnState::LockedVisible: return "LockedVisible";
	case PlayerLockOnState::LockedOccluded: return "LockedOccluded";
	default: return "None";
	}
}

bool Player::IsLockOnTargetVisible() const { return m_LockOnTarget != nullptr && m_LockOnTargetVisible; }
bool Player::IsLockOnTargetInCamera() const { return m_LockOnTarget != nullptr && m_LockOnTargetInCamera; }
bool Player::IsLockOnTargetInFrontOfCamera() const { return m_LockOnTarget != nullptr && m_LockOnTargetInFrontOfCamera; }
bool Player::IsLockOnTargetOccluded() const { return m_LockOnState == PlayerLockOnState::LockedOccluded; }
float Player::GetLockOnOcclusionElapsedSeconds() const { return m_LockOnOcclusionElapsedSec; }
float Player::GetLockOnScore() const { return m_LockOnScore; }
float Player::GetTargetLockHeightDifference() const { return m_TargetLockHeightDifference; }
Vector3 Player::GetLockOnRayStart() const { return m_LockOnRayStart; }
Vector3 Player::GetLockOnRayEnd() const { return m_LockOnRayEnd; }
Vector3 Player::GetLockOnRayHit() const { return m_LockOnRayHit; }
const std::string& Player::GetLockOnRayHitName() const { return m_LockOnRayHitName; }

bool Player::IsLockOnHpBarVisible() const
{
	return IsLockOnTargetVisible() && m_LockOnTarget->IsAlive() &&
		m_TargetLockDistance <= (std::max)(GameTuning::Player().EnemyHPDisplayDistance, 0.0f);
}

bool Player::IsEnemyVisibleForHud(
	const Enemy& enemy,
	Vector3* hitPosition,
	std::string* hitName) const
{
	return HasLockOnLineOfSight(enemy, hitPosition, hitName);
}

Vector3 Player::GetLastHitAwayDirection() const
{
	return m_LastHitAwayDirection;
}

PlayerActionState Player::GetActionState() const
{
	return m_ActionState;
}

void Player::LoadPlayerModel()
{
	m_MainTurnActive=false;m_MainTurnTarget=nullptr;m_MainTurnMotionsAvailable=false;
	m_LocomotionBlendSpaceSamplesChecked = false;
	m_LoadedPlayerModel = std::clamp(static_cast<int>(GameTuning::Player().UseTemporaryPlayerModel), 0, 2);
	m_LoadedAnimationSourceMode=GameTuning::Player().AnimationSourceMode>=.5f?1:0;
	m_UseAnimatedMesh = PlayerModelAssets::Load(m_AnimatedMesh, m_LoadedPlayerModel);
	m_UseHunterMotionV2 = m_UseAnimatedMesh && m_LoadedPlayerModel == 2;
	const int actualModel = m_UseAnimatedMesh ? m_LoadedPlayerModel : 0;
	m_RenderedPlayerModel = actualModel;
	if (!m_UseAnimatedMesh && m_LoadedPlayerModel != 0)
		m_UseAnimatedMesh = PlayerModelAssets::Load(m_AnimatedMesh, 0);
    m_UseMainMotionSet=PlayerModelAssets::UsesMainMotionProfile(m_AnimatedMesh,actualModel);
    m_MainTurnMotionsAvailable=m_UseAnimatedMesh && actualModel==0;
    for(const char* clip:MainPlayerMotionPaths::Turns)
        m_MainTurnMotionsAvailable &= m_AnimatedMesh.GetClipSourcePath(clip)==MainPlayerMotionPaths::TurnFile(clip);
    // Defense rules and compatible defense art must not require replacing
    // locomotion. Keep the original gait/profile and its rollback independent.
    m_DefenseMotionsAvailable=m_UseAnimatedMesh && actualModel==0;
    for(const char* clip:{"GuardEnter","GuardLoop","GuardExit","JustGuardDeflect"})
        m_DefenseMotionsAvailable &= !m_AnimatedMesh.GetClipSourcePath(clip).empty();
	if (m_UseAnimatedMesh && GameTuning::Animation().UseLocomotionBlendSpace >= 0.5f)
		PrepareLocomotionBlendSpaceSamples();
	if (m_UseAnimatedMesh) m_AnimatedMesh.LoadPlayerPoseEdits(actualModel,m_UseMainMotionSet);
	LoadSavedAttackPairs();
    m_AnimatedMesh.SetCompactOffHand(m_UseMainMotionSet && actualModel==0);
	// Reuse the static fallback resources when switching animated models.
	if (!m_Subsets.empty()) return;
	StaticMesh staticMesh;

	const std::string modelFile =
		"assets/model/PaladinStatic/paladin_static_idle.fbx";
	const std::string textureDirectory = "assets/model/PaladinStatic";

	// StaticMeshでFBXを読み込み、描画専用のMeshRendererへ渡す。
	staticMesh.Load(modelFile, textureDirectory);
	m_MeshRenderer.Init(staticMesh);
	m_Shader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");

	// サブセット、テクスチャ、マテリアルを保持して、DrawModelSubsetで使い回す。
	m_Subsets = staticMesh.GetSubsets();
	m_Textures = staticMesh.GetTextures();

	const std::vector<MATERIAL>& materials = staticMesh.GetMaterials();
	for (size_t i = 0; i < materials.size(); ++i)
	{
		// MaterialはGPUへ渡す状態を持つため、サブセットごとに独立して所有する。
		std::unique_ptr<Material> material = std::make_unique<Material>();
		material->Create(materials[i], staticMesh.GetPbrMaterial(i));
		m_Materials.emplace_back(std::move(material));
	}
}

void Player::LoadSavedAttackPairs()
{
	for (auto& pair : m_SavedComboPairs) pair = {};
	for (auto& pair : m_SavedIdlePairs) pair = {};
	if (!m_UseAnimatedMesh) return;

	for (const int from : PlayerCombo::Order)
	{
		const int to = PlayerCombo::NextAttack(from);
		const std::string source = AttackClipName(from);
		const auto path = m_AnimatedMesh.GetClipSourcePath(source);
		if (path.empty() || PlayerAnimationProfile::IsHistoricalSource(path)) continue;
		const auto posePath = PlayerPoseAnimation::Path(m_RenderedPlayerModel, source, m_UseMainMotionSet,
			m_AnimatedMesh.ClipHasBakedAttackPose(source), path);
		std::ifstream file(PlayerPoseAnimation::FilePath(posePath + ".pair"));
		std::map<std::string, PlayerPoseAnimation::PairSettings> saved;
		std::string selected;
		if (!PlayerPoseAnimation::ReadPairs(file, m_RenderedPlayerModel, m_AnimatedMesh.GetSkeletonSignature(),
			PlayerModelAssets::Clips, selected, saved)) continue;
		const auto loadPair = [&](const std::string& target, SavedAttackPair& destination) {
			const auto pair = saved.find(target);
			if (pair == saved.end() || !m_AnimatedMesh.HasAnimationClip(target)) return;
			const auto& settings = pair->second;
			destination = {{
				static_cast<float>(m_AnimatedMesh.GetClipCutMap(source).SourceAtFloatNormalized(settings.End)),
				static_cast<float>(m_AnimatedMesh.GetClipCutMap(target).SourceAtFloatNormalized(settings.Start))}, settings.Blend};
		};
		loadPair("Idle", m_SavedIdlePairs[from - 1]);
		if (to && m_RenderedPlayerModel == 0) loadPair(AttackClipName(to), m_SavedComboPairs[from - 1]);
	}
}

Player::SavedAttackPair Player::GetAttackIdlePair(int step) const
{
	if (step < 1 || step > 3) return {};
	const auto& pair = m_SavedIdlePairs[step - 1];
	if (pair.BlendSec >= 0.0f) return pair;
	if (const auto* trim = GameTuning::FindTransitionTrim(AttackClipName(step), "Idle"))
		return {*trim, GameTuning::Action().AttackIdleBlendSec};
	return {};
}

void Player::PrepareLocomotionBlendSpaceSamples()
{
	if (m_LocomotionBlendSpaceSamplesChecked) return;
	PlayerModelAssets::LoadBlendSpaceSamples(m_AnimatedMesh, m_RenderedPlayerModel);
	m_LocomotionBlendSpaceSamplesChecked = true;
}

void Player::LoadWeaponModel()
{
	m_AttackMotionBlur.Reset();
	m_WeaponVisualTip = 0.0f;
	// Model switching must not retain the other rig's mesh/materials or grip.
	m_WeaponLoaded = false;
	m_WeaponMaterials.clear();
	m_WeaponTextures.clear();
	m_WeaponSubsets.clear();
	m_WeaponMeshRenderer = MeshRenderer{};
	m_WeaponShader = Shader{};
	m_AnimatedMesh.SetRightHandWeaponGrip(false);
	m_AnimatedMesh.SetWeaponCarryPoseEnabled(false);
	if (m_RenderedPlayerModel != 0) return; // Both Hunter rigs already contain their held sword.
	StaticMesh weaponMesh;
	weaponMesh.Load("assets/model/Weapons/HunterSword/HunterSword_GripFit.fbx", "assets/model/Weapons/HunterSword");
	for (const auto& vertex : weaponMesh.GetVertices())
		m_WeaponVisualTip = (std::max)(m_WeaponVisualTip, vertex.position.y);
	m_WeaponMeshRenderer.Init(weaponMesh);
	m_WeaponShader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");
	m_WeaponSubsets = weaponMesh.GetSubsets();
	m_WeaponTextures = weaponMesh.GetTextures();
	for (size_t i = 0; i < weaponMesh.GetMaterials().size(); ++i)
	{
		auto material = std::make_unique<Material>();
		material->Create(weaponMesh.GetMaterials()[i], weaponMesh.GetPbrMaterial(i));
		m_WeaponMaterials.emplace_back(std::move(material));
	}
	m_WeaponLoaded = !m_WeaponSubsets.empty();
	m_AnimatedMesh.SetRightHandWeaponGrip(m_WeaponLoaded && m_RenderedPlayerModel == 0);
	m_AnimatedMesh.SetWeaponCarryPoseEnabled(m_WeaponLoaded && m_RenderedPlayerModel == 0);
}

void Player::DrawWeaponModel()
{
	// 外付け剣は標準モデル（Paladin）だけに描画する。
	if (!m_WeaponLoaded || !GetBloodMesh()) return;
	if (GameTuning::Player().ShowSwordModel < 0.5f) return;

	Matrix rightHand;
	if (!m_AnimatedMesh.GetRenderedBoneModelTransform("mixamorig:RightHand", rightHand)) return;

	// Paladin's closed hand has its grip on -Z and the blade exits toward +X.
	// The corrected asset only lengthens the short hilt; blade/guard/UV stay intact.
	const Matrix attachment = PlayerWeaponAttachment::PaladinHunterSword();
	Matrix weaponWorld = attachment * rightHand * GetRenderWorld();
	Renderer::SetWorldMatrix(&weaponWorld);
	Renderer::SetModelPbrTarget(ModelPbrTarget::Sword);
	m_WeaponShader.SetGPU();
	m_WeaponMeshRenderer.BeforeDraw();
	for (const SUBSET& subset : m_WeaponSubsets)
	{
		if (subset.MaterialIdx >= m_WeaponMaterials.size()) continue;
		m_WeaponMaterials[subset.MaterialIdx]->SetGPU();
		if (m_WeaponMaterials[subset.MaterialIdx]->isTextureEnable() &&
			subset.MaterialIdx < m_WeaponTextures.size() &&
			m_WeaponTextures[subset.MaterialIdx])
		{
			m_WeaponTextures[subset.MaterialIdx]->SetGPU();
		}
		m_WeaponMeshRenderer.DrawSubset(subset.IndexNum, subset.IndexBase, subset.VertexBase);
	}
}

void Player::DrawModelSubset()
{
	// 頂点/インデックスバッファを描画前にGPUへ設定する。
	m_MeshRenderer.BeforeDraw();

	for (const SUBSET& subset : m_Subsets)
	{
		// FBX側のマテリアル番号が不正でも落ちないように範囲チェックする。
		if (subset.MaterialIdx >= m_Materials.size()) continue;

		m_Materials[subset.MaterialIdx]->SetGPU();

		// テクスチャを持つマテリアルだけ、対応するテクスチャをGPUへ渡す。
		if (m_Materials[subset.MaterialIdx]->isTextureEnable() &&
			subset.MaterialIdx < m_Textures.size() &&
			m_Textures[subset.MaterialIdx])
		{
			m_Textures[subset.MaterialIdx]->SetGPU();
		}

		m_MeshRenderer.DrawSubset(subset.IndexNum, subset.IndexBase, subset.VertexBase);
	}
}

float Player::MainTurnNormalized() const
{
    const float progress = std::clamp(m_MainTurnElapsed / (std::max)(m_MainTurnDuration, .001f), 0.f, 1.f);
    return AnimationTimeMap::RetimePose(m_AnimatedMesh.GetGameplaySpeedMap(m_MainTurnClip), 0.f, 1.f, progress);
}

bool Player::UpdateMainTurnMotion(float deltaTime)
{
    const auto& tuning=GameTuning::Player();
    const bool actionInput=Input::IsAttackPressed() || Input::IsDodgePressed() || Input::IsGuardHeld();
    const bool eligible=tuning.UseMainTurnMotions>=.5f && tuning.UseAnimatedModel>=.5f &&
        m_MainTurnMotionsAvailable && m_RenderedPlayerModel==0 && m_IsGrounded &&
        m_JumpState==PlayerJumpState::Grounded && m_ActionState==PlayerActionState::Idle &&
        m_DefensePhase==PlayerDefense::Phase::None && m_WeaponRecoilElapsed<0 &&
        m_CurrentSpeed<=.01f && m_MoveVelocity.LengthSquared()<=.0001f && m_MoveInputMagnitude<=.01f &&
        m_LockOnTarget && m_LockOnTargetVisible && !actionInput;
    if(!eligible || (m_MainTurnActive && m_MainTurnTarget!=m_LockOnTarget))
    {m_MainTurnActive=false;m_MainTurnTarget=nullptr;return false;}
    if(m_MainTurnActive)
    {
        if(m_MainTurnElapsed>=m_MainTurnDuration)
        {m_MainTurnActive=false;m_MainTurnTarget=nullptr;return false;}
        m_MainTurnElapsed=(std::min)(m_MainTurnDuration,m_MainTurnElapsed+(std::max)(0.f,deltaTime));
    }
    else
    {
        Vector3 to=m_LockOnTarget->GetPosition()-m_Position;to.y=0;
        if(to.LengthSquared()<.0001f)return false;
        const float angle=NormalizeRadian(DirectionToYaw(to)-m_Rotation.y);
        const float degrees=std::abs(DirectX::XMConvertToDegrees(angle));
        // Fixed-angle clips: do not warp yaw while a support foot is planted.
        // Other angles keep the original facing behavior; target motion becomes a residual after this clip.
        constexpr float angleTolerance=.001f; // atan2/radian conversion can straddle an exact degree boundary.
        const int size=degrees>=170.f-angleTolerance?180:(degrees>=80.f-angleTolerance && degrees<=110.f+angleTolerance?90:0);
        if(!size)return false;
        m_MainTurnClip=std::string(angle<0?"TurnLeft":"TurnRight")+std::to_string(size);
        if(!m_AnimatedMesh.HasAnimationClip(m_MainTurnClip))return false;
        m_MainTurnDuration = m_AnimatedMesh.GetClipDurationSeconds(m_MainTurnClip) * .5f *
            AnimationTimeMap::PhaseDurationScale(m_AnimatedMesh.GetGameplaySpeedMap(m_MainTurnClip), 0.f, 1.f);
        if(m_MainTurnDuration<=.01f)return false;
        m_MainTurnStartYaw=m_Rotation.y;m_MainTurnAngle=std::copysign(DirectX::XMConvertToRadians(float(size)),angle);
        m_MainTurnElapsed=0;m_MainTurnActive=true;m_MainTurnTarget=m_LockOnTarget;
    }
    const int degrees=std::abs(m_MainTurnAngle)>2.f?180:90;
    const float before=m_Rotation.y;
    m_Rotation.y=NormalizeRadian(m_MainTurnStartYaw+m_MainTurnAngle*MainPlayerMotionPaths::TurnYawProgress(MainTurnNormalized(),degrees));
    m_CurrentTurnSpeed=deltaTime>0?std::abs(NormalizeRadian(m_Rotation.y-before))/deltaTime:0;
    return true;
}

void Player::RotateToward(float targetYaw, float inputFollowRate)
{
	// 現在速度に応じて旋回速度を変える。
	// 速く走っている時ほど大回りにし、待機中は向きだけ素早く合わせる。
	const PlayerTuning& tuning = GameTuning::Player();
	float turnSpeed = tuning.TurnSpeedIdle;
	if (m_LockOnTarget && m_LockOnTargetVisible)
	{
		turnSpeed = tuning.TargetFacingSpeed;
	}
	else if (m_CurrentSpeed > tuning.RunSpeed * 0.65f)
	{
		// 高速側を先に判定する。以前はWalk判定が先で、この分岐へ到達できなかった。
		turnSpeed = tuning.TurnSpeedRun;
	}
	else if (m_CurrentSpeed > tuning.WalkSpeed * 0.35f)
	{
		turnSpeed = tuning.TurnSpeedWalk;
	}
	const bool normalMoveFacing = !m_LockOnTarget && m_ActionState == PlayerActionState::Idle &&
		m_DefensePhase == PlayerDefense::Phase::None && m_InputDirection.LengthSquared() > 0.0001f;
	if (normalMoveFacing)
		turnSpeed = std::clamp(tuning.MoveFacingTurnSpeed, 0.0f, 60.0f);
	if (m_IsReverseTurn && !normalMoveFacing)
	{
		turnSpeed = (std::max)(turnSpeed, tuning.TurnSpeedRun * tuning.ReverseTurnSpeedScale);
		if (m_ReverseStartedInGait && UsesMotionDrivenGait() && !m_UseMainMotionSet && m_LoadedAnimationSourceMode == 0)
		{
			// Ease the first yaw step while the previous stride still bears weight.
			// Accelerate through the middle of the turn to keep it responsive.
			const float error = std::abs(DirectX::XMConvertToDegrees(NormalizeRadian(targetYaw - m_Rotation.y)));
			const float exit = std::clamp(tuning.ReverseTurnExitAngleDeg, 0.0f, 170.0f);
			const float progress = (180.0f - error) / (180.0f - exit);
			turnSpeed *= std::lerp(.50f, 1.29f, Smooth01(progress * 1.85f));
		}
	}
	turnSpeed += inputFollowRate;
	m_CurrentTurnSpeed = turnSpeed;

	const float diff = NormalizeRadian(targetYaw - m_Rotation.y);
	const float maxTurn = (std::max)(0.0f, turnSpeed) * Application::GetDeltaTime();
	m_Rotation.y += MoveToward(0.0f, diff, maxTurn);
	m_Rotation.y = NormalizeRadian(m_Rotation.y);
}

bool Player::UpdateMove(const Vector3& cameraForward, const Vector3& cameraRight)
{
    if(m_WeaponRecoilElapsed>=0){m_CurrentSpeed=0;m_MoveVelocity={};m_MoveAcceleration={};m_TargetVelocity={};m_InputDirection={};m_IsReverseTurn=false;return false;}
	// カメラ基準移動で使う軸をDebug用にも保持する。
	// Camera::GetForwardXZ/GetRightXZ側でYは落としているが、ここでも安全のため水平化する。
	m_DebugCameraForward = cameraForward;
	m_DebugCameraForward.y = 0.0f;
	if (m_DebugCameraForward.LengthSquared() > 0.0001f)
	{
		m_DebugCameraForward.Normalize();
	}
	else
	{
		m_DebugCameraForward = Vector3(0.0f, 0.0f, 1.0f);
	}

	m_DebugCameraRight = cameraRight;
	m_DebugCameraRight.y = 0.0f;
	if (m_DebugCameraRight.LengthSquared() > 0.0001f)
	{
		m_DebugCameraRight.Normalize();
	}
	else
	{
		m_DebugCameraRight = Vector3(1.0f, 0.0f, 0.0f);
	}

	// WASDと左スティックを同じカメラ基準移動へ渡す。スティック量は歩き/走りの選択にだけ使う。
	const DirectX::XMFLOAT2 moveInput = DebugTuningOverlay::WantsKeyboardCapture()
		? DirectX::XMFLOAT2(0.0f, 0.0f)
		: Input::GetMoveInput();
	m_RawMoveInputX = moveInput.x;
	m_RawMoveInputZ = moveInput.y;
	const float inputMagnitude = std::clamp(
		std::sqrt(m_RawMoveInputX * m_RawMoveInputX + m_RawMoveInputZ * m_RawMoveInputZ),
		0.0f, 1.0f);
	m_MoveInputMagnitude = inputMagnitude;
	const bool keyboardMoveInput = HasKeyboardMovementInput();

	// 通常時は従来どおりCamera基準。LockOn成立後だけEnemy基準へ切り替える。
	// 敵基準なら、肩越しの画角や壁によるカメラ補正で周回方向が変わらない。
	Vector3 moveForward = m_DebugCameraForward;
	Vector3 moveRight = m_DebugCameraRight;
	if (m_LockOnTarget && m_LockOnTarget->IsAlive())
	{
		moveForward = m_LockOnTarget->GetPosition() - m_Position;
		moveForward.y = 0.0f;
		if (moveForward.LengthSquared() > 0.0001f)
		{
			moveForward.Normalize();
			moveRight = Vector3(moveForward.z, 0.0f, -moveForward.x);
		}
	}

	// 斜め入力は最後にNormalizeして、斜めだけ速くならないようにする。
	Vector3 inputDirection =
		moveForward * m_RawMoveInputZ +
		moveRight * m_RawMoveInputX;

	if (inputDirection.LengthSquared() > 0.0001f)
	{
		inputDirection.Normalize();
	}

	m_InputDirection = inputDirection;

	const PlayerTuning& tuning = GameTuning::Player();
	const ControllerTuning& controller = GameTuning::Controller();
	const float runEnter = std::clamp(controller.RunEnterThreshold, 0.10f, 1.0f);
	const float runExit = std::clamp(controller.RunExitThreshold, 0.0f, runEnter - 0.01f);
	if (keyboardMoveInput)
	{
		m_ControllerRunLatched = false;
		m_IsRunInput = Input::GetKeyPress(VK_SHIFT);
	}
	else
	{
		if (m_ControllerRunLatched)
			m_ControllerRunLatched = inputMagnitude >= runExit;
		else
			m_ControllerRunLatched = inputMagnitude >= runEnter;
		m_IsRunInput = m_ControllerRunLatched;
	}
	const float deltaTime = Application::GetDeltaTime();
	// Keep the sampled direction available to a dodge on the frame GuardExit ends.
	const bool canMoveByInput = m_ActionState == PlayerActionState::Idle && m_DefensePhase == PlayerDefense::Phase::None;
	const bool hasInput = canMoveByInput && inputDirection.LengthSquared() > 0.0001f;
	// Ordinary movement has no momentum: input release, speed changes and
	// direction changes take effect in this update. Attack/dodge displacement
	// remains owned by the action controller, not by a residual walk velocity.
	const Vector3 oldVelocity = m_MoveVelocity;
	m_CurrentTurnSpeed = 0.0f;
	m_CurrentAccelerationRate = 0.0f;
	m_CurrentDecelerationRate = 0.0f;
	m_InputVelocityAngleDeg = hasInput ? HorizontalAngleDegrees(oldVelocity,inputDirection) : 0.0f;
	m_IsMovementStarting = m_IsMovementStopping = false;
	m_ReverseTurnMeasurementActive = false;
	m_TargetVelocity = Vector3::Zero;
	if (hasInput)
	{
		m_TargetDirection = inputDirection;
		// Only the travel heading follows the steering response. Input remains the
		// immediate target for facing and attack anticipation. Both input devices
		// use the selected WalkSpeed or RunSpeed without analog speed scaling.
		if (oldVelocity.LengthSquared() <= 0.0001f)
			m_MoveDirection = inputDirection;
		else
			m_MoveDirection = PlayerTurning::FollowDirection(
				m_MoveDirection, inputDirection, tuning.MoveDirectionFollowRate, deltaTime);
		const float targetSpeed = m_IsRunInput ? tuning.RunSpeed : tuning.WalkSpeed;
		m_TargetVelocity=m_MoveDirection*(std::max)(0.0f,targetSpeed);
	}
	m_MoveVelocity=m_TargetVelocity;

	if (!UsesMotionDrivenGait()) m_Position += m_MoveVelocity * deltaTime;
	m_MoveAcceleration = (m_MoveVelocity - oldVelocity) / (std::max)(deltaTime, 0.0001f);
	m_CurrentSpeed = m_MoveVelocity.Length();
	m_LastMoveLength = m_CurrentSpeed;
	const float runAnimationEnterRatio = std::clamp(tuning.RunAnimationEnterSpeedRatio, 0.05f, 1.0f);
	const float runAnimationExitRatio = std::clamp(
		tuning.RunAnimationExitSpeedRatio, 0.01f, runAnimationEnterRatio - 0.01f);
	if (m_LocomotionRunLatched)
	{
		if (m_CurrentSpeed <= tuning.RunSpeed * runAnimationExitRatio)
		{
			m_LocomotionRunLatched = false;
		}
	}
	else if (m_IsRunInput && m_CurrentSpeed >= tuning.RunSpeed * runAnimationEnterRatio)
	{
		m_LocomotionRunLatched = true;
	}
	return hasInput;
}

bool Player::UsesMotionDrivenGait() const
{
	return m_RenderedPlayerModel == 0 && IsAnimationMeshEnabled() &&
		GameTuning::Player().UseAnimatedModel >= .5f;
}

float Player::ApplyLocomotionFrame(const std::string& clip, float phase,
	float playbackRate, float blendSeconds, float deltaTime, float turnTravelScale)
{
	// An outgoing action may already have used this frame's movement.
	if (m_ContactResolved || deltaTime <= 0.0f) return 0.0f;
	const float duration = m_AnimatedMesh.GetClipDurationSeconds(clip);
	const float targetSpeed = m_TargetVelocity.Length();
	if (duration <= 0.0f || targetSpeed <= .0001f) return 0.0f;

	const bool switching = clip != m_AnimatedMesh.GetCurrentClipName();
	const char* blendSource = switching ? m_AnimatedMesh.GetCurrentClipName() : m_AnimatedMesh.GetPreviousClipName();
	float travelTime = deltaTime;
	if (!PlayerLocomotion::MovingClip(blendSource))
	{
		travelTime = PlayerLocomotion::EntryTravelTime(deltaTime,
			switching ? blendSeconds : m_AnimatedMesh.GetBlendDurationSeconds(),
			switching ? 0.0f : m_AnimatedMesh.GetBlendRate(),
			m_AnimatedMesh.GetCrossFadeMethod() == 2);
	}
	travelTime *= turnTravelScale;

	constexpr float nominalWalkSpeed = 6.0f;
	constexpr float nominalRunSpeed = 14.0f;
	const bool running = clip == "Run" || clip == "BackwardRun";
	const float nominalSpeed = running ? nominalRunSpeed : nominalWalkSpeed;
	float gaitRate = playbackRate * (targetSpeed / nominalSpeed);
	const float modelScale = std::abs(m_Scale.x);
	const std::string* rootClip = &clip;
	static const std::string forwardRun = "Run";
	Vector3 cycleRoot = m_AnimatedMesh.GetClipRootDisplacement(clip, 0.0f, 1.0f);
	const bool reversedRoot = clip == "BackwardRun" && cycleRoot.LengthSquared() < 1.0f;
	if (reversedRoot)
	{
		rootClip = &forwardRun;
		cycleRoot = m_AnimatedMesh.GetClipRootDisplacement(*rootClip, 0.0f, 1.0f);
	}
	const float rootLength = cycleRoot.Length();
	const float scaleRatio = modelScale / .032f;
	const float cycleDistance = rootLength >= 1.0f ? rootLength * modelScale :
		(running ? PlayerLocomotion::RunCycleDistance : PlayerLocomotion::WalkCycleDistance) * scaleRatio;

	// Keep the stride distance, but spread it evenly through the cycle. Sampling
	// the instantaneous hips motion made the entire actor and camera speed up and
	// slow down on every step, even with steady input and no collision.
	float animationSeconds = gaitRate * travelTime;
	if (const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip))
		animationSeconds = duration * static_cast<float>(speed->Advance(phase, animationSeconds / duration, true) - phase);
	float desiredDistance = cycleDistance * (animationSeconds / duration);
	const Vector3 direction = m_TargetVelocity / targetSpeed;
	m_Position += direction * desiredDistance;
	ResolveMovementContact();
	Vector3 travel = m_Position - m_ContactFrameStart;
	travel.y = 0.0f;
	const Vector3 resolvedVelocity = travel / deltaTime;
	m_MoveAcceleration += (resolvedVelocity - m_MoveVelocity) / (std::max)(deltaTime, .0001f);
	m_MoveVelocity = resolvedVelocity;
	m_CurrentSpeed = m_LastMoveLength = m_MoveVelocity.Length();

	// A held direction keeps the gait playing when collision blocks the body.
	// Only the current frame's movement is sent to collision, so blocked travel
	// never accumulates and cannot be applied when the player leaves the wall.
	const float phaseStep = animationSeconds / duration;
	if (!running || rootLength < 1.0f || phaseStep <= .00001f)
		return phaseStep * duration / deltaTime;

	// Run has authored horizontal root travel. Keep world travel even and find
	// the source phase for the intended distance to keep the normal stride cadence.
	const Vector3 rootDirection = cycleRoot / (rootLength * rootLength);
	const auto rootProgress = [&](float sourcePhase) {
		const float cycles = std::floor(sourcePhase);
		const float localPhase = sourcePhase - cycles;
		const Vector3 offset = reversedRoot
			? m_AnimatedMesh.GetClipRootDisplacement(*rootClip, 1.0f - localPhase, 1.0f)
			: m_AnimatedMesh.GetClipRootDisplacement(*rootClip, 0.0f, localPhase);
		return cycles + std::clamp(offset.Dot(rootDirection), 0.0f, 1.0f);
	};
	const float startProgress = rootProgress(phase);
	float sourceStep = phaseStep;
	// Two bounded corrections are sufficient for the original Run curve, and
	// the bounds keep altered clips from pausing or skipping a large pose span.
	for (int i = 0; i < 2; ++i)
	{
		const float traveled = rootProgress(phase + sourceStep) - startProgress;
		if (traveled <= .00001f) break;
		sourceStep = std::clamp(sourceStep * phaseStep / traveled, .75f * phaseStep, 1.25f * phaseStep);
	}
	return sourceStep * duration / deltaTime;
}

void Player::ClearTargetLock()
{
    m_MainTurnActive=false;m_MainTurnTarget=nullptr;
	m_LockOnTarget = nullptr;
	m_TargetLockDistance = 0.0f;
	m_TargetLockViewAngleDeg = 0.0f;
	m_LockOnState = PlayerLockOnState::None;
	m_LockOnTargetVisible = false;
	m_LockOnTargetInCamera = false;
	m_LockOnTargetInFrontOfCamera = false;
	m_LockOnOcclusionElapsedSec = 0.0f;
	m_LockOnScore = 0.0f;
	m_TargetLockHeightDifference = 0.0f;
	m_LockOnRayStart = m_Position;
	m_LockOnRayEnd = m_Position;
	m_LockOnRayHit = m_Position;
	m_LockOnRayHitName.clear();
	if (Game::GetInstance() && Game::GetInstance()->GetCamera())
	{
		Game::GetInstance()->GetCamera()->SetLockOnTarget(false, Vector3::Zero);
	}
}

bool Player::HasLockOnLineOfSight(
	const Enemy& enemy,
	Vector3* hitPosition,
	std::string* hitName) const
{
	// Cameraが壁の反対側やEnemyの背後にあっても誤判定しないよう、実際のPlayer位置を基準にする。
	const Vector3 rayStart = m_Position +
		Vector3(0.0f, (std::max)(GameTuning::Player().LockOnRayOriginHeight, 0.0f), 0.0f);
	const Vector3 rayEnd = enemy.GetPosition() +
		Vector3(0.0f, (std::max)(GameTuning::Player().LockOnRayTargetHeight, 0.0f), 0.0f);
	Vector3 nearestHit = rayEnd;
	std::string nearestName;
	float nearestDistance = (rayEnd - rayStart).Length();
	bool occluded = false;

	if (Game::GetInstance())
	{
		for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
		{
			if (!ground) continue;
			Vector3 obstacleHit;
			std::string obstacleName;
			if (!ground->RaycastVisionObstacle(rayStart, rayEnd, obstacleHit, obstacleName)) continue;
			const float hitDistance = (obstacleHit - rayStart).Length();
			if (hitDistance >= nearestDistance - 0.01f) continue;
			nearestDistance = hitDistance;
			nearestHit = obstacleHit;
			nearestName = obstacleName;
			occluded = true;
		}
	}

	if (hitPosition) *hitPosition = nearestHit;
	if (hitName) *hitName = nearestName;
	return !occluded;
}

bool Player::TryCalculateLockOnScore(
	const Enemy& enemy,
	const Camera& camera,
	float maxDistance,
	float maxAngleDeg,
	float& score,
	float& distance,
	float& angleDeg,
	float& heightDifference) const
{
	Vector3 toEnemy = enemy.GetPosition() - m_Position;
	heightDifference = std::abs(toEnemy.y);
	if (heightDifference > (std::max)(GameTuning::Player().LockOnMaxHeightDifference, 0.0f))
		return false;
	toEnemy.y = 0.0f;
	distance = toEnemy.Length();
	if (distance <= 0.001f || distance > maxDistance) return false;
	toEnemy /= distance;
	const float dot = std::clamp(camera.GetForwardXZ().Dot(toEnemy), -1.0f, 1.0f);
	angleDeg = DirectX::XMConvertToDegrees(std::acos(dot));
	// 距離を主値にし、Camera角度は同距離候補のDebug用補助値にだけ残す。
	score = distance + std::clamp(angleDeg / (std::max)(maxAngleDeg, 0.001f), 0.0f, 4.0f) * 0.001f;
	return true;
}

void Player::UpdateTargetLock()
{
	if (!Game::GetInstance()) return;
	Camera* camera = Game::GetInstance()->GetCamera();
	if (!camera) return;

	const PlayerTuning& tuning = GameTuning::Player();
	const float acquireDistance = (std::max)(tuning.TargetAcquireDistance, 0.1f);
	const float breakDistance = (std::max)(tuning.TargetBreakDistance, acquireDistance);
	const float acquireAngle = std::clamp(tuning.TargetAcquireAngleDeg, 1.0f, 179.0f);
	const std::vector<Enemy*> enemies = Game::GetInstance()->GetObjects<Enemy>();
	const bool ePressed = !DebugTuningOverlay::WantsKeyboardCapture() && Input::IsLockOnPressed();
	if (ePressed && m_LockOnTarget)
	{
#if defined(_DEBUG)
		std::cout << "[LockOn] Released reason=ManualToggle" << std::endl;
#endif
		ClearTargetLock();
		return;
	}

	// 対象が削除された場合も、生ポインタを参照する前に現在のGame所有一覧で確認する。
	if (m_LockOnTarget && std::find(enemies.begin(), enemies.end(), m_LockOnTarget) == enemies.end())
	{
#if defined(_DEBUG)
		std::cout << "[LockOn] Released reason=TargetInvalid" << std::endl;
#endif
		ClearTargetLock();
	}

	// 自動取得は行わない。E/R3が押された瞬間だけ、Player周囲を距離優先で検索する。
	if (!m_LockOnTarget && ePressed)
	{
		Enemy* bestTarget = nullptr;
		float bestScore = (std::numeric_limits<float>::max)();
		float bestDistance = (std::numeric_limits<float>::max)();
		float bestAngle = 0.0f;
		float bestHeightDifference = 0.0f;
		for (Enemy* enemy : enemies)
		{
			if (!enemy || !enemy->IsAlive()) continue;
			float score = 0.0f;
			float distance = 0.0f;
			float angleDeg = 0.0f;
			float heightDifference = 0.0f;
			if (!TryCalculateLockOnScore(*enemy, *camera, acquireDistance, acquireAngle,
				score, distance, angleDeg, heightDifference)) continue;
			if (!HasLockOnLineOfSight(*enemy)) continue;
			// XZ距離を最優先。同距離とみなせる時だけCamera正面に近い方を補助的に選ぶ。
			const bool nearer = !bestTarget || distance < bestDistance - 0.05f;
			const bool sameDistanceAndBetterAngle = bestTarget &&
				std::abs(distance - bestDistance) <= 0.05f && angleDeg < bestAngle;
			if (nearer || sameDistanceAndBetterAngle)
			{
				bestScore = score;
				bestTarget = enemy;
				bestDistance = distance;
				bestAngle = angleDeg;
				bestHeightDifference = heightDifference;
			}
		}
		m_LockOnTarget = bestTarget;
		if (bestTarget)
		{
			m_LockOnState = PlayerLockOnState::LockedVisible;
			m_LockOnTargetVisible = true;
			m_LockOnOcclusionElapsedSec = 0.0f;
			m_LockOnScore = bestScore;
			m_TargetLockDistance = bestDistance;
			m_TargetLockViewAngleDeg = bestAngle;
			m_TargetLockHeightDifference = bestHeightDifference;
#if defined(_DEBUG)
			std::cout << "[LockOn] Acquired mode=MANUAL distance="
				<< bestDistance << " score=" << bestScore << std::endl;
#endif
		}
	}

	if (!m_LockOnTarget)
	{
		return;
	}

	if (!m_LockOnTarget->IsAlive())
	{
#if defined(_DEBUG)
		std::cout << "[LockOn] Released reason=TargetDead" << std::endl;
#endif
		ClearTargetLock();
		return;
	}

	Vector3 toEnemy = m_LockOnTarget->GetPosition() - m_Position;
	m_TargetLockHeightDifference = std::abs(toEnemy.y);
	toEnemy.y = 0.0f;
	m_TargetLockDistance = toEnemy.Length();
	if (m_TargetLockDistance > 0.001f)
	{
		toEnemy /= m_TargetLockDistance;
		const float dot = std::clamp(camera->GetForwardXZ().Dot(toEnemy), -1.0f, 1.0f);
		m_TargetLockViewAngleDeg = DirectX::XMConvertToDegrees(std::acos(dot));
	}
	else
	{
		m_TargetLockViewAngleDeg = 0.0f;
	}
	m_LockOnTargetInFrontOfCamera = camera->GetForwardXZ().Dot(toEnemy) > 0.0f;
	{
		const Vector3 targetPosition = m_LockOnTarget->GetPosition() +
			Vector3(0.0f, (std::max)(tuning.LockOnRayTargetHeight, 0.0f), 0.0f);
		const Matrix world = Matrix::Identity;
		const DirectX::XMVECTOR projected = DirectX::XMVector3Project(
			DirectX::XMLoadFloat3(&targetPosition),
			0.0f, 0.0f,
			static_cast<float>(Application::GetWidth()),
			static_cast<float>(Application::GetHeight()),
			0.0f, 1.0f,
			DirectX::XMLoadFloat4x4(&camera->GetProjectionMatrix()),
			DirectX::XMLoadFloat4x4(&camera->GetViewMatrix()),
			DirectX::XMLoadFloat4x4(&world));
		const float screenX = DirectX::XMVectorGetX(projected);
		const float screenY = DirectX::XMVectorGetY(projected);
		const float screenZ = DirectX::XMVectorGetZ(projected);
		m_LockOnTargetInCamera = m_LockOnTargetInFrontOfCamera &&
			screenZ >= 0.0f && screenZ <= 1.0f &&
			screenX >= 0.0f && screenX <= static_cast<float>(Application::GetWidth()) &&
			screenY >= 0.0f && screenY <= static_cast<float>(Application::GetHeight());
	}

	if (m_TargetLockDistance > breakDistance)
	{
#if defined(_DEBUG)
		std::cout << "[LockOn] Released reason=BreakDistance distance="
			<< m_TargetLockDistance << std::endl;
#endif
		ClearTargetLock();
		return;
	}

	m_LockOnRayStart = m_Position +
		Vector3(0.0f, (std::max)(tuning.LockOnRayOriginHeight, 0.0f), 0.0f);
	m_LockOnRayEnd = m_LockOnTarget->GetPosition() +
		Vector3(0.0f, (std::max)(tuning.LockOnRayTargetHeight, 0.0f), 0.0f);
	const bool wasOccluded = m_LockOnState == PlayerLockOnState::LockedOccluded;
	m_LockOnTargetVisible = HasLockOnLineOfSight(
		*m_LockOnTarget, &m_LockOnRayHit, &m_LockOnRayHitName);
	if (m_LockOnTargetVisible)
	{
		m_LockOnState = PlayerLockOnState::LockedVisible;
		m_LockOnOcclusionElapsedSec = 0.0f;
#if defined(_DEBUG)
		if (wasOccluded) std::cout << "[LockOn] Visibility recovered before timeout" << std::endl;
#endif
	}
	else
	{
		const bool occlusionStarted = !wasOccluded;
		m_LockOnState = PlayerLockOnState::LockedOccluded;
		const int previousQuarterSecond = static_cast<int>(m_LockOnOcclusionElapsedSec * 4.0f);
		m_LockOnOcclusionElapsedSec += Application::GetDeltaTime();
#if defined(_DEBUG)
		if (occlusionStarted)
		{
			std::cout << "[LockOn] Occluded obstacle="
				<< (m_LockOnRayHitName.empty() ? "Unknown" : m_LockOnRayHitName)
				<< std::endl;
		}
		const int currentQuarterSecond = static_cast<int>(m_LockOnOcclusionElapsedSec * 4.0f);
		if (currentQuarterSecond > previousQuarterSecond)
		{
			std::cout << "[LockOn] Occlusion elapsed=" << m_LockOnOcclusionElapsedSec << std::endl;
		}
#endif
		// 遮蔽の猶予中は同じ相手を保持する。Cameraは全Objectの更新後に追従する。
		if (m_LockOnOcclusionElapsedSec >=
			(std::max)(tuning.LockOnOcclusionGraceTime, 0.0f))
		{
#if defined(_DEBUG)
			std::cout << "[LockOn] Released reason=OcclusionTimeout elapsed="
				<< m_LockOnOcclusionElapsedSec << std::endl;
#endif
			ClearTargetLock();
		}
	}
}

void Player::UpdateJump()
{
	const float deltaTime = Application::GetDeltaTime();
	const PlayerTuning& player = GameTuning::Player();
	float groundHeight = 0.0f;
	if (Game::GetInstance())
	{
		const Vector3 rayStart = m_Position + Vector3(
			0.0f, (std::max)(player.GroundRayStartHeight, 0.01f), 0.0f);
		float nearestDistance = (std::numeric_limits<float>::max)();
		for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
		{
			if (!ground) continue;
			Vector3 hitPosition;
			Vector3 hitNormal;
			if (!ground->RaycastGround(
				rayStart, (std::max)(player.GroundRayLength, 0.01f), hitPosition, hitNormal)) continue;
			const float distance = rayStart.y - hitPosition.y;
			if (distance < nearestDistance)
			{
				nearestDistance = distance;
				groundHeight = hitPosition.y;
			}
		}
	}
	const auto followGround = [&]()
	{
		const float followSpeed = (std::max)(player.GroundFollowSpeed, 0.0f);
		if (followSpeed <= 0.0f)
		{
			m_Position.y = groundHeight;
			return;
		}
		const float difference = groundHeight - m_Position.y;
		const float maxMove = followSpeed * deltaTime;
		m_Position.y += std::clamp(difference, -maxMove, maxMove);
	};

	// Jump was removed from gameplay. Retain terrain following and reset
	// legacy phase state so actions and animation always remain grounded.
	m_IsGrounded = true;
	m_JumpState = PlayerJumpState::Grounded;
	m_JumpPhaseElapsedSec = 0.0f;
	m_JumpAnimationRestartPending = false;
	m_VerticalVelocity = 0.0f;
	followGround();
}

int Player::GetAttackResponseIndex() const
{
    // A released short tap may exceed RaiseSec by one frame. That alone must not
    // select the full-charge recovery profile. Damage/charge calculation is unchanged.
    const bool charging = m_ActionState == PlayerActionState::Attack1Anticipation &&
        m_ChargeAttackPhase == ChargeAttackPhase::ChargeHold &&
        m_AttackInputHeld && m_CurrentChargeTimeSec > GameTuning::Action().Attack1ChargeThresholdSec;
    return m_AttackStep == 1 && (m_CurrentAttackFullCharged || charging) ? 3 : std::clamp(m_AttackStep-1,0,2);
}

void Player::ResolveMovementContact()
{
    if (m_ContactResolved) return;
    m_ContactResolved = true;
    if (auto* game=Game::GetInstance()) {
        PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Collision);
        m_Position=game->ResolveCharacterMovement(this,m_ContactFrameStart,m_Position);
    }
    // Ground height belongs to the resolved horizontal position, including
    // attack/dodge travel. Resolve once, before any weapon-query pose too.
    UpdateJump();
}

void Player::ClearBufferedControlInput()
{
    m_GuardPressBufferedDuringHitStop = false;
    m_ActionNotice.Clear();
    m_ParryAttackExpires=-1;
    m_ParriedEnemy=nullptr;
    m_WeaponRecoilAttackExpires=-1;
    m_CounterBuffer=-1;m_JustCounterRemaining=0;
    m_HasPendingParryStun=false;
    m_ComboInputBuffered = false;
    m_ComboInputTimestamp = m_EarlyComboExpires = m_DodgeInputExpires = -1;
    m_DodgeCounterRemainingSec = -1.0f;
    AttackResponseMetrics::consumedInput = AttackResponseMetrics::lastInput;
    AttackResponseMetrics::consumedDodge = AttackResponseMetrics::lastDodge;
}

void Player::BufferGuardPressDuringHitStop()
{
    if (Input::IsGuardPressed()) m_GuardPressBufferedDuringHitStop = true;
}

void Player::UpdateAction()
{
	PlayerActionTuning& action = GameTuning::Action();
	const float deltaTime = Application::GetDeltaTime();
	if (m_FullChargeEffectElapsedSec < (std::max)(action.FullChargeEffectDurationSec, 0.01f))
	{
		m_FullChargeEffectElapsedSec += deltaTime;
	}

	// ツールで最大値を変更した時に現在値が上限を超えないようにする。
	m_Hp = std::clamp(m_Hp, 0.0f, action.MaxHp);
	m_Stamina = std::clamp(m_Stamina, 0.0f, action.MaxStamina);
	const float staminaBeforeAction = m_Stamina;

	// 数値入力中は操作を止める。マウスとパッドのUI占有は各Input問い合わせで判定する。
	const bool canReadActionInput =
		!DebugTuningOverlay::WantsKeyboardCapture() &&
		m_JumpState == PlayerJumpState::Grounded;
	const int responseIndex = GetAttackResponseIndex();
	const auto& response = action.Response[responseIndex];
	const float bufferSec = std::clamp(response.InputBufferSec, 0.0f, 0.166f);
    const float comboBufferSec=std::clamp(response.ComboBufferSec,0.f,.40f);
	const bool attackEdge = AttackResponseMetrics::ConsumeInput(bufferSec);
	const bool dodgeEdge = AttackResponseMetrics::ConsumeDodge(bufferSec);
	const bool attackInput = canReadActionInput && (attackEdge || Input::IsAttackPressed()) &&
        (m_ParryAttackAfter<0 || AttackResponseMetrics::lastInput>m_ParryAttackAfter);
	const bool attackHeld = canReadActionInput && Input::IsAttackHeld();
	const bool attackReleased = canReadActionInput && Input::IsAttackReleased();
	const bool dodgeInput = canReadActionInput && (dodgeEdge || Input::IsDodgePressed());
    if(m_WeaponRecoilElapsed>=0){
        if(attackInput)m_WeaponRecoilAttackExpires=AttackResponseMetrics::lastInput+bufferSec;
        if(dodgeInput)m_DodgeInputExpires=AttackResponseMetrics::lastDodge+bufferSec;
        m_WeaponRecoilElapsed+=deltaTime;
        if(m_WeaponRecoilElapsed<m_WeaponRecoilDuration)return;
        m_WeaponRecoilElapsed=-1;
        if(m_DodgeInputExpires>=AttackResponseMetrics::Now() && m_Stamina>=action.DodgeStaminaCost){
            const auto move=DebugTuningOverlay::WantsKeyboardCapture()?DirectX::XMFLOAT2(0,0):Input::GetMoveInput();
            auto* camera=Game::GetInstance()->GetCamera();
            Vector3 forward=camera?camera->GetForwardXZ():GetForwardXZ();
            if(m_LockOnTarget && m_LockOnTargetVisible){forward=m_LockOnTarget->GetPosition()-m_Position;forward.y=0;if(forward.LengthSquared()>.0001f)forward.Normalize();else forward=GetForwardXZ();}
            const Vector3 right(forward.z,0,-forward.x);
            m_InputDirection=forward*move.y+right*move.x;
            m_DodgeInputExpires=-1;m_WeaponRecoilAttackExpires=-1;StartDodge();return;
        }
        if(m_WeaponRecoilAttackExpires>=AttackResponseMetrics::Now()){m_WeaponRecoilAttackExpires=-1;StartAttack(1,attackHeld);return;}
        m_WeaponRecoilAttackExpires=-1;
    }
    const bool guardHeld = canReadActionInput && Input::IsGuardHeld();
    const bool guardPressed = guardHeld && (Input::IsGuardPressed() || m_GuardPressBufferedDuringHitStop);
    m_GuardPressBufferedDuringHitStop = false;
    if(attackInput || guardPressed)TraceDefense("input_edge");
    if (UpdateDefense(guardHeld, guardPressed, deltaTime)) return;
	if (dodgeInput) m_DodgeInputExpires = AttackResponseMetrics::lastDodge + bufferSec;

	// Idle中だけ新規アクションを開始する。攻撃中の入力は下のコンボ予約で扱う。
	if (m_ActionState == PlayerActionState::Idle)
	{
		bool debugRiposte=false;
#if defined(_DEBUG)
		if(GameTuning::IsOverlayVisible() && !DebugTuningOverlay::WantsKeyboardCapture() &&
			Input::GetKeyTrigger(VK_K) && m_JumpState==PlayerJumpState::Grounded &&
			m_Stamina>=(std::max)(action.AttackStaminaCost,0.f))
		{
			Enemy* nearest=nullptr;float bestDistanceSquared=12.25f;
			for(Enemy* enemy:Game::GetInstance()->GetObjects<Enemy>())
				if(enemy && enemy->IsAlive()){
					Vector3 offset=enemy->GetPosition()-m_Position;offset.y=0;
					const float distanceSquared=offset.LengthSquared();
					if(distanceSquared<bestDistanceSquared){nearest=enemy;bestDistanceSquared=distanceSquared;}
				}
			if(nearest && nearest->ApplyParryStagger(nearest->GetPosition()-m_Position)){
				SetParriedEnemy(nearest);
				debugRiposte=StartAttack(1,false,AttackStart::ParryRiposte);
			}
		}
#endif
		if (!debugRiposte && attackInput)
		{
			const bool riposte=CanStartParryRiposte();
            StartAttack(1,false,riposte?AttackStart::ParryRiposte:AttackStart::Normal);
		}
		else if (dodgeInput)
		{
			StartDodge();
		}
	}
	else
	{
		++m_ActionFrame;
		const float previousActionRate = GetActionNormalizedTime();
		// Accept steering only when its turn fits within the startup budget.
		if (IsAttackState()) UpdateAttackDirectionFromInput();
		m_ActionPhaseElapsedSec += deltaTime;

        const int nextComboAttack = GetNextComboAttack();
        // Early presses expire on the unpaused clock and only enter the existing combo window.
        if (attackInput && nextComboAttack != 0 && !m_ComboInputBuffered)
            m_EarlyComboExpires = AttackResponseMetrics::lastInput + comboBufferSec;
        if (nextComboAttack != 0 && !m_ComboInputBuffered &&
            (attackInput || m_EarlyComboExpires >= AttackResponseMetrics::Now())) {
            if (ActionTimeWindow::Crosses(previousActionRate, GetActionNormalizedTime(),
                GetComboInputStartRate(m_AttackStep), GetComboInputEndRate(m_AttackStep))) {
                m_ComboInputBuffered = true; m_ComboInputTimestamp = AttackResponseMetrics::lastInput; m_EarlyComboExpires = -1;
            }
        }

		if (IsAttackState())
		{
			// 溜め攻撃1はRaiseとChargeHoldを明示的に分ける。
			// Keep the release timestamp separate from the common minimum Raise duration.
			if (m_ActionState == PlayerActionState::Attack1Anticipation && m_AttackUsesChargeInput)
			{
				if (canReadActionInput)
				{
					const bool heldNow = m_ResumeChargeAfterHelp ? Input::IsAttackPhysicallyHeld() : attackHeld;
                    if (m_ResumeChargeAfterHelp && attackHeld) m_ResumeChargeAfterHelp = false;
					m_AttackInputHeld = heldNow;
					if (!m_AttackReleaseRequested && (attackReleased || !heldNow))
					{
						m_AttackReleaseRequested = true;
						m_AttackReleaseTimeSec = m_ActionPhaseElapsedSec;
					}
				}
				const float raiseSec = GetAttackStartupSeconds(1, true);
				const float fullChargeSec = (std::max)(action.Attack1ChargeSec, raiseSec);
				const float thresholdSec = std::clamp(
					action.Attack1ChargeThresholdSec, 0.0f, fullChargeSec - 0.001f);
				m_CurrentChargeTimeSec = std::clamp(
					m_AttackReleaseRequested ? m_AttackReleaseTimeSec : m_ActionPhaseElapsedSec, 0.0f, fullChargeSec);
				m_AttackChargeRatio = std::clamp(m_CurrentChargeTimeSec / fullChargeSec, 0.0f, 1.0f);
				m_AttackChargePowerRatio = m_CurrentChargeTimeSec <= thresholdSec
					? 0.0f
					: std::clamp(
						(m_CurrentChargeTimeSec - thresholdSec) /
						(std::max)(fullChargeSec - thresholdSec, 0.001f), 0.0f, 1.0f);
				m_CurrentAttackFullCharged = m_AttackChargeRatio >= 0.999f;

				if (m_ActionPhaseElapsedSec >= fullChargeSec ||
					(m_AttackReleaseRequested && ((!UsesChargeDrawback() && m_AttackTurnDelaySec <= 0.0f) || m_ActionPhaseElapsedSec >= raiseSec)))
				{
					if(PrepareChargeReleaseFacing())BeginAttack1Swing();
				}
				else if (m_ChargeAttackPhase == ChargeAttackPhase::Raise &&
					m_ActionPhaseElapsedSec >= raiseSec)
				{
					m_ChargeAttackPhase = ChargeAttackPhase::ChargeHold;
				}
			}

			if (((m_ActionState == PlayerActionState::Attack1Anticipation && !m_AttackUsesChargeInput) ||
				m_ActionState == PlayerActionState::Attack2Anticipation ||
				m_ActionState == PlayerActionState::Attack3Anticipation) &&
				m_ActionPhaseElapsedSec >= GetAttackAnticipationSec(m_AttackStep))
			{
				m_ActionPhaseElapsedSec -= GetAttackAnticipationSec(m_AttackStep);
				CommitAttackFacingAtSwing();
				SetAttackState(m_AttackStep, 1);
				EmitAttackNoise();
				m_ActionFrame = static_cast<int>(m_ActionPhaseElapsedSec * 60.0f);
				m_AttackBladeSampleValid = false;
			}
			else if ((m_ActionState == PlayerActionState::Attack1Recovery ||
				m_ActionState == PlayerActionState::Attack2Recovery ||
				m_ActionState == PlayerActionState::Attack3Recovery))
			{
				const float recovery = (std::max)(GetAttackRecoverySec(m_AttackStep), 0.001f);
                const float progress = m_ActionPhaseElapsedSec / recovery;
                const bool moving = !m_ParryFollowUpActive && m_InputDirection.LengthSquared() > 0.001f;
                const bool comboQueued = nextComboAttack != 0 && m_ComboInputBuffered && m_Stamina >= action.AttackStaminaCost;
                const auto idlePair = GetAttackIdlePair(m_AttackStep);
                const bool idleCutReached = !moving && !comboQueued && idlePair.BlendSec >= 0.0f &&
                    idlePair.Cut.SourceEnd < 1.0f && GetAttackMotionNormalized() >= idlePair.Cut.SourceEnd;
                const bool comboOpen = nextComboAttack != 0 &&
                    progress >= RecoveryEditedRate(m_AttackStep,std::clamp(response.ComboRecoveryOpen, 0.5f, 1.0f));
                const bool dodgeOpen = progress >= RecoveryEditedRate(m_AttackStep,std::clamp(response.DodgeRecoveryOpen, 0.5f, 1.0f));
                const bool movementOpen = progress >= RecoveryEditedRate(m_AttackStep,std::clamp(response.MoveRecoveryOpen, 0.5f, 1.0f));
                if (comboOpen) AttackResponseMetrics::ComboOpen();
                if (dodgeOpen) AttackResponseMetrics::DodgeOpen();
                if (progress >= 1.0f || idleCutReached) AttackResponseMetrics::End();
                if(dodgeOpen && canReadActionInput && (dodgeInput || m_DodgeInputExpires>=AttackResponseMetrics::Now()) && m_Stamina<action.DodgeStaminaCost)
                    m_ActionNotice.Denied(ActionFeedback::Action::Dodge);
                else if(comboOpen && m_ComboInputBuffered && m_Stamina<action.AttackStaminaCost)
                    m_ActionNotice.Denied(ActionFeedback::Action::Attack);
                if (dodgeOpen && canReadActionInput && (dodgeInput || m_DodgeInputExpires >= AttackResponseMetrics::Now()) && m_Stamina >= action.DodgeStaminaCost) {
                    AttackResponseMetrics::Log("dodge_executed");
                    StartDodge();
                }
                else if ((comboOpen && comboQueued) || progress >= 1.0f || idleCutReached || (movementOpen && moving)) {
                if (progress < 1.0f && moving && !m_ComboInputBuffered) AttackResponseMetrics::Log("movement_executed");
                // 予約窓は従来どおり。次段の実行は硬直後半から許可する。
				if (comboOpen && m_ComboInputBuffered &&
					m_Stamina >= action.AttackStaminaCost)
				{
					StartAttack(nextComboAttack);
				}
				else
				{
					if (!moving && idlePair.BlendSec >= 0.0f && IsAnimationMeshEnabled() &&
						std::string_view(m_AnimatedMesh.GetCurrentClipName()) == AttackClipName(m_AttackStep))
					{
						// Give every blend mode the actual final attack pose,
						// including pose edits and wall-specific sword posture.
						const float endTime = GetAttackRecoveryTimeAtPose(idlePair.Cut.SourceEnd);
						const float endPose = GetAttackRecoveryMotionNormalized(RecoverySourceRate(m_AttackStep, endTime));
						if (endPose >= m_AnimatedMesh.GetVisualNormalizedTime())
						{
							m_ActionPhaseElapsedSec = endTime;
							UpdateAnimation(0.0f);
						}
					}
					m_ActionState = PlayerActionState::Idle;
					m_ActionFrame = 0;
					m_ActionPhaseElapsedSec = 0.0f;
					m_AttackStep = 0;
					m_ComboInputBuffered = false;
                    const bool parryFinished=m_ParryFollowUpActive;
					ResetAttackChargeState();
                    if(parryFinished)TraceDefense("riposte_enemy_recovery_window_open");
					m_AttackHitTargets.clear();
					m_AttackBladeSampleValid = false;
					m_AttackHitWindowActive = false;
					m_AttackMoveValue = 0.0f;
					m_CurrentAttackMoveDistance = 0.0f;
				}
			}
                }
			UpdateAttackMove();
		}
		else if (m_ActionState == PlayerActionState::DodgeRecovery)
		{
			// Reception, retention and execution are separate. Do not shorten the dodge
			// or extend invulnerability: execute only after its existing recovery ends.
			if (attackInput) m_DodgeCounterRemainingSec = bufferSec;
			else if (m_DodgeCounterRemainingSec >= 0.0f) m_DodgeCounterRemainingSec -= deltaTime;
			UpdateDodgeMove();

			if (m_ActionPhaseElapsedSec >= action.DodgeDurationSec + action.DodgeRecoverySec)
			{
				m_ActionState = PlayerActionState::Idle;
				m_ActionFrame = 0;
				m_ActionPhaseElapsedSec = 0.0f;
				if(canReadActionInput && m_DodgeCounterRemainingSec>=0.f && m_Stamina<action.AttackStaminaCost)
                    m_ActionNotice.Denied(ActionFeedback::Action::Attack);
				if (canReadActionInput && m_DodgeCounterRemainingSec >= 0.0f &&
					m_Stamina >= action.AttackStaminaCost)
				{
					AttackResponseMetrics::Log("dodge_counter_executed");
					StartAttack(1, attackHeld);
				}
				m_DodgeCounterRemainingSec = -1.0f;
			}
		}
		else if (m_ActionState == PlayerActionState::HitReaction)
		{
			UpdateHitKnockback();
			const float hitDuration = (std::max)(action.HitReactionDurationSec, 0.10f);
			if (m_ActionPhaseElapsedSec >= hitDuration)
			{
				m_ActionState = PlayerActionState::Idle;
				m_ActionFrame = 0;
				m_ActionPhaseElapsedSec = 0.0f;
			}
		}
	}

	// 消費保留中も使用中として扱い、長い溜め・連続攻撃の途中で回復しない。
	// バーの減少は振り終わりまで待ち、回復待ち時間は実際に清算した時から数える。
	if (m_PendingAttackStaminaCost > 0.0f)
	{
		m_StaminaRecoveryElapsedSec = 0.0;
	}
	else if (m_Stamina == staminaBeforeAction && deltaTime > 0.0f)
	{
		m_StaminaRecoveryElapsedSec += deltaTime;
		const double delay = (std::max)(0.0f, action.StaminaRegenDelaySec);
		// 待ち時間をまたいだ更新では、待ち時間を過ぎた分だけ回復する。
		const float recoveryDelta = static_cast<float>(std::clamp(
			m_StaminaRecoveryElapsedSec - delay, 0.0, static_cast<double>(deltaTime)));
		const float fullRecoverySec = (std::max)(1.0f / 60.0f, action.StaminaRegenFullSec);
		m_Stamina = (std::min)(action.MaxStamina, m_Stamina + action.MaxStamina * recoveryDelta / fullRecoverySec);
	}
}

bool Player::GetWeaponBlade(WeaponContact::Blade& blade) const
{
    if(!m_UseAnimatedMesh || m_RenderedPlayerModel!=0 || GameTuning::Player().UseAnimatedModel<.5f)return false;
    Matrix hand;if(!m_AnimatedMesh.GetBoneModelTransform("mixamorig:RightHand",hand))return false;
    const Matrix world=hand*GetRenderWorld();
    blade={Vector3::Transform(Vector3(12,8.4f,-2.8f),world),Vector3::Transform(Vector3(90.8f,8.4f,-2.8f),world)};
    return WeaponContact::Finite(blade.Root) && WeaponContact::Finite(blade.Tip) &&
        Vector3::DistanceSquared(blade.Root,blade.Tip)<64;
}
bool Player::UpdateWeaponWallContact()
{
    const auto& cfg=WeaponContact::Settings();WeaponContact::Blade current;
    if(!cfg.WallsEnabled || m_WeaponRecoilElapsed>=0 || !m_AnimatedMesh.HasAnimationClip("AttackDeflected") || !GetWeaponBlade(current)){
        m_PreviousContactBladeValid=false;return false;
    }
    if(!IsAttackActiveFrame()){
        m_PreviousContactBlade=current;m_PreviousContactBladeValid=IsAttackState();return false;
    }
    auto* ground=Game::GetInstance()->GetFirstObject<FieldGround>();if(!ground)return false;
    SurfaceCollision::Hit hit;unsigned tests=0;
    const bool touched=WeaponContact::Probe(ground->GetEffectSurfaces(),m_PreviousContactBlade,current,m_PreviousContactBladeValid,cfg.Radius,hit,tests);
    m_PreviousContactBlade=current;m_PreviousContactBladeValid=true;
    if(touched){StartWeaponRecoil(hit);return true;}
    return false;
}
void Player::StartWeaponRecoil(const SurfaceCollision::Hit& contact)
{
    if(m_WeaponRecoilElapsed>=0 || !m_AnimatedMesh.HasAnimationClip("AttackDeflected"))return;
    const auto shake = SwordImpactShake::Resolve(GetComboStage(),
        m_CurrentAttackFullCharged ? 1.0f : m_AttackChargePowerRatio, SwordImpactShake::Contact::Wall,
        GameTuning::Action().ImpactShakeMaxSec);
    ++m_WeaponWallEvents;
    m_LastWeaponContact=contact.Position;m_LastWeaponContactNormal=contact.Normal;
    m_WeaponRecoilAttackStep=std::clamp(m_AttackStep,1,3);
    const char* recoil=m_WeaponRecoilAttackStep==2?"AttackDeflected02":m_WeaponRecoilAttackStep==3?"AttackDeflected03":"AttackDeflected";
    const std::string recoilClip=m_AnimatedMesh.HasAnimationClip(recoil)?recoil:"AttackDeflected";
    if(WeaponContact::Settings().ReverseEnabled)m_AnimatedMesh.BeginContactReverseRecoil(recoilClip);
    else m_AnimatedMesh.CaptureContactRecoilReference(recoilClip);
    CommitPendingAttackStamina();ResetAttackChargeState(false);
    m_ActionState=PlayerActionState::Idle;m_ActionFrame=0;m_ActionPhaseElapsedSec=0;m_AttackStep=0;
    m_ComboInputBuffered=false;m_AttackHitWindowActive=false;m_AttackBladeSampleValid=false;m_PreviousContactBladeValid=false;
    m_DefensePhase=PlayerDefense::Phase::None;m_CounterBuffer=-1;m_JustCounterRemaining=0;
    m_MoveVelocity={};m_MoveAcceleration={};m_TargetVelocity={};m_CurrentSpeed=0;
    m_AttackDirection=GetForwardXZ();m_CurrentAttackMoveDistance=0;m_AttackMoveValue=0;
    const float seconds=WeaponContact::Settings().RecoilSec;
    m_WeaponRecoilDuration=std::isfinite(seconds)?std::clamp(seconds,.16f,.65f):.32f;
    m_WeaponRecoilElapsed=0;m_WeaponRecoilAttackExpires=-1;
    ClearBufferedControlInput();m_WeaponImpactAge=0;m_WeaponImpactDirection=contact.Normal;
    if(auto* game=Game::GetInstance()){
        if(auto* effects=game->GetFirstObject<WeaponContactEffect>())effects->Emit(contact.Position,contact.Normal,WeaponContactEffect::Cue::Wall);
        game->PlayGuardSound(false, true, &contact.Position);
        game->GetCamera()->RequestShake(shake.Strength, shake.Seconds);
    }
}
void Player::TraceDefense(const char* event,const Enemy* enemy,float damage) const
{
#if defined(_DEBUG)
    static std::ofstream trace("ParryTrace.csv");
    static bool header=false;
    trace.precision(17);
    if(!header){trace<<"time,event,defense,action,step,selected_clip,actual_clip,guard_held,guard_pressed,attack_pressed,attack_held,last_attack,consumed_attack,combo_reserved,counter_buffer,pending_stun,release_required,post_attack_expires,damage,enemy_hp\n";header=true;}
    trace<<AttackResponseMetrics::Now()<<','<<event<<','<<int(m_DefensePhase)<<','<<int(m_ActionState)<<','<<m_AttackStep<<','
        <<SelectAnimationClipName()<<','<<m_AnimatedMesh.GetCurrentClipName()<<','<<Input::IsGuardHeld()<<','<<Input::IsGuardPressed()<<','
        <<Input::IsAttackPressed()<<','<<Input::IsAttackHeld()<<','<<AttackResponseMetrics::lastInput<<','<<AttackResponseMetrics::consumedInput<<','
        <<m_ComboInputBuffered<<','<<m_CounterBuffer<<','<<m_HasPendingParryStun<<','<<m_ParryGuardReleaseRequired<<','<<m_ParryAttackExpires
        <<','<<damage<<','<<(enemy?enemy->GetHp():-1)<<'\n'<<std::flush;
#endif
}

bool Player::UpdateDefense(bool held, bool pressed, float dt)
{
    using P=PlayerDefense::Phase;
    const auto& cfg=PlayerDefense::Settings();
    m_GuardRearm=(std::max)(0.f,m_GuardRearm-dt);
    if(!held)m_ParryGuardReleaseRequired=false;
    if(!cfg.Enabled || !m_DefenseMotionsAvailable || m_Hp<=0 || m_ActionState!=PlayerActionState::Idle){
        m_DefensePhase = P::None;
        return false;
    }
    if(m_DefensePhase==P::None){
        if(m_ParryGuardReleaseRequired)return false;
        if(!held || m_JumpState!=PlayerJumpState::Grounded)return false;
        m_DefensePhase=P::Enter;m_DefenseTime=0;
        // Freeze defense facing independently from movement input. Prefer the
        // visible lock target; without one preserve the direction of the guard.
        m_ParryDirection=GetForwardXZ();
        if(m_LockOnTarget && m_LockOnTargetVisible && m_LockOnTarget->IsAlive()){
            Vector3 toward=m_LockOnTarget->GetPosition()-m_Position;toward.y=0;
            if(toward.LengthSquared()>.0001f){toward.Normalize();m_ParryDirection=toward;}
        }
        m_MainTurnActive=false;
        // A held button may resume blocking after an action, but only a new press opens a parry window.
        m_GuardAge=pressed && m_GuardRearm<=0 ? 0.f : 999.f;
        m_GuardRearm=cfg.RearmSec;
    }
    else m_GuardAge+=dt;
    m_DefenseTime+=dt;
    const char* clip=SelectAnimationClipName();
    const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip);
    const float duration = (std::max)(.01f, m_AnimatedMesh.GetClipDurationSeconds(clip) *
        AnimationTimeMap::PhaseDurationScale(speed, 0.f, 1.f));
    auto change=[&](P next){m_DefensePhase=next;m_DefenseTime=0;};
    if (m_DefensePhase == P::Deflect) {
        if (m_DefenseTime < PlayerDefense::ParryCueDuration(duration)) return true;
        change(P::None);
        m_ParryAttackExpires=-1;m_CounterBuffer=-1;m_JustCounterRemaining=0;m_HasPendingParryStun=false;
        TraceDefense("parry_cue_finished");
        const bool started=StartAttack(PlayerCombo::ParryAttack,false,AttackStart::ParryFollowUp);
        if(started)TraceDefense("automatic_followup_started");
        return started;
    }
    if(m_DefensePhase==P::Enter && m_DefenseTime>=duration)change(P::Hold);
    if((m_DefensePhase==P::Enter || m_DefensePhase==P::Hold) && !held){
        const float heldWeight = m_DefensePhase == P::Enter ? AnimationTimeMap::RetimePose(speed, 0.f, 1.f,
            std::clamp(m_DefenseTime / duration, 0.f, 1.f)) : 1.f;
        change(P::Exit);
        const auto* exitSpeed = m_AnimatedMesh.GetGameplaySpeedMap("GuardExit");
        const float exitProgress = 1.f - heldWeight;
        m_DefenseTime = m_AnimatedMesh.GetClipDurationSeconds("GuardExit") *
            static_cast<float>(exitSpeed ? exitSpeed->EditedAtSource(exitProgress) : exitProgress);
        return true;
    }
    if(m_DefensePhase==P::Exit && m_DefenseTime>=duration)change(P::None);
    return m_DefensePhase!=P::None;
}

PlayerDefense::Result Player::ReceiveEnemyAttack(float damage,const Vector3& from)
{
    using P=PlayerDefense::Phase;using R=PlayerDefense::Result;
    using Reason=PlayerDefense::Reason;
    m_LastDefenseReason=Reason::None;
    TraceDefense("incoming_hit");
    if(damage<=0 || m_Hp<=0)return R::Hit;
    if(IsInvincibleFrame()){
        m_LastDefenseReason=Reason::Invincible;
        return R::Evaded;
    }
    const auto& cfg=PlayerDefense::Settings();Vector3 incoming=from-m_Position;incoming.y=0;
    m_LastDefenseReason=!cfg.Enabled || !m_DefenseMotionsAvailable ? Reason::GuardUnavailable :
        (m_DefensePhase!=P::Enter && m_DefensePhase!=P::Hold) ? Reason::GuardInactive : Reason::OutsideGuardAngle;
    if(damage>0 && m_Hp>0 && cfg.Enabled && m_DefenseMotionsAvailable &&
        (m_DefensePhase==P::Enter || m_DefensePhase==P::Hold) && incoming.LengthSquared()>.0001f){
        incoming.Normalize();
        if(incoming.Dot(GetForwardXZ())>=cfg.FrontDot){
            m_LastDefenseReason=Reason::InsufficientStamina;
            const bool just=m_GuardAge<=cfg.JustWindow;
            const float cost=just?cfg.JustCost:cfg.BlockCost;
            if(m_Stamina>=cost){
                ConsumeStamina(cost);
                m_StaminaRecoveryElapsedSec=0.0;
                if(auto* game=Game::GetInstance()){
                    game->PlayGuardSound(just);
                    const auto& action = GameTuning::Action();
                    const float power = just ? action.ParryCameraShakePower : action.CameraShakePower * .30f;
                    const float seconds = just ? action.ParryCameraShakeSec : action.CameraShakeSec;
                    game->GetCamera()->RequestShake(power,
                        (std::min)(seconds, std::clamp(action.ImpactShakeMaxSec, 0.0f, .4f)));
                    if (just) game->RequestHitStop(std::clamp(action.ParryHitStopSec, 0.0f, .3f));
                    if (just && action.ParryPostEnabled >= .5f)
                        Renderer::TriggerParryPost(action.ParryPostStrength, action.ParryPostDurationSec);
                    WeaponContact::Blade blade;
                    if(GetWeaponBlade(blade))if(auto* effects=game->GetFirstObject<WeaponContactEffect>()){
                        const Vector3 shaft=blade.Tip-blade.Root;
                        const float t=std::clamp((from+Vector3(0,2.5f,0)-blade.Root).Dot(shaft)/(std::max)(shaft.LengthSquared(),.0001f),0.f,1.f);
                        // Project the existing attack-volume event onto the held
                        // blade. This is not an enemy/player triangle collision.
                        effects->Emit(blade.Root+shaft*t,-incoming,just?WeaponContactEffect::Cue::Parry:WeaponContactEffect::Cue::Guard);
                    }
                }
                if(just){
					++m_SuccessfulParries;
                    // Discard pre-success attack/counter reservations. Enemy recoil is
                    // owned by Enemy::InterruptByJustGuard, never by a player auto-attack.
                    ClearBufferedControlInput();
                    m_ParryFollowUpActive=false;
                    m_ParryAttackAfter=AttackResponseMetrics::Now();
                    m_ParryGuardReleaseRequired=true;
                    m_ParryDirection=incoming;
                    m_MainTurnActive=false;
                    m_TargetDirection=incoming;
                    m_Rotation.y=NormalizeRadian(DirectionToYaw(incoming));
                    m_LastDefenseReason=Reason::Parried;
                    m_DefensePhase=P::Deflect;
                    m_DefenseTime=0;
                    TraceDefense("parry_success");
                    return R::Deflected;
                }
                m_WeaponImpactAge=0;m_WeaponImpactDirection=-incoming;
                const float chip=damage*std::clamp(cfg.ChipRatio,0.f,1.f);
				if(m_Hp>chip){m_LastDefenseReason=Reason::Guarded;if(chip>0.0f){m_Hp-=chip;++m_DamageTakenCount;}return R::Blocked;}
                m_LastDefenseReason=Reason::LethalChip;
                m_DefensePhase=P::None;ApplyDamage(chip,from);return R::Hit;
            }
        }
    }
    m_DefensePhase=P::None;ApplyDamage(damage,from);return R::Hit;
}

void Player::SetParriedEnemy(Enemy* enemy)
{
    m_ParriedEnemy=enemy;
    // A successful parry grants exactly one riposte attempt for this target.
    m_ParryRiposteConsumed=false;
}
bool Player::ConsumeStamina(float amount)
{
	if (amount <= 0.0f) return true;
	if (m_Stamina < amount) return false;

	m_Stamina -= amount;
	m_StaminaRecoveryElapsedSec = 0.0;
	return true;
}

void Player::CommitPendingAttackStamina()
{
	const float cost = m_AttackStaminaSwingStarted ? m_PendingAttackStaminaCost : 0.0f;
	// 先に予約を消し、Recovery後の被弾・次段・Resetで二重消費しない。
	m_PendingAttackStaminaCost = 0.0f;
	m_AttackStaminaSwingStarted = false;
	// 実行中にImGuiで最大値を下げた場合も、残量まで清算して負値にはしない。
	ConsumeStamina((std::min)(cost, m_Stamina));
}

bool Player::CanStartParryRiposte() const
{
    if(m_ParryRiposteConsumed || !m_ParriedEnemy || !Game::GetInstance())return false;
    // Compare pointers against the live object list before dereferencing: a
    // defeated target may already have been removed from the scene.
    for(const Enemy* target:Game::GetInstance()->GetObjects<Enemy>())
        if(target==m_ParriedEnemy)
            return target->IsParryRiposteVulnerable() &&
                (target->GetPosition()-m_Position).LengthSquared()<=12.25f;
    return false;
}

bool Player::StartAttack(int attackStep, bool bufferedHeld, AttackStart start)
{
	if (attackStep <= 0 || attackStep > 3)
	{
		return false;
	}

	const bool riposte=start==AttackStart::ParryRiposte;
	Enemy* riposteTarget=riposte?m_ParriedEnemy:nullptr;
	Enemy* pendingParriedEnemy=(riposte || start==AttackStart::ParryFollowUp)?m_ParriedEnemy:nullptr;
	ResetAttackChargeState();
	m_ParriedEnemy=pendingParriedEnemy;
	const bool parryFollowUp = start == AttackStart::ParryFollowUp;
	const float cost = parryFollowUp ? 0.0f : (std::max)(GameTuning::Action().AttackStaminaCost, 0.0f);
	if (m_Stamina < cost)
	{
		m_ActionNotice.Denied(ActionFeedback::Action::Attack);
		return false;
	}
	if(riposte){m_ParryRiposteConsumed=true;TraceDefense("parry_riposte_consumed",riposteTarget);}
	m_ActionNotice.Clear();
	m_PendingAttackStaminaCost = cost;
	m_AttackMotionBlur.BreakContinuity();
	if (cost > 0.0f) m_StaminaRecoveryElapsedSec = 0.0;
	m_ComboMotion = {};
	if (m_ComboInputBuffered && PlayerCombo::NextAttack(m_AttackStep) == attackStep)
	{
		const char* from = AttackClipName(m_AttackStep);
		const char* to = AttackClipName(attackStep);
		const auto& saved = m_SavedComboPairs[m_AttackStep - 1];
		if (saved.BlendSec >= 0.0f)
		{
			m_ComboMotion.EntryStart = GetComboPairCut(m_AttackStep, attackStep).TargetStart;
			m_ComboMotion.EntryBlendSec = AnimationTransition::ComboBlendSeconds(saved.BlendSec, GetAttackAnticipationSec(attackStep));
		}
		else if (const auto* trim = GameTuning::FindTransitionTrim(from, to))
			m_ComboMotion.EntryStart = trim->TargetStart;
		if (attackStep == 2 || saved.BlendSec >= 0.0f)
		{
			const auto animation = GetModelAnimationTuning();
			const int method = animation.ResolveBlendMethod(from, to);
			m_ComboMotion.TravelBlendSec = (std::max)(0.0f, attackStep == 2 ? animation.Attack1To2BlendSec : animation.Attack2To3BlendSec);
			if (method == AnimationTransition::IncomingMotionOffset)
				m_ComboMotion.TravelBlendSec = (std::min)(m_ComboMotion.TravelBlendSec, GetAttackAnticipationSec(attackStep));
			m_ComboMotion.SmoothTravelBlend = method == 2;
		}
	}

	// 攻撃状態へ入り、SelectAnimationClipNameで段数に合った攻撃クリップを選べるようにする。
	// 移動方向は開始時に固定し、攻撃中に入力が変わっても踏み込み方向がぶれないようにする。
	AttackResponseMetrics::Begin(attackStep, attackStep > 1 ? m_ComboInputTimestamp : -1);
	m_ComboInputTimestamp = -1;
	m_EarlyComboExpires = -1;
	m_DodgeInputExpires = -1;
	m_AttackAssistDistance = 0;
	m_AttackStep = attackStep;
	m_ParryFollowUpActive = parryFollowUp;
	m_ParryRiposteActive = riposte;
	m_RiposteContactPaused=false;
	if(riposteTarget)riposteTarget->FaceRiposteTarget(m_Position);
	if(riposte && Game::GetInstance())Game::GetInstance()->GetCamera()->SetRiposteTarget(riposteTarget);
	m_AttackPoseOrigin = GetAttackPoseWorld();
	m_AttackPlantTravelRatio = -1.0f;
	m_ComboInputBuffered = false;
	m_AttackDirection = riposte && riposteTarget ? riposteTarget->GetPosition()-m_Position : parryFollowUp ? m_ParryDirection :
        (m_InputDirection.LengthSquared() > 0.0001f ? m_InputDirection : GetForwardXZ());
	m_AttackDirection.y = 0.0f;
	m_AttackDirection.Normalize();
	if(riposte)m_Rotation.y=DirectionToYaw(m_AttackDirection);
	if (!riposte && !parryFollowUp && m_LockOnTarget && m_LockOnTargetVisible && m_InputDirection.LengthSquared() <= 0.0001f)
	{
		Vector3 toEnemy = m_LockOnTarget->GetPosition() - m_Position;
		toEnemy.y = 0.0f;
		if (toEnemy.LengthSquared() > 0.0001f)
		{
			toEnemy.Normalize();
			const auto& assist = GameTuning::Action().Response[attackStep-1];
            const float yaw = DirectionToYaw(m_AttackDirection);
            const float delta = std::remainder(DirectionToYaw(toEnemy)-yaw, DirectX::XM_2PI);
            const float limit = DirectX::XMConvertToRadians(std::clamp(assist.TurnAssistDeg,0.0f,25.0f));
            const float corrected = yaw + std::clamp(delta,-limit,limit);
            m_AttackDirection = Vector3(std::sin(corrected),0,std::cos(corrected));
            const float distance = (m_LockOnTarget->GetPosition()-m_Position).Length();
            if (std::fabs(delta) <= limit)
                m_AttackAssistDistance=std::clamp(distance-GameTuning::Action().AttackRange,0.0f,std::clamp(assist.ForwardAssist,0.0f,0.4f));
		}
	}
	// 通常移動の残存Velocityを攻撃踏み込みに重ねない。
	// コンボ段間の移動は段別カーブが直接つなぐ。
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_CurrentSpeed = 0.0f;
	m_AttackMoveValue = 0.0f;
	m_CurrentAttackMoveDistance = 0.0f;
	// Mouse right button and controller R2/RT share press/hold/release semantics.
	m_AttackUsesChargeInput = !riposte && attackStep == 1 && (Input::IsAttackPressed() || bufferedHeld);
	if(m_AttackUsesChargeInput && !parryFollowUp){m_AttackDirection=GetForwardXZ();m_AttackAssistDistance=0;}
	m_AttackInputHeld = m_AttackUsesChargeInput;
	SetAttackState(m_AttackStep, 0);
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_AttackHitTargets.clear();
	m_UnawareRearTargets.clear();
	m_AttackBladeRoot = m_Position;
	m_AttackBladeTip = m_Position;
	m_PreviousAttackBladeRoot = m_Position;
	m_PreviousAttackBladeTip = m_Position;
	m_AttackBladeSampleValid = false;
	m_AttackHitWindowActive = false;
	m_AttackNoiseEmitted = false;
	m_AttackFacingOriginYaw = m_AttackTurnFromYaw = m_Rotation.y;
	m_AttackTurnStartSec = 0.0f;
	m_AttackTurnDelaySec = m_AttackTurnDurationSec = riposte || parryFollowUp || m_AttackUsesChargeInput ? 0.0f :
		AttackTurnSeconds(DirectionToYaw(m_AttackDirection) - m_Rotation.y);
	TraceDefense("attack_started");
	return true;
}

void Player::ResetAttackChargeState(bool settleStartedSwing)
{
    m_AttackTurnDelaySec = m_AttackTurnDurationSec = m_AttackTurnStartSec = 0.0f;
    m_ParryFollowUpActive = false;
    m_ParryRiposteActive=false;
    m_RiposteContactPaused=false;
    if(auto* game=Game::GetInstance())game->GetCamera()->SetRiposteTarget(nullptr);
    m_ResumeChargeAfterHelp = false;
	m_ChargeReleaseTurnPending = false;
    m_DodgeCounterRemainingSec = -1.0f;
	// 振る前の中断は無消費。振り始めた攻撃は被弾・死亡などで中断しても一度清算。
	if (settleStartedSwing) CommitPendingAttackStamina();
	else
	{
		m_PendingAttackStaminaCost = 0.0f;
		m_AttackStaminaSwingStarted = false;
	}
	m_AttackInputHeld = false;
	m_AttackReleaseRequested = false;
	m_AttackUsesChargeInput = false;
	m_ChargeAttackPhase = ChargeAttackPhase::None;
	m_CurrentChargeTimeSec = 0.0f;
	m_AttackChargeRatio = 0.0f;
	m_AttackChargePowerRatio = 0.0f;
	m_CurrentAttackFullCharged = false;
	m_Attack1CommittedAnticipationSec = 0.0f;
	m_Attack1SwingStartNormalizedTime = -1.0f;
	m_AttackReleaseTimeSec = -1.0f;
	m_Attack1ReleaseDrawback = 0.0f;
	m_AttackPlantTravelRatio = -1.0f;
	m_AttackPreviewVisualOffset = Vector3::Zero;
	m_AttackBodyTwist = 0;
	m_AnimatedMesh.SetAttack1BodyPose({});
	SetChargePoseLayer(0.0f);
	m_FullChargeEffectPlayed = false;
	m_FullChargeEffectElapsedSec = (std::max)(GameTuning::Action().FullChargeEffectDurationSec, 0.01f);
}

bool Player::PrepareChargeReleaseFacing()
{
    if(!m_ChargeReleaseTurnPending){
        m_ChargeReleaseTurnPending=true;
        // Freeze charge power at release. Turning must not add charge or cost.
        m_AttackReleaseRequested=true;
        m_AttackReleaseTimeSec=m_CurrentChargeTimeSec;
        if(m_InputDirection.LengthSquared()>.0001f){
            m_AttackDirection=m_InputDirection;m_AttackDirection.y=0;m_AttackDirection.Normalize();
        }
        m_AttackTurnFromYaw=m_Rotation.y;m_AttackTurnStartSec=m_ActionPhaseElapsedSec;
        m_AttackTurnDurationSec=AttackTurnSeconds(DirectionToYaw(m_AttackDirection)-m_Rotation.y);
    }
    return m_ActionPhaseElapsedSec-m_AttackTurnStartSec+.000001f>=m_AttackTurnDurationSec;
}

void Player::BeginAttack1Swing()
{
	PlayerActionTuning& action = GameTuning::Action();
	const float raiseSec = GetAttackStartupSeconds(1, true);
	const float fullChargeSec = (std::max)(action.Attack1ChargeSec, raiseSec);
	const float thresholdSec = std::clamp(action.Attack1ChargeThresholdSec, 0.0f, fullChargeSec - 0.001f);
	m_CurrentChargeTimeSec = std::clamp(m_CurrentChargeTimeSec, 0.0f, fullChargeSec);
	m_AttackChargeRatio = std::clamp(m_CurrentChargeTimeSec / fullChargeSec, 0.0f, 1.0f);
	m_AttackChargePowerRatio = m_CurrentChargeTimeSec <= thresholdSec
		? 0.0f
		: std::clamp(
			(m_CurrentChargeTimeSec - thresholdSec) /
			(std::max)(fullChargeSec - thresholdSec, 0.001f), 0.0f, 1.0f);
	m_CurrentAttackFullCharged = m_AttackChargeRatio >= 0.999f;
	m_Attack1CommittedAnticipationSec = std::clamp(
		m_ChargeReleaseTurnPending?m_AttackTurnStartSec:m_ActionPhaseElapsedSec, 0.0f, fullChargeSec);
	m_Attack1ReleaseDrawback = CalculateChargeDrawback(m_CurrentChargeTimeSec);
	m_Attack1SwingStartNormalizedTime = CalculateAttack1ChargePoseNormalized(
		m_Attack1CommittedAnticipationSec,
		m_AttackUsesChargeInput,
		GetAttackResponseIndex());
	if (m_CurrentAttackFullCharged)
	{
		TriggerFullChargeEffect();
	}

	// 溜め率に応じた追加分も振り終わりへ保留する。基礎costを確保した残量までとし、
	// 追加分が足りなくても入力を捨てない既存の威力・Release動作を維持する。
	if (m_AttackChargePowerRatio > 0.0f)
	{
		const float extraCost = (std::max)(
			action.ChargedAttackStaminaCost - action.AttackStaminaCost, 0.0f) *
			m_AttackChargePowerRatio;
		const float availableExtra = (std::max)(m_Stamina - m_PendingAttackStaminaCost, 0.0f);
		m_PendingAttackStaminaCost += (std::min)(extraCost, availableExtra);
	}

	m_AttackInputHeld = false;
	m_AttackReleaseRequested = false;
	m_ChargeAttackPhase = ChargeAttackPhase::Active;
	CommitAttackFacingAtSwing();
	SetAttackState(1, 1);
	m_ActionPhaseElapsedSec = 0.0f;
	m_ActionFrame = 0;
	m_AttackBladeSampleValid = false;
	m_AttackHitWindowActive = false;
	EmitAttackNoise();
}

void Player::UpdateAttackDirectionFromInput()
{
    if(m_ParryFollowUpActive)return;
	// Charge facing is sampled once at release, never during Raise/Hold.
	if(m_AttackStep==1 && m_AttackUsesChargeInput)return;
	if (m_AttackStep < 1 || m_AttackStep > 3 ||
		!(m_ActionState == PlayerActionState::Attack1Anticipation ||
		  m_ActionState == PlayerActionState::Attack2Anticipation ||
		  m_ActionState == PlayerActionState::Attack3Anticipation))
		return;

	if (m_InputDirection.LengthSquared() <= 0.0001f)
		return;

	const auto& action = GameTuning::Action();
	const auto& response = action.Response[GetAttackResponseIndex()];
	// Player movement is already expressed in the active camera/lock-on basis.
	// Use it directly so target auto-facing cannot fight player steering.
	Vector3 candidate = m_InputDirection;
	candidate.y = 0.0f;
	candidate.Normalize();
	if (candidate.Dot(m_AttackDirection) < 0.999999f)
	{
		const float yaw = DirectionToYaw(candidate);
		const float duration = AttackTurnSeconds(yaw - m_Rotation.y);
		const float baseStartup = GetAttackStartupSeconds(m_AttackStep, m_AttackUsesChargeInput) - m_AttackTurnDelaySec;
		const float delay = (std::max)({m_AttackTurnDelaySec,
			AttackTurnSeconds(yaw - m_AttackFacingOriginYaw),
			m_ActionPhaseElapsedSec + duration - baseStartup});
		// Late steering cannot exceed the 0.2 sec budget or snap at swing.
		if (delay > AttackTurnMaxDelaySec + 0.00001f) return;
		m_AttackTurnDelaySec = std::clamp(delay, 0.0f, AttackTurnMaxDelaySec);
		m_AttackTurnFromYaw = m_Rotation.y;
		m_AttackTurnStartSec = m_ActionPhaseElapsedSec;
		m_AttackTurnDurationSec = duration;
		m_AttackDirection = candidate;
	}
	m_TargetDirection = m_AttackDirection;
	m_AttackAssistDistance = 0.0f;
	if (m_LockOnTarget && m_LockOnTargetVisible && m_LockOnTarget->IsAlive())
	{
		Vector3 toEnemy = m_LockOnTarget->GetPosition() - m_Position;
		toEnemy.y = 0.0f;
		const float distance = toEnemy.Length();
		if (distance > 0.0001f)
		{
			toEnemy /= distance;
			const float aimError = std::abs(std::remainder(
				DirectionToYaw(toEnemy) - DirectionToYaw(m_AttackDirection), DirectX::XM_2PI));
			const float assistLimit = DirectX::XMConvertToRadians(
				std::clamp(response.TurnAssistDeg, 0.0f, 25.0f));
			if (aimError <= assistLimit)
				m_AttackAssistDistance = std::clamp(distance - action.AttackRange,
					0.0f, std::clamp(response.ForwardAssist, 0.0f, 0.4f));
		}
	}
}

void Player::UpdateAttackFacing()
{
	if(m_AttackStep==1 && m_AttackUsesChargeInput && !m_ChargeReleaseTurnPending)return;
	if (m_ActionState != PlayerActionState::Attack1Anticipation &&
		m_ActionState != PlayerActionState::Attack2Anticipation &&
		m_ActionState != PlayerActionState::Attack3Anticipation) return;
	const float t = m_AttackTurnDurationSec > 0.00001f ?
		std::clamp((m_ActionPhaseElapsedSec - m_AttackTurnStartSec) / m_AttackTurnDurationSec, 0.0f, 1.0f) : 1.0f;
	const float delta = std::remainder(DirectionToYaw(m_AttackDirection) - m_AttackTurnFromYaw, DirectX::XM_2PI);
	m_Rotation.y = NormalizeRadian(m_AttackTurnFromYaw + delta * t * t * (3.0f - 2.0f * t));
}

void Player::CommitAttackFacingAtSwing()
{
	// Finalize the interpolated preparation yaw and freeze it for the swing.
	m_TargetDirection = m_AttackDirection;
	m_Rotation.y = NormalizeRadian(DirectionToYaw(m_AttackDirection));
}

void Player::EmitAttackNoise()
{
	if (m_AttackNoiseEmitted) return;
	m_AttackNoiseEmitted = true;
	// A swing alerts nearby enemies. Record who was unaware immediately before it.
	if (!m_ParryFollowUpActive)
	{
		if (auto* game = Game::GetInstance())
			for (const Enemy* enemy : game->GetObjects<Enemy>())
				if (enemy->IsAlive() && !enemy->HasDetectedPlayer() && IsBehindEnemy(m_Position, *enemy))
					m_UnawareRearTargets.push_back(enemy);
	}
	EmitActionNoise(EnemyNoiseType::Attack, GameTuning::Action().AttackNoiseRadius);
}

void Player::TriggerFullChargeEffect()
{
	if (m_FullChargeEffectPlayed) return;
	m_FullChargeEffectPlayed = true;
	m_FullChargeEffectElapsedSec = -std::clamp(GameTuning::Action().FullChargeEffectDelaySec, 0.0f, 0.5f);
}
const AttackHitboxTuning& Player::GetAttackHitboxTuning(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	if (attackStep == 2) return action.Attack2Hitbox;
	if (attackStep == 3) return action.Attack3Hitbox;
	return action.Attack1Hitbox;
}

void Player::UpdateAttackHitDetection()
{
	m_AttackHitWindowActive = false;
	if (!IsAttackActiveFrame())
	{
		m_AttackBladeSampleValid = false;
		return;
	}

	const PlayerActionTuning& action = GameTuning::Action();
	const AttackHitboxTuning& hitbox = GetAttackHitboxTuning(m_AttackStep);
	const float windowStart = std::clamp(hitbox.WindowStart, 0.0f, 0.98f);
	const float windowEnd = std::clamp(hitbox.WindowEnd, windowStart + 0.01f, 1.0f);
    const float activeSec = (std::max)(GetAttackActiveSec(m_AttackStep), 0.01f);
    float currentRate = std::clamp(m_ActionPhaseElapsedSec / activeSec, 0.0f, 1.0f);
    float previousRate = std::clamp((m_ActionPhaseElapsedSec - Application::GetDeltaTime()) / activeSec, 0.0f, 1.0f);
    const bool sourceWindow = !m_UseHunterMotionV2 || m_AnimatedMesh.GetGameplaySpeedMap(AttackClipName(m_AttackStep));
    if (sourceWindow)
    {
        const auto animation = GetModelAnimationTuning();
        const auto& phase = GetAnimationPhaseTuning(m_AttackStep == 1 ? "Attack01" : m_AttackStep == 2 ? "Attack02" : "Attack03", animation);
        const float a = std::clamp(phase.AEnd, 0.01f, 0.97f);
        const float b = std::clamp(phase.BEnd, a + 0.01f, 0.99f);
		const float start = m_AttackStep == 1 ? (m_AttackUsesChargeInput ? m_Attack1SwingStartNormalizedTime :
			CalculateAttack1ChargePoseNormalized(GetAttackStartupSeconds(1, false),false,0)) : a;
        auto poseRate = [&](float seconds) {
            return (CalculateAttackSwingPoseNormalized(m_AttackStep, seconds, start,
                m_AttackUsesChargeInput, GetAttackResponseIndex()) - a) / (b - a);
        };
        currentRate = poseRate(m_ActionPhaseElapsedSec);
        previousRate = poseRate((std::max)(0.0f, m_ActionPhaseElapsedSec - Application::GetDeltaTime()));
    }
    // Intersect the complete frame interval with the hit window. A fast frame
    // crossing either boundary must still test that part of the same attack.
    if (currentRate < windowStart || previousRate > windowEnd ||
        (!sourceWindow && currentRate > windowEnd))
    {
        m_AttackBladeSampleValid = false;
        return;
    }
    m_AttackHitWindowActive = true;
    Vector3 forward = m_AttackDirection;
    forward.y = 0.0f;
    if (forward.LengthSquared() <= 0.0001f) forward = GetForwardXZ();
    forward.Normalize();
    const Vector3 right(forward.z, 0.0f, -forward.x);
    struct BladeSample { Vector3 root, tip; };
    std::array<BladeSample, 66> samples{};
    int sampleCount = 0;
    if (m_AttackBladeSampleValid) samples[sampleCount++] = {m_AttackBladeRoot, m_AttackBladeTip};
    WeaponContact::Blade blade;
    if (GetWeaponBlade(blade)) {
        samples[sampleCount++]={blade.Root,blade.Tip};
    }
    else if (m_AnimatedMesh.IsCompactWallAttack()) {
        m_AttackBladeSampleValid=false;
        m_AttackHitWindowActive=false;
        return;
    }
    else if (m_UseHunterMotionV2)
    {
        Matrix weapon;
        if (!m_AnimatedMesh.GetBoneModelTransform("Weapon.R", weapon))
        { m_AttackBladeSampleValid=false; m_AttackHitWindowActive=false; return; }
        const Matrix world = Matrix::CreateScale(m_Scale) * Matrix::CreateRotationY(DirectX::XM_PI) *
            Matrix::CreateRotationY(m_Rotation.y) * Matrix::CreateTranslation(m_Position);
        samples[sampleCount++] = {Vector3::Transform(Vector3(0,0.055f,0), weapon * world),
            Vector3::Transform(Vector3(0,0.91036f,0), weapon * world)};
    }
    else
    {
        const float first = std::clamp(previousRate, windowStart, windowEnd);
        const float last = std::clamp(currentRate, windowStart, windowEnd);
        const int steps = (std::max)(1, static_cast<int>(std::ceil((last - first) * 64.0f)));
        for (int i = 0; i <= steps; ++i)
        {
            const float progress = first + (last - first) * i / steps;
            const float swing = Smooth01((progress - windowStart) / (windowEnd - windowStart));
            const float arc = m_AttackStep == 1 && action.Attack1ReverseArcDirection >= 0.5f ? 1.0f - swing : swing;
            const float angle = DirectX::XMConvertToRadians(hitbox.ArcStartDeg + (hitbox.ArcEndDeg - hitbox.ArcStartDeg) * arc);
            const Vector3 direction = forward * std::cos(angle) + right * std::sin(angle);
            samples[sampleCount++] = {m_Position + forward * hitbox.RootForward + Vector3(0,hitbox.RootHeight,0),
                m_Position + direction * hitbox.Reach + Vector3(0,hitbox.HeightStart + (hitbox.HeightEnd-hitbox.HeightStart)*swing,0)};
        }
    }
    m_PreviousAttackBladeRoot = samples[0].root;
    m_PreviousAttackBladeTip = samples[0].tip;
    m_AttackBladeRoot = samples[sampleCount-1].root;
    m_AttackBladeTip = samples[sampleCount-1].tip;
    m_AttackBladeSampleValid = true;

	const float bladeRadius = (std::max)(hitbox.Radius, 0.01f);
	const float baseEnemyRadius = (std::max)(action.EnemyHitSphereRadius, 0.05f);
	auto* game = Game::GetInstance();
	bool shookCamera = false;
	for (Enemy* enemy : game->GetObjects<Enemy>())
	{
		if (!enemy || !enemy->IsAlive()) continue;
		if (std::find(m_AttackHitTargets.begin(), m_AttackHitTargets.end(), enemy) != m_AttackHitTargets.end()) continue;

		const float enemyScale = enemy->GetModelSizeMultiplier();
		const float enemyRadius = baseEnemyRadius * enemyScale;
		const float collisionRadius = bladeRadius + enemyRadius;
		const Vector3 enemyCenter = enemy->GetPosition() + Vector3(0.0f, action.EnemyHitSphereHeight * enemyScale, 0.0f);
        // Three overlapping body levels cover shoulders and legs as the visible
        // blade sweeps past them. Keep the contact closest to the actual blade.
        const std::array<Vector3,3> bodyCenters{enemyCenter+Vector3(0,enemyRadius*.8f,0),
            enemyCenter,enemyCenter-Vector3(0,enemyRadius*.8f,0)};
        Vector3 closest = m_AttackBladeRoot;
        Vector3 contactMotion = forward;
        float closestDistanceSquared = (std::numeric_limits<float>::max)();
        auto consider = [&](const Vector3& a, const Vector3& b, const Vector3& motion) {
            for(const Vector3& center:bodyCenters){
                const Vector3 candidate = ClosestPointOnSegment(center, a, b);
                const float distance = (center - candidate).LengthSquared();
                if (distance < closestDistanceSquared) { closest=candidate; closestDistanceSquared=distance; contactMotion=motion; }
            }
        };
        for (int i=0; i<sampleCount; ++i)
        {
            // Evaluate the local blade motion at the same blade fraction as contact.
            const Vector3 blade=samples[i].tip-samples[i].root;
            const float fraction=std::clamp((enemyCenter-samples[i].root).Dot(blade)/(std::max)(blade.LengthSquared(),.0001f),0.f,1.f);
            const int j=i>0?i-1:(sampleCount>1?1:0);
            Vector3 motion=Vector3::Lerp(samples[i].root,samples[i].tip,fraction)-Vector3::Lerp(samples[j].root,samples[j].tip,fraction);
            if(i==0)motion=-motion;
            if(motion.LengthSquared()<1e-8f)motion=forward;
			const Vector3 contactTip = samples[i].tip + forward *
				std::clamp(action.SharedAttackForwardBonus, 0.0f, 1.0f);
			consider(samples[i].root, contactTip,motion);
            if (i>0) consider(samples[i-1].tip, samples[i].tip,samples[i].tip-samples[i-1].tip);
        }
		if (closestDistanceSquared > collisionRadius * collisionRadius) continue;
        if(m_ParryFollowUpActive){m_AttackHitTargets.emplace_back(enemy);continue;}
        if(m_ParryRiposteActive && enemy!=m_ParriedEnemy)continue;
        if(m_ParryRiposteActive && !m_RiposteContactPaused){
            // The first blade contact is the enemy's weapon catch. Freeze this
            // pose once; the next update releases into the damaging cut.
            game->PlayParryRiposteSound(closest);
            game->GetCamera()->RequestDirectionalShake(.075f,.16f,contactMotion);
            game->RequestHitStop(.10f);
            m_ActionPhaseElapsedSec=(std::max)(0.f,m_ActionPhaseElapsedSec-Application::GetDeltaTime());
            m_RiposteContactPaused=true;
            return;
        }

		Vector3 away = enemy->GetPosition() - m_Position;
		away.y = 0.0f;
		if (away.LengthSquared() <= 0.0001f) away = forward;
		away.Normalize();
		const float chargedPower = m_AttackStep == 1 ? m_AttackChargePowerRatio : 0.0f;
		const float damageMultiplier = GetCurrentAttackDamageMultiplier();
		const float knockbackMultiplier = 1.0f +
			((std::max)(action.ChargedKnockbackMultiplier, 0.0f) - 1.0f) * chargedPower;
		const float normalAttackWeight = m_CurrentAttackFullCharged ? 0.0f : 1.0f - chargedPower;
		const float comboStop = m_AttackStep == 3 ? 1.5f : (m_AttackStep == 2 ? 1.125f : 1.0f);
		const float hitStopMultiplier = (comboStop + 0.4f * normalAttackWeight +
			((std::max)(action.ChargedHitStopMultiplier, 0.0f) - 1.0f) * chargedPower) *
            SwordImpactShake::ResolveHitStopScale(GetComboStage(), m_CurrentAttackFullCharged ? 1.0f : chargedPower);
		bool rearStrike = IsBehindEnemy(m_Position, *enemy) &&
			std::find(m_UnawareRearTargets.begin(), m_UnawareRearTargets.end(), enemy) != m_UnawareRearTargets.end();
		if (rearStrike)
		{
			const auto offset = Vector3(0.0f, action.EnemyHitSphereHeight, 0.0f);
			Vector3 obstruction;
			std::string obstructionName;
			for (const FieldGround* ground : game->GetObjects<FieldGround>())
				if (ground->RaycastVisionObstacle(m_Position + offset, enemyCenter, obstruction, obstructionName))
				{
					rearStrike = false;
					break;
				}
		}
		const float damage=action.AttackDamage * damageMultiplier * (rearStrike ? 1.5f : 1.0f);
        const bool accepted = enemy->ApplyDamage(
			damage,
			away,
			closest,
			knockbackMultiplier,
			hitStopMultiplier, chargedPower >= 0.99f ? 3 : m_AttackStep - 1,
			Enemy::DamageSource::PlayerSword,
			!m_ParryRiposteActive && m_AttackStep == 1 && m_AttackChargePowerRatio > 0.0f);
        if (accepted) {
            if(m_ParryRiposteActive){
                TraceDefense("parry_riposte_damage",enemy,damage);
                if(auto* effects=game->GetFirstObject<WeaponContactEffect>())effects->Emit(closest,-away,WeaponContactEffect::Cue::FollowUp);
            }
			// 成立した溜め斬りが当たった瞬間の向きで判定する。索敵状態は問わない。
			if (!enemy->IsDungeonBoss() && m_AttackStep == 1 && m_CurrentAttackFullCharged &&
				IsBehindEnemy(m_Position, *enemy) && enemy->IsAlive())
			{
				if (enemy->ApplyKneelStagger(away, true)) SetParriedEnemy(enemy);
			}
			if (rearStrike) m_ActionNotice.RearStrike();
            game->PresentSwordHit({enemy,closest,contactMotion,away,damage,chargedPower,
                hitStopMultiplier,chargedPower>=.99f?3:m_AttackStep-1,GetComboStage(),
                m_CurrentAttackFullCharged,enemy==m_LockOnTarget && m_LockOnTargetVisible,
                !shookCamera,true,m_ParryRiposteActive});
            if(m_ParryRiposteActive)if(auto* blood=game->GetFirstObject<BloodEffect>()){
                blood->EmitHit(enemy,closest,contactMotion,-away,1.f);
                blood->EmitHit(enemy,closest+Vector3(0,.35f,0),contactMotion,-away,1.f);
            }
            shookCamera=true;
            AttackResponseMetrics::Hit();
        }
        m_AttackHitTargets.emplace_back(enemy);
	}
}

void Player::UpdateAttackMove()
{
	if (!IsAttackState() || Application::GetDeltaTime() <= 0.0f) return;
	const float limit = GetAttackTravelLimit(m_AttackStep);
	if (limit <= 0.0f) return;

	float recoveryRate = -1.0f;
	const float motionTime = GetAttackMotionNormalized(&recoveryRate);
	const float swingProgress = recoveryRate >= 0.0f ? 1.0f : IsAttackActiveFrame()
		? std::clamp(m_ActionPhaseElapsedSec / (std::max)(GetAttackActiveSec(m_AttackStep), .001f), 0.0f, 1.0f)
		: 0.0f;
	float progress = EvaluateAttackTravelProgress(motionTime, swingProgress) -
		EvaluateAttackTravelProgress(GetAttackMotionStartNormalized(), 0.0f);
	if (recoveryRate >= 0.0f)
	{
		// A workshop splice skips the movement in the deleted part of the clip too.
		const auto recovery = GetRecoveryTimeMap(m_AttackStep);
		float previous = 0.0f;
		for (const auto& span : recovery.Kept())
		{
			const float begin = static_cast<float>(span.Begin);
			if (begin > recoveryRate) break;
			if (begin > previous)
				progress -= EvaluateAttackTravelProgress(GetAttackRecoveryMotionNormalized(begin), 1.0f)
					- EvaluateAttackTravelProgress(GetAttackRecoveryMotionNormalized(previous), 1.0f);
			previous = static_cast<float>(span.End);
		}
	}

	// Saved combo blends affect the pose while travel keeps its gameplay clock.
	if (recoveryRate < 0.0f && std::strcmp(m_AnimatedMesh.GetCurrentClipName(), AttackClipName(m_AttackStep)) == 0)
	{
		const bool independent = m_ComboMotion.TravelBlendSec >= 0.0f;
		const float duration = independent ? m_ComboMotion.TravelBlendSec : m_AnimatedMesh.GetBlendDurationSeconds();
		if (duration > 0.0f)
		{
			const float current = independent ? m_ComboMotion.TravelBlendElapsed / duration : m_AnimatedMesh.GetBlendRate();
			float weight = std::clamp(current + Application::GetDeltaTime() / duration, 0.0f, 1.0f);
			if (independent ? m_ComboMotion.SmoothTravelBlend : m_AnimatedMesh.GetCrossFadeMethod() == 2)
				weight = Smooth01(weight);
			progress *= weight;
		}
	}

	const float targetDistance = limit * std::clamp(progress, 0.0f, 1.0f);
	const float delta = (std::max)(0.0f, targetDistance - m_CurrentAttackMoveDistance);
	m_Position += m_AttackDirection * delta;
	// Spend the sample even if a wall blocks it. A later frame cannot replay it.
	m_CurrentAttackMoveDistance += delta;
	m_AttackMoveValue = m_CurrentAttackMoveDistance / limit;
}

void Player::FinishAttackActiveFrame()
{
	if (!IsAttackState() || !IsAttackActiveFrame()) return;
	const float duration = GetAttackActiveSec(m_AttackStep);
	if (m_ActionPhaseElapsedSec < duration) return;
	if(m_ParryRiposteActive)if(auto* game=Game::GetInstance())game->GetCamera()->SetRiposteTarget(nullptr);

	// Evaluate the last active pose and its collision before carrying time into recovery.
	m_ActionPhaseElapsedSec -= duration;
	SetAttackState(m_AttackStep, 2);
	m_ActionFrame = static_cast<int>(m_ActionPhaseElapsedSec * 60.0f);
	m_AttackBladeSampleValid = false;
	m_AttackHitWindowActive = false;
}

int Player::GetAttackElapsedFrames() const
{
	return static_cast<int>(GetAttackElapsedSeconds() * 60.0f + 0.5f);
}

float Player::GetAttackElapsedSeconds() const
{
	if (!IsAttackState()) return 0.0f;

	float elapsedSec = m_ActionPhaseElapsedSec;
	if (m_ActionState == PlayerActionState::Attack1Anticipation)
	{
		// 最大溜め到達フレームではTimelineを上限に固定し、直後の自動Swingで
		// 判定・移動・Combo時間が余分に延びないようにする。
		elapsedSec = (std::min)(elapsedSec, GetAttackAnticipationSec(1));
	}
	if (m_ActionState == PlayerActionState::Attack1Active ||
		m_ActionState == PlayerActionState::Attack2Active ||
		m_ActionState == PlayerActionState::Attack3Active)
	{
		elapsedSec += GetAttackAnticipationSec(m_AttackStep);
	}
	else if (m_ActionState == PlayerActionState::Attack1Recovery ||
		m_ActionState == PlayerActionState::Attack2Recovery ||
		m_ActionState == PlayerActionState::Attack3Recovery)
	{
		elapsedSec += GetAttackAnticipationSec(m_AttackStep) + GetAttackActiveSec(m_AttackStep);
	}

	return elapsedSec;
}

float Player::GetAttackTravelLimit(int step) const
{
	if (step < 1 || step > 3 || m_AnimatedMesh.IsCompactWallAttack()) return 0.0f;
	const auto& path = m_AnimatedMesh.GetClipSourcePath(AttackClipName(step));
	if (path.starts_with(MainPlayerMotionPaths::CurrentAttack12Directory))
		return 0.25f * ((step == 1 ? GameTuning::Action().AttackMoveDistance : GetAttackMoveDistance(step)) + m_AttackAssistDistance);
	if (step == 3 && path.starts_with(MainPlayerMotionPaths::HolyBladeDirectory)) return 0.0f;
	// Extend the current opening and finishing steps while keeping the authored travel timing.
	const float scale = PlayerAnimationProfile::IsInheritedSource(path) && step != PlayerCombo::ParryAttack ? 1.12f : 1.0f;
	return GetAttackMoveDistance(step) * scale + m_AttackAssistDistance;
}

float Player::EvaluateAttackTravelProgress(float motionTime, float swingProgress) const
{
	const auto ramp = [](float time, float begin, float end)
	{
		return Smooth01(std::clamp((time - begin) / (end - begin), 0.0f, 1.0f));
	};
	const char* clip = AttackClipName(m_AttackStep);
	const auto& path = m_AnimatedMesh.GetClipSourcePath(clip);
	if (path.starts_with(MainPlayerMotionPaths::CurrentAttack12Directory))
		return ramp(motionTime, .12f, .35f); // The baked short step lifts and plants here.
	if (PlayerAnimationProfile::IsOriginalMotionSource(path))
	{
		if (m_AttackStep == 1) return ramp(motionTime, .31f, .55f);
		if (m_AttackStep == 3) return ramp(motionTime, .19f, .48f);

		// This clip retains forward Hips travel. Use its key differences to shape
		// the step, scaled to the existing gameplay distance and facing direction.
		constexpr float begin = .05f, end = .78f;
		const Matrix world = GetRenderWorld();
		const Vector3 forward = GetForwardXZ();
		const auto projected = [&](float time) {
			return Vector3::TransformNormal(m_AnimatedMesh.GetClipRootDisplacement(clip, begin, time), world).Dot(forward);
		};
		const float span = projected(end);
		if (std::abs(span) > .01f)
			return std::clamp(projected(std::clamp(motionTime, begin, end)) / span, 0.0f, 1.0f);
		return ramp(motionTime, begin, end);
	}
	if (m_AttackStep == 1 && UsesAttack1FullBody())
	{
		const auto& animation = GameTuning::Animation();
		const float begin = std::clamp(animation.Attack1StepStartRate, 0.0f, .25f);
		return ramp(swingProgress, begin, std::clamp(animation.Attack1StepPlantRate, begin + .10f, .85f));
	}
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(clip, animation);
	const float begin = std::clamp(phase.AEnd, .01f, .97f);
	return ramp(motionTime, begin, std::clamp(phase.BEnd, begin + .01f, .99f));
}

void Player::StartDodge()
{
	if (!ConsumeStamina(GameTuning::Action().DodgeStaminaCost))
	{
		m_ActionNotice.Denied(ActionFeedback::Action::Dodge);
		return;
	}
	m_ActionNotice.Clear();

	// 同じフレームに計算済みのカメラ相対WASD方向へ回避する。
	// 無入力時だけPlayer前方を使い、カメラ前へ勝手に吸われないようにする。
	m_DodgeDirection = m_InputDirection;
	const bool backstepWithoutInput = m_DodgeDirection.LengthSquared() <= 0.0001f;
	if (backstepWithoutInput)
	{
		// 無入力回避はPlayerが向いている方向の反対へバックステップする。
		m_DodgeDirection = -GetForwardXZ();
	}
	m_DodgeDirection.Normalize();
	if (backstepWithoutInput)
	{
		// Keep facing the threat when stepping backward. Explicit directional rolls
		// still face their travel direction outside lock-on.
		m_DodgeAnimationClip = "DodgeBack";
	}
	else if (m_LockOnTarget && m_LockOnTargetVisible)
	{
		const Vector3 facing = GetForwardXZ();
		const Vector3 right(facing.z, 0.0f, -facing.x);
		const float forwardAmount = m_DodgeDirection.Dot(facing);
		const float rightAmount = m_DodgeDirection.Dot(right);
		if (std::fabs(forwardAmount) >= std::fabs(rightAmount))
		{
			m_DodgeAnimationClip = forwardAmount >= 0.0f ? "DodgeForward" : "DodgeBack";
		}
		else
		{
			m_DodgeAnimationClip = rightAmount >= 0.0f ? "DodgeRight" : "DodgeLeft";
		}
	}
	else
	{
		// 非ロック中は移動方向へ身体ごと向けるため、前回避モーションが移動と一致する。
		m_DodgeAnimationClip = "DodgeForward";
		m_TargetDirection = m_DodgeDirection;
		m_Rotation.y = DirectionToYaw(m_DodgeDirection);
	}

	m_DodgeStartPosition = m_Position;
	m_DodgeEndPosition = m_Position + m_DodgeDirection * GameTuning::Action().DodgeDistance;
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_CurrentSpeed = 0.0f;

	m_EarlyComboExpires = -1;
	m_DodgeInputExpires = -1;
	m_ActionState = PlayerActionState::DodgeRecovery;
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_DodgeNoiseEmitted = false;
	m_DodgeSoundPlayed = false;
	m_AttackStep = 0;
	m_ComboInputBuffered = false;
	ResetAttackChargeState();
	m_AttackMoveValue = 0.0f;
	m_CurrentAttackMoveDistance = 0.0f;
}

void Player::TriggerDebugHitReaction()
{
	if (m_ActionState != PlayerActionState::Idle || m_JumpState != PlayerJumpState::Grounded) return;
	m_ActionState = PlayerActionState::HitReaction;
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_AttackStep = 0;
	m_ComboInputBuffered = false;
	ResetAttackChargeState();
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_CurrentSpeed = 0.0f;
	m_HitKnockbackStartPosition = m_Position;
	m_HitKnockbackEndPosition = m_Position;
	m_HitAnimationRestartPending = true;
}

void Player::ApplyDamage(float damage, const Vector3& attackerPosition)
{
	if (m_AttackAnimationPreviewEnabled) return;
	if (damage <= 0.0f || m_Hp <= 0.0f || IsInvincibleFrame()) return;
    m_DefensePhase=PlayerDefense::Phase::None;m_CounterBuffer=-1;m_JustCounterRemaining=0;
    m_HasPendingParryStun=false;
    m_WeaponRecoilElapsed=-1;m_WeaponRecoilAttackExpires=-1;m_PreviousContactBladeValid=false;
    m_WeaponImpactAge=.2f;m_WeaponImpactDirection={};
    if(auto* game=Game::GetInstance())if(auto* blood=game->GetFirstObject<BloodEffect>()) {
        Vector3 outward=attackerPosition-m_Position;outward.y=0;
        outward=BodyBlood::Unit(outward,-GetForwardXZ());
        // Enemy melee uses an attack volume, not a weapon triangle contact.
        // Reproject its incoming side onto this player's final rendered pose.
        blood->EmitHit(this,m_Position+Vector3(0,2.6f,0)+outward*1.15f,-outward,outward,0);
    }
	m_Hp = (std::max)(0.0f, m_Hp - damage);
	++m_DamageTakenCount;

	Vector3 away = m_Position - attackerPosition;
	away.y = 0.0f;
	if (away.LengthSquared() <= 0.0001f)
	{
		away = -GetForwardXZ();
	}
	away.Normalize();
	m_LastHitAwayDirection = away;
	m_HitKnockbackStartPosition = m_Position;
	m_HitKnockbackEndPosition = m_Position + away * GameTuning::Action().HitKnockbackDistance;

	// HPが0なら被弾から死亡へ直接つなぎ、以後の入力・攻撃・回避を停止する。
	m_ActionState = m_Hp > 0.0f ? PlayerActionState::HitReaction : PlayerActionState::Dead;
	m_ActionFrame = 0;
	m_ActionPhaseElapsedSec = 0.0f;
	m_AttackStep = 0;
	m_ComboInputBuffered = false;
	ResetAttackChargeState();
	m_AttackHitTargets.clear();
	m_AttackBladeSampleValid = false;
	m_AttackHitWindowActive = false;
	m_AttackMoveValue = 0.0f;
	m_CurrentAttackMoveDistance = 0.0f;
	m_MoveVelocity = Vector3::Zero;
	m_MoveAcceleration = Vector3::Zero;
	m_TargetVelocity = Vector3::Zero;
	m_CurrentSpeed = 0.0f;
	m_HitAnimationRestartPending = m_Hp > 0.0f;
	m_DeathAnimationRestartPending = m_Hp <= 0.0f;
	const ControllerTuning& controller = GameTuning::Controller();
	Input::SetVibration(
		static_cast<int>((std::max)(controller.RumbleFrames, 0.0f)),
		std::clamp(controller.RumblePower * (m_Hp <= 0.0f ? 1.5f : 1.0f), 0.0f, 1.0f));
	if (m_Hp <= 0.0f)
	{
		ClearTargetLock();
		m_JumpState = PlayerJumpState::Grounded;
		m_VerticalVelocity = 0.0f;
	}
	if (auto* game=Game::GetInstance()) {
        game->PlayHitSound();
        game->GetCamera()->RequestShake(GameTuning::Action().CameraShakePower*.75f,
            (std::min)(GameTuning::Action().CameraShakeSec,GameTuning::Action().ImpactShakeMaxSec));
    }
}

void Player::UpdateHitKnockback()
{
	const float duration = (std::max)(GameTuning::Action().HitKnockbackDurationSec, 0.01f);
	const float rate = std::clamp(m_ActionPhaseElapsedSec / duration, 0.0f, 1.0f);
	const float smoothRate = rate * rate * (3.0f - 2.0f * rate);
	m_Position = Vector3::Lerp(m_HitKnockbackStartPosition, m_HitKnockbackEndPosition, smoothRate);
}

void Player::UpdateDodgeMove()
{
	const PlayerActionTuning& action = GameTuning::Action();
	const float rawRate = std::clamp(
		m_ActionPhaseElapsedSec / (std::max)(action.DodgeDurationSec, 0.001f),
		0.0f, 1.0f);

	// 最初と最後を少しなめらかにする補間。後で回避アニメーションを入れた時も見た目が合わせやすい。
	const float smoothRate = rawRate * rawRate * (3.0f - 2.0f * rawRate);
	const float groundedHeight=m_Position.y;
	m_Position = Vector3::Lerp(m_DodgeStartPosition, m_DodgeEndPosition, smoothRate);
	m_Position.y=groundedHeight; // Dodge owns XZ; terrain following owns Y.
}

int Player::SecondsToFrames(float seconds) const
{
	return (std::max)(1, static_cast<int>(seconds * 60.0f));
}





float Player::GetAttackAnticipationSec(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	const bool charged = attackStep == 1 && m_AttackUsesChargeInput;
	const float raiseSec = GetAttackStartupSeconds(attackStep, charged);
	if (!charged) return raiseSec;
	if (m_ActionState == PlayerActionState::Attack1Anticipation)
		return (std::max)(action.Attack1ChargeSec, raiseSec);
	return std::clamp(
		m_Attack1CommittedAnticipationSec, 0.0f,
		(std::max)(action.Attack1ChargeSec, raiseSec));
}

float Player::GetAttackStartupSeconds(int step, bool charged) const
{
	const auto& action = GameTuning::Action();
	const float seconds = step == 2 ? action.Attack2AnticipationSec :
		step == 3 ? action.Attack3AnticipationSec : (std::max)(action.Attack1RaiseSec, 0.001f);
	const char* clip = AttackClipName(step);
	const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip);
	float duration = seconds;
	if (speed) {
	const auto animation = GetModelAnimationTuning();
	const float aEnd = std::clamp(GetAnimationPhaseTuning(clip, animation).AEnd, .01f, .97f);
	const float begin = step == 2 ? animation.Attack2StartNormalizedTime :
		step == 3 ? animation.Attack3StartNormalizedTime : 0.0f;
	const bool raiseOnly = step == 1 && (charged || UsesChargeDrawback() || m_UseHunterMotionV2);
	const float end = raiseOnly ? std::clamp(animation.Attack1RaiseEndNormalizedTime, .001f, aEnd - .001f) : aEnd;
	const float scaled = seconds * speed->DurationScale(std::clamp(begin, 0.0f, (std::max)(0.f, end - .001f)), end);
	// Charge power and automatic release remain tied to held input time.
	duration = step == 1 && charged ? std::clamp(scaled, .001f, (std::max)(action.Attack1ChargeSec, .001f)) : scaled;
	}
	return duration + (IsAttackState() && step == m_AttackStep && !m_ParryFollowUpActive ? m_AttackTurnDelaySec : 0.0f);
}

#include "Attack1FullBody.inl"

bool Player::UsesChargeDrawback() const
{
	return m_UseAnimatedMesh && !m_UseHunterMotionV2 && GameTuning::Animation().ChargeDrawbackEnabled >= 0.5f;
}

float Player::GetChargePreviewStartupSeconds(float releaseSeconds) const
{
	const auto& action = GameTuning::Action();
	const float raise = GetAttackStartupSeconds(1, true);
	const float release = std::clamp(releaseSeconds,0.001f,(std::max)(action.Attack1ChargeSec,raise));
	return UsesChargeDrawback() ? (std::max)(raise,release) : release;
}

float Player::CalculateChargeDrawback(float heldSeconds) const
{
	if (!UsesChargeDrawback()) return 0.0f;
	const auto& action = GameTuning::Action();
	const float raise = GetAttackStartupSeconds(1, true);
	const float hold = (std::max)(action.Attack1ChargeSec-raise,0.001f);
	const float progress = std::clamp((heldSeconds-raise)/hold,0.0f,1.0f);
	return Smooth01(std::pow(progress,std::clamp(GameTuning::Animation().ChargeDrawbackCurve,0.5f,3.0f)));
}

float Player::CalculateDrawbackRelease(float releaseAmount, float swingSeconds) const
{
	const float duration = std::clamp(GameTuning::Animation().ChargeDrawbackReleaseSec,
		0.001f,(std::max)(0.001f,GetAttackActiveSec(1)*0.5f));
	return releaseAmount * (1.0f-Smooth01(std::clamp(swingSeconds/duration,0.0f,1.0f)));
}

void Player::SetChargePoseLayer(float amount)
{
	m_CurrentDrawbackAmount = UsesChargeDrawback() ? std::clamp(amount,0.0f,1.0f) *
		std::clamp(GameTuning::Animation().ChargeDrawbackStrength,0.0f,1.5f) : 0.0f;
	const auto& model = GameTuning::Player();
	const Matrix inverseAxis = Matrix::CreateFromYawPitchRoll(
		DirectX::XMConvertToRadians(model.AnimatedModelYawOffsetDeg),
		DirectX::XMConvertToRadians(model.AnimatedModelPitchOffsetDeg),
		DirectX::XMConvertToRadians(model.AnimatedModelRollOffsetDeg)).Invert();
	m_AnimatedMesh.SetChargeDrawback(m_CurrentDrawbackAmount,
		Vector3::TransformNormal(-Vector3::UnitZ,inverseAxis),
		Vector3::TransformNormal(-Vector3::UnitY,inverseAxis),GameTuning::Animation().Attack1ChargeTwistDeg);
}

float Player::GetAttack1RaiseProgress(float normalizedTime, float* rate) const
{
	const auto& animation = GameTuning::Animation();
	const float t = std::clamp(normalizedTime, 0.0f, 1.0f);
	const float start = std::clamp(animation.Attack1RaiseDecelStart, 0.50f, 0.90f);
	const float strength = std::clamp(animation.Attack1RaiseDecelStrength, 0.0f, 0.15f);
	const float width = 1.0f - start;
	const float u = std::clamp((t - start) / width, 0.0f, 1.0f);
	// Integrate a bounded velocity reduction into the existing 1.1-0.2t velocity.
	// This is the sole Raise mapping, not another playback multiplier. Unit area
	// preserves RaiseSec; default early speed changes only +0.91%. Position and
	// velocity are continuous at start, and the terminal velocity remains positive.
	const float area = 1.0f - strength * width * 0.5f;
	if (rate) *rate = (1.1f - 0.2f*t - strength*u*u*(3.0f-2.0f*u)) / area;
	return (t + 0.1f*t*(1.0f-t) - strength*width*(u*u*u-0.5f*u*u*u*u)) / area;
}

float Player::GetAttack1RaisePlaybackRate() const
{
	if (!UsesChargeDrawback() || !UsesAttack1FullBody()) return 0;
	if (m_AttackAnimationPreviewEnabled ? m_AttackAnimationPreviewStep!=1 :
		m_ActionState!=PlayerActionState::Attack1Anticipation) return 0;
	const float elapsed = m_AttackAnimationPreviewEnabled ? m_AttackAnimationPreviewElapsedSec : m_ActionPhaseElapsedSec;
	const bool charged = m_AttackAnimationPreviewEnabled ? m_AttackAnimationPreviewCharged : m_AttackUsesChargeInput;
	const float duration = GetAttackStartupSeconds(1, charged);
	if (elapsed >= duration) return 0;
	float rate; GetAttack1RaiseProgress(elapsed/duration,&rate);
	const auto& a=GameTuning::Animation();
	const float end=std::clamp(a.Attack1RaiseEndNormalizedTime,0.001f,std::clamp(a.Attack1Phase.AEnd,0.01f,0.97f)-0.001f);
	return m_AnimatedMesh.GetClipDurationSeconds("Attack01")*end*rate/duration;
}

float Player::CalculateAttack1ChargePoseNormalized(
	float elapsedSec,
	bool useChargeInput,
	int responseIndex) const
{
	if(useChargeInput && m_ChargeReleaseTurnPending && !m_AttackAnimationPreviewEnabled && m_ActionState==PlayerActionState::Attack1Anticipation)
		elapsedSec=(std::min)(elapsedSec,m_AttackTurnStartSec);
	const PlayerActionTuning& action = GameTuning::Action();
	const AnimationTuning animation = GetModelAnimationTuning();
	const AnimationPhaseTuning& phase = animation.Attack1Phase;
	const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
	const float raiseEnd = std::clamp(
		animation.Attack1RaiseEndNormalizedTime,
		0.001f,
		aEnd - 0.001f);
	const float raiseSec = GetAttackStartupSeconds(1, useChargeInput);
	const float fullChargeSec = (std::max)(action.Attack1ChargeSec, raiseSec);
	const float holdSec = (std::max)(fullChargeSec - raiseSec, 0.001f);
	const float variantSpeed = std::clamp(
		useChargeInput ? animation.Attack1Speed : animation.Attack1NoChargeSpeed,
		0.10f, 4.0f);
	const auto& response = action.Response[std::clamp(responseIndex, 0, 3)];
	const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap("Attack01");
	const float clampedElapsed = std::clamp(elapsedSec, 0.0f, fullChargeSec);
	if (UsesChargeDrawback())
	{
		// Same Raise for tap and hold, then hold A. B is a bounded local rotation
		// layer, rather than slow playback of the rest of the attack clip.
		if (UsesAttack1FullBody())
		{
			const float t=std::clamp(clampedElapsed/raiseSec,0.0f,1.0f);
			return AnimationTimeMap::RetimePose(speed, 0.f, raiseEnd, raiseEnd * GetAttack1RaiseProgress(t));
		}
		return AnimationTimeMap::RetimePose(speed, 0.f, raiseEnd, raiseEnd *
			ShapeAttackPhaseProgress(clampedElapsed / raiseSec,
				phase.ASpeed * animation.Attack1RaisePlaybackSpeed * action.Response[0].StartupRate));
	}
	if (!useChargeInput && !m_UseHunterMotionV2)
	{
		// A normal startup ends at the swing pose, not the charge-only Raise pose.
		return AnimationTimeMap::RetimePose(speed, 0.f, aEnd, aEnd * ShapeAttackPhaseProgress(elapsedSec / raiseSec,
			phase.ASpeed * animation.Attack1RaisePlaybackSpeed * response.StartupRate * variantSpeed));
	}

	if (clampedElapsed < raiseSec)
	{
		const float rate = ShapeAttackPhaseProgress(
			clampedElapsed / raiseSec,
			phase.ASpeed * animation.Attack1RaisePlaybackSpeed *
			response.StartupRate * variantSpeed);
		return AnimationTimeMap::RetimePose(speed, 0.f, raiseEnd, raiseEnd * rate);
	}

	const float holdElapsedSec = clampedElapsed - raiseSec;
	if (holdElapsedSec < holdSec)
	{
		const float rate = ShapeAttackPhaseProgress(
			holdElapsedSec / holdSec,
			phase.ASpeed * animation.Attack1ChargePlaybackSpeed *
			response.StartupRate * variantSpeed);
		return AnimationTimeMap::RetimePose(speed, raiseEnd, aEnd, std::lerp(raiseEnd, aEnd, rate));
	}

	const float loopRange = std::clamp(
		action.Attack1FullChargeLoopRangeNormalized,
		0.0f,
		(std::min)(aEnd - raiseEnd, 0.05f));
	const float loopHz = (std::max)(action.Attack1FullChargeLoopHz, 0.01f);
	const float phaseRadians = (holdElapsedSec - holdSec) * DirectX::XM_2PI * loopHz;
	// Start the optional hold loop at AEnd, continuous with automatic release.
	const float wave = m_UseHunterMotionV2 ? 0.5f + 0.5f * std::sin(phaseRadians)
		: 0.5f - 0.5f * std::cos(phaseRadians);
	return aEnd - loopRange * wave;
}

float Player::CalculateAttackSwingPoseNormalized(int attackStep, float elapsedSec,
	float startNormalized, bool useChargeInput, int responseIndex) const
{
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(
		attackStep == 1 ? "Attack01" : attackStep == 2 ? "Attack02" : "Attack03", animation);
	const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
	const float bEnd = std::clamp(phase.BEnd, aEnd + 0.01f, 0.99f);
	const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(AttackClipName(attackStep));
	float rate = std::clamp(elapsedSec / (std::max)(GetAttackActiveSec(attackStep), 0.01f), 0.0f, 1.0f);
	float start = aEnd;
	if (attackStep == 1)
	{
		const float variant = std::clamp(useChargeInput ? animation.Attack1Speed : animation.Attack1NoChargeSpeed, 0.1f, 4.0f);
		start = startNormalized >= 0.0f ? std::clamp(startNormalized, 0.0f, aEnd) : aEnd;
		if (m_UseHunterMotionV2)
		{
			// Preserve the separately authored Hunter timing profile.
			const float catchUp = std::clamp(GameTuning::Action().Attack1Hitbox.WindowStart, 0.05f, 0.45f);
			if (start < aEnd - 0.0001f)
			{
				if (rate < catchUp) return AnimationTimeMap::RetimePose(speed, start, aEnd,
					start + (aEnd - start) * ShapeAttackPhaseProgress(rate / catchUp, variant));
				rate = (rate - catchUp) / (1.0f - catchUp);
			}
			start = aEnd;
		}
		// Early release traverses the remaining motion continuously. Do not squeeze
		// the missing Raise into the old 26 ms hit-window lead-in.
		rate = std::pow(rate, 1.0f / std::clamp(animation.Attack1ActivePlaybackSpeed * variant, 0.1f, 8.0f));
	}
	const auto& response = GameTuning::Action().Response[std::clamp(responseIndex, 0, 3)];
	rate = ShapeAttackPhaseProgress(rate, std::clamp(phase.BSpeed * response.SwingRate, 0.5f, 2.0f));
	return AnimationTimeMap::RetimePose(speed, start, bEnd, start + (bEnd - start) * rate);
}

float Player::GetAttackMotionNormalized(float* recoveryRate) const
{
	if (recoveryRate) *recoveryRate = -1.0f;
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(AttackClipName(m_AttackStep), animation);
	const float aEnd = std::clamp(phase.AEnd, .01f, .97f);
	const int response = GetAttackResponseIndex();
	if (IsAttackActiveFrame())
	{
		const float start = m_AttackStep != 1 ? aEnd : m_AttackUsesChargeInput
			? m_Attack1SwingStartNormalizedTime
			: CalculateAttack1ChargePoseNormalized(GetAttackStartupSeconds(1, false), false, 0);
		return CalculateAttackSwingPoseNormalized(m_AttackStep, m_ActionPhaseElapsedSec, start,
			m_AttackUsesChargeInput, response);
	}
	if (m_ActionState == PlayerActionState::Attack1Recovery ||
		m_ActionState == PlayerActionState::Attack2Recovery || m_ActionState == PlayerActionState::Attack3Recovery)
	{
		const float rate = RecoverySourceRate(m_AttackStep, m_ActionPhaseElapsedSec);
		if (recoveryRate) *recoveryRate = rate;
		return GetAttackRecoveryMotionNormalized(rate);
	}
	if (m_AttackStep == 1)
		return CalculateAttack1ChargePoseNormalized(m_ActionPhaseElapsedSec, m_AttackUsesChargeInput, response);

	const float start = GetAttackMotionStartNormalized();
	const float rate = m_ActionPhaseElapsedSec / (std::max)(GetAttackAnticipationSec(m_AttackStep), .01f);
	return AnimationTimeMap::RetimePose(m_AnimatedMesh.GetGameplaySpeedMap(AttackClipName(m_AttackStep)),
		start, aEnd, start + (aEnd - start) * ShapeAttackPhaseProgress(rate,
			phase.ASpeed * GameTuning::Action().Response[response].StartupRate));
}

float Player::GetAttackRecoveryTimeAtPose(float sourcePose) const
{
	const auto map = GetRecoveryTimeMap(m_AttackStep);
	const float duration = GetRawAttackRecoverySec(m_AttackStep) * static_cast<float>(map.Length());
	float low = 0.0f, high = 1.0f;
	if (sourcePose <= GetAttackRecoveryMotionNormalized(low)) return 0.0f;
	if (sourcePose >= GetAttackRecoveryMotionNormalized(high)) return duration;
	for (int i = 0; i < 18; ++i)
	{
		const float middle = 0.5f * (low + high);
		if (GetAttackRecoveryMotionNormalized(middle) < sourcePose) low = middle;
		else high = middle;
	}
	return static_cast<float>(map.NormalizedAtSource(high)) * duration;
}

AnimationTransition::Trim Player::GetComboPairCut(int from, int to) const
{
	const auto animation = GetModelAnimationTuning();
	const auto& source = GetAnimationPhaseTuning(AttackClipName(from), animation);
	const auto& target = GetAnimationPhaseTuning(AttackClipName(to), animation);
	const float activeStart = std::clamp(source.AEnd, .01f, .97f);
	return AnimationTransition::ProtectComboFrames(m_SavedComboPairs[from - 1].Cut,
		std::clamp(source.BEnd, activeStart + .01f, .99f), std::clamp(target.AEnd, .01f, .97f));
}

float Player::GetAttackVisualMotionNormalized(float& recoveryRate)
{
	const float source = GetAttackMotionNormalized(&recoveryRate);
	if (recoveryRate < 0.0f)
	{
		if (m_ComboMotion.EntryStart < 0.0f || IsAttackActiveFrame()) return source;
		const auto animation = GetModelAnimationTuning();
		const auto& phase = GetAnimationPhaseTuning(AttackClipName(m_AttackStep), animation);
		const float end = m_AttackStep == 1 ? CalculateAttack1ChargePoseNormalized(
			GetAttackStartupSeconds(1, m_AttackUsesChargeInput), m_AttackUsesChargeInput, GetAttackResponseIndex()) :
			std::clamp(phase.AEnd, .01f, .97f);
		const float start = GetAttackMotionStartNormalized();
		if (m_ComboMotion.EntryBlendSec >= 0.0f)
			return AnimationTimeMap::RetimePose(m_AnimatedMesh.GetGameplaySpeedMap(AttackClipName(m_AttackStep)),
				m_ComboMotion.EntryStart, end, AnimationTransition::ComboStartupPose(m_ComboMotion.EntryStart, end, m_ActionPhaseElapsedSec,
					GetAttackAnticipationSec(m_AttackStep), phase.ASpeed * GameTuning::Action().Response[GetAttackResponseIndex()].StartupRate));
		if (end <= start + .001f || source >= end) return source;
		const float cut = std::clamp(m_ComboMotion.EntryStart, 0.0f, end - .001f);
		return std::lerp(cut, end, std::clamp((source - start) / (end - start), 0.0f, 1.0f));
	}

	const int nextAttack = GetNextComboAttack();
	const auto& action = GameTuning::Action();
	const bool queued = nextAttack != 0 && m_ComboInputBuffered && m_Stamina >= action.AttackStaminaCost;
	const float elapsed = m_ActionPhaseElapsedSec;
	if (m_ComboMotion.ExitAnchorSec < 0.0f)
	{
		if (!queued) return source;
		const bool saved = m_SavedComboPairs[m_AttackStep - 1].BlendSec >= 0.0f;
		const auto* legacy = saved ? nullptr : GameTuning::FindTransitionTrim(AttackClipName(m_AttackStep), AttackClipName(nextAttack));
		if (!saved && !legacy) return source;
		const float cut = saved ? GetComboPairCut(m_AttackStep, nextAttack).SourceEnd : legacy->SourceEnd;
		if (!saved && cut >= 1.0f) return source;

		// Retime only the recovery that is still ahead. The combo gate, hit
		// windows, and root travel continue using the original action clock.
		const auto map = GetRecoveryTimeMap(m_AttackStep);
		const float duration = GetRawAttackRecoverySec(m_AttackStep) * static_cast<float>(map.Length());
		const float gate = std::clamp(action.Response[GetAttackResponseIndex()].ComboRecoveryOpen, .5f, 1.0f);
		const float lastFrame = duration * static_cast<float>(map.NormalizedAtSource(gate)) - Application::GetDeltaTime();
		if (lastFrame <= elapsed + .001f) return source;
		const auto poseAt = [&](float time) {
			return GetAttackRecoveryMotionNormalized(static_cast<float>(map.SourceAtFloatNormalized(time / duration)));
		};
		if (!saved && cut >= poseAt(lastFrame)) return source;

		// Keep at least a short span of recovery. Requests inside active, or
		// behind the displayed pose, never rewind the character.
		const float lastShown = m_AnimatedMesh.GetVisualNormalizedTime();
		const float effectiveCut = (std::max)(cut, lastShown);
		float low = saved ? 0.0f : (std::min)(elapsed + .035f, lastFrame);
		float high = saved ? duration : lastFrame;
		for (int i = 0; i < 16; ++i)
		{
			const float middle = (low + high) * .5f;
			if (poseAt(middle) < effectiveCut) low = middle;
			else high = middle;
		}
		m_ComboMotion.ExitAnchorSec = elapsed;
		m_ComboMotion.ExitEndSec = lastFrame;
		m_ComboMotion.ExitSampleEndSec = high;
		if (saved)
		{
			m_ComboMotion.ExitStartPose = (std::max)(poseAt(0.0f), lastShown);
			m_ComboMotion.ExitEndPose = std::clamp(effectiveCut, m_ComboMotion.ExitStartPose,
				(std::max)(m_ComboMotion.ExitStartPose, poseAt(duration)));
		}
	}

	const auto& trim = m_ComboMotion;
	if (trim.ExitStartPose >= 0.0f && (queued || elapsed <= trim.ExitEndSec))
	{
		const float progress = std::clamp((elapsed - trim.ExitAnchorSec) / (trim.ExitEndSec - trim.ExitAnchorSec), 0.0f, 1.0f);
		return std::lerp(trim.ExitStartPose, trim.ExitEndPose, progress);
	}
	float sample = trim.ExitSampleEndSec;
	if (elapsed <= trim.ExitEndSec)
		sample = std::lerp(trim.ExitAnchorSec, trim.ExitSampleEndSec,
			std::clamp((elapsed - trim.ExitAnchorSec) / (trim.ExitEndSec - trim.ExitAnchorSec), 0.0f, 1.0f));
	else if (!queued)
	{
		// A cleared buffer can leave the player in recovery. Finish its tail
		// without snapping back to the original clock in a single frame.
		const float duration = GetAttackRecoverySec(m_AttackStep);
		sample = std::lerp(trim.ExitSampleEndSec, duration,
			std::clamp((elapsed - trim.ExitEndSec) / (std::max)(duration - trim.ExitEndSec, .001f), 0.0f, 1.0f));
	}
	recoveryRate = RecoverySourceRate(m_AttackStep, sample);
	return GetAttackRecoveryMotionNormalized(recoveryRate);
}

float Player::GetAttackMotionStartNormalized() const
{
	if (m_AttackStep == 1) return 0.0f;
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(AttackClipName(m_AttackStep), animation);
	const float aEnd = std::clamp(phase.AEnd, .01f, .97f);
	return std::clamp(m_AttackStep == 2 ? animation.Attack2StartNormalizedTime : animation.Attack3StartNormalizedTime,
		0.0f, (std::min)(.40f, aEnd - .001f));
}

float Player::GetAttackRecoveryMotionNormalized(float recoveryRate) const
{
	const auto animation = GetModelAnimationTuning();
	const char* clip = AttackClipName(m_AttackStep);
	const auto& phase = GetAnimationPhaseTuning(clip, animation);
	const float aEnd = std::clamp(phase.AEnd, .01f, .97f);
	const float bEnd = std::clamp(phase.BEnd, aEnd + .01f, .99f);
	const float variant = m_AttackStep == 1
		? std::clamp(m_AttackUsesChargeInput ? animation.Attack1Speed : animation.Attack1NoChargeSpeed, .10f, 4.0f)
		: 1.0f;
	const int response = GetAttackResponseIndex();
	const float speed = phase.CSpeed * GameTuning::Action().Response[response].RecoveryRate * variant;
	const auto* edit = m_AnimatedMesh.GetPoseEdit(clip);
	const bool settleTail = m_UseMainMotionSet && m_AttackStep == 1 && response == 0 &&
		(!edit || !edit->EnabledInGame || (edit->Timeline.IsIdentity() && !m_AnimatedMesh.GetGameplaySpeedMap(clip)));
	return bEnd + (1.0f - bEnd) * ShapeAttackRecoveryProgress(recoveryRate, std::clamp(speed, .10f, 8.0f), settleTail);
}

float Player::CalculateAttackPreviewPoseNormalized(
	int attackStep,
	bool charged,
	float elapsedSec,
	float releaseSec) const
{
	attackStep = std::clamp(attackStep, 1, 3);
	charged = charged && attackStep == 1;
	const PlayerActionTuning& action = GameTuning::Action();
	const AnimationTuning animation = GetModelAnimationTuning();
	const char* clipName = attackStep == 1 ? "Attack01" : attackStep == 2 ? "Attack02" : "Attack03";
	const AnimationPhaseTuning& phase = GetAnimationPhaseTuning(clipName, animation);
	const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
	const float bEnd = std::clamp(phase.BEnd, aEnd + 0.01f, 0.99f);
	const float attackStart = attackStep == 2
		? std::clamp(animation.Attack2StartNormalizedTime, 0.0f, aEnd - 0.001f)
		: attackStep == 3
		? std::clamp(animation.Attack3StartNormalizedTime, 0.0f, aEnd - 0.001f)
		: 0.0f;
	const float startupSec = GetAttackPreviewStartupSeconds(attackStep, charged, releaseSec);
	const float activeSec = (std::max)(GetAttackActiveSec(attackStep), .001f);
	const float rawRecoverySec = attackStep == 1 ? (std::max)(action.AttackRecoverySec, 0.001f)
		: attackStep == 2 ? (std::max)(action.Attack2RecoverySec, 0.001f)
		: (std::max)(action.Attack3RecoverySec, 0.001f);
	const bool fullCharged = charged && startupSec >= (std::max)(action.Attack1ChargeSec, 0.001f) - 0.0001f;
	const int activeResponseIndex = fullCharged ? 3 : attackStep - 1;
	const int chargeResponseIndex = charged && startupSec > action.Attack1ChargeThresholdSec ? 3 : 0;
	const AttackResponseTuning& response = action.Response[std::clamp(activeResponseIndex, 0, 3)];
    const auto recoveryMap=GetRecoveryTimeMap(attackStep,charged,activeResponseIndex);
    const float recoverySec=rawRecoverySec*static_cast<float>(recoveryMap.Length());
	const float attack1VariantSpeed = attackStep == 1
		? std::clamp(charged ? animation.Attack1Speed : animation.Attack1NoChargeSpeed, 0.10f, 4.0f)
		: 1.0f;

	elapsedSec = std::clamp(elapsedSec, 0.0f, startupSec + activeSec + recoverySec);
	if (elapsedSec < startupSec)
	{
		if (attackStep == 1)
		{
			return CalculateAttack1ChargePoseNormalized(
				elapsedSec,
				charged,
				charged ? chargeResponseIndex : 0);
		}
		const float rate = elapsedSec / startupSec;
		return AnimationTimeMap::RetimePose(m_AnimatedMesh.GetGameplaySpeedMap(clipName), attackStart, aEnd,
			attackStart + (aEnd - attackStart) * ShapeAttackPhaseProgress(rate, phase.ASpeed * response.StartupRate));
	}

	const float activeElapsedSec = elapsedSec - startupSec;
	if (activeElapsedSec < activeSec)
	{
		const float swingStart = attackStep == 1
            ? CalculateAttack1ChargePoseNormalized(startupSec, charged, chargeResponseIndex) : aEnd;
        return CalculateAttackSwingPoseNormalized(attackStep, activeElapsedSec,
            swingStart, charged, activeResponseIndex);
	}

	const float recoveryRate = static_cast<float>(recoveryMap.SourceAtFloatNormalized(std::clamp((activeElapsedSec - activeSec) / recoverySec, 0.0f, 1.0f)));
	const float recoverySpeed = phase.CSpeed * response.RecoveryRate *
		(attackStep == 1 ? attack1VariantSpeed : 1.0f);
	const auto* recoveryEdit=m_AnimatedMesh.GetPoseEdit(clipName);
    // Authored timeline cuts use the existing power inverse: leave their clock
    // and source samples unchanged, as well as charged/other-model profiles.
    const bool settleTail=m_UseMainMotionSet && attackStep==1 && activeResponseIndex==0 &&
        (!recoveryEdit || !recoveryEdit->EnabledInGame ||
            (recoveryEdit->Timeline.IsIdentity() && !m_AnimatedMesh.GetGameplaySpeedMap(clipName)));
	return bEnd + (1.0f - bEnd) * ShapeAttackRecoveryProgress(
		recoveryRate,
		std::clamp(recoverySpeed, 0.10f, 8.0f),settleTail);
}

void Player::GetAttackPreviewHitWindowSeconds(int attackStep, bool charged, float releaseSec,
	float& beginSec, float& endSec) const
{
	attackStep = std::clamp(attackStep, 1, 3);
	const float startup = GetAttackPreviewStartupSeconds(attackStep, charged, releaseSec);
	const float active = (std::max)(GetAttackActiveSec(attackStep), 0.01f);
	const auto& hitbox = GetAttackHitboxTuning(attackStep);
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(attackStep == 1 ? "Attack01" : attackStep == 2 ? "Attack02" : "Attack03", animation);
	const float a = std::clamp(phase.AEnd, 0.01f, 0.97f);
	const float b = std::clamp(phase.BEnd, a + 0.01f, 0.99f);
	auto timeAt = [&](float window) {
		if (m_UseHunterMotionV2 && !m_AnimatedMesh.GetGameplaySpeedMap(AttackClipName(attackStep))) return startup + active * window;
		const float target = a + (b - a) * window;
		float low = 0.0f, high = active;
		for (int i=0; i<18; ++i)
		{
			const float mid = (low + high) * 0.5f;
			if (CalculateAttackPreviewPoseNormalized(attackStep, charged, startup + mid, releaseSec) < target) low=mid;
			else high=mid;
		}
		return startup + (low + high) * 0.5f;
	};
	beginSec = timeAt(std::clamp(hitbox.WindowStart, 0.0f, 0.98f));
	endSec = timeAt(std::clamp(hitbox.WindowEnd, hitbox.WindowStart + 0.01f, 1.0f));
}

void Player::UpdateAttackAnimationPreview()
{
	m_AnimatedMesh.ClearLocomotionBlendSpace();
	if (!m_UseAnimatedMesh || GameTuning::Player().UseAnimatedModel < 0.5f) return;
	const char* clipName = m_AttackAnimationPreviewStep == 1 ? "Attack01" :
		m_AttackAnimationPreviewStep == 2 ? "Attack02" : "Attack03";
	const float sampleNormalized = CalculateAttackPreviewPoseNormalized(
		m_AttackAnimationPreviewStep,
		m_AttackAnimationPreviewCharged,
		m_AttackAnimationPreviewElapsedSec,
		m_AttackAnimationPreviewReleaseSec);
	const bool restart = std::strcmp(m_AnimatedMesh.GetCurrentClipName(), clipName) != 0;
	m_AnimatedMesh.SetCrossFadeMethod(static_cast<int>(std::clamp(GameTuning::Animation().CrossFadeMethod,0.f,3.f)));
	m_AnimatedMesh.Play(clipName, false, 0.0f, restart, 0.0f, sampleNormalized);
	m_AnimatedMesh.SetCurrentNormalizedTime(sampleNormalized);
	float drawback = 0.0f;
	if (m_AttackAnimationPreviewStep == 1 && m_AttackAnimationPreviewCharged)
	{
		const float startup = GetChargePreviewStartupSeconds(m_AttackAnimationPreviewReleaseSec);
		drawback = m_AttackAnimationPreviewElapsedSec <= startup
			? CalculateChargeDrawback((std::min)(m_AttackAnimationPreviewElapsedSec,m_AttackAnimationPreviewReleaseSec))
			: CalculateDrawbackRelease(CalculateChargeDrawback(m_AttackAnimationPreviewReleaseSec),
				m_AttackAnimationPreviewElapsedSec-startup);
	}
	SetChargePoseLayer(drawback);
	UpdateAttack1BodyPose(true);
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::PlayerAnimation);
		m_AnimatedMesh.Update(0.0f, m_UseHunterMotionV2 ? 0 : static_cast<int>(GameTuning::Player().SkinningMatrixMode));
	}
}

float Player::GetAttackActiveSec(int attackStep) const
{
	const char* clip = AttackClipName(attackStep);
	const float seconds = GetRawAttackActiveSec(attackStep);
	const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip);
	if (!speed) return seconds;
	const auto animation = GetModelAnimationTuning();
	const auto& phase = GetAnimationPhaseTuning(clip, animation);
	const float a = std::clamp(phase.AEnd, .01f, .97f);
	const float b = std::clamp(phase.BEnd, a + .01f, .99f);
	return seconds * speed->DurationScale(a, b);
}

float Player::GetRawAttackActiveSec(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	if (attackStep == 2) return action.Attack2ActiveSec;
	if (attackStep == 3) return action.Attack3ActiveSec;
	return action.AttackActiveSec;
}

float Player::GetRawAttackRecoverySec(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	if (attackStep == 2) return action.Attack2RecoverySec;
	if (attackStep == 3) return action.Attack3RecoverySec;
	return action.AttackRecoverySec;
}

AnimationTimeMap::Map Player::GetRecoveryTimeMap(int step,bool charged,int index) const
{
    AnimationTimeMap::Map map;
    const char* name=step==1?"Attack01":step==2?"Attack02":"Attack03";
    const auto* clip=m_AnimatedMesh.GetPoseEdit(name);
    const bool retimed = m_AnimatedMesh.GetGameplaySpeedMap(name) != nullptr;
    if(!clip || !clip->EnabledInGame || (clip->Timeline.IsIdentity() && !retimed))return map;
    std::string error;
    if(!PlayerPoseAnimation::CanApplyTimelineInGame(*clip,error))return map;
    const auto anim=GetModelAnimationTuning();
    const auto& phase=GetAnimationPhaseTuning(name,anim);
    const double a=std::clamp(phase.AEnd,.01f,.97f),b=std::clamp(static_cast<double>(phase.BEnd),a+.01,.99);
    const double variant=step==1?std::clamp(charged?anim.Attack1Speed:anim.Attack1NoChargeSpeed,.1f,4.f):1;
    const double speed=std::clamp(phase.CSpeed*GameTuning::Action().Response[std::clamp(index,0,3)].RecoveryRate*variant,.1,8.);
    AnimationTimeMap::Edit edit;
    if(AnimationTimeMap::RecoveryEdit(clip->Timeline,b,speed,edit,error))
        map.Set(edit,retimed ? AnimationTimeMap::RecoverySpeedKeys(clip->PlaybackKeys,b,speed) :
            std::vector<AnimationTimeMap::SpeedKey>{},
            AnimationTimeMap::RecoveryIntervals(clip->TimeIntervals,b,speed,clip->SourceDurationSeconds),
            1.,clip->SmoothTimeIntervals,error);
    return map;
}
AnimationTimeMap::Map Player::GetRecoveryTimeMap(int step) const
{
    return GetRecoveryTimeMap(step,step==1 && m_AttackUsesChargeInput,step==m_AttackStep?GetAttackResponseIndex():std::clamp(step-1,0,2));
}
float Player::GetAttackRecoverySec(int step) const
{return GetRawAttackRecoverySec(step)*static_cast<float>(GetRecoveryTimeMap(step).Length());}
float Player::GetAttackPreviewStartupSeconds(int step, bool charged, float release) const
{
    return (std::max)(.001f, step == 1 && charged ? GetChargePreviewStartupSeconds(release) : GetAttackStartupSeconds(step, false));
}
float Player::GetAttackPreviewRecoverySeconds(int step,bool charged,float release) const
{
    step=std::clamp(step,1,3);charged=charged && step==1;
    const bool full=charged && GetChargePreviewStartupSeconds(release)>=GameTuning::Action().Attack1ChargeSec-.0001f;
    return GetRawAttackRecoverySec(step)*static_cast<float>(GetRecoveryTimeMap(step,charged,full?3:step-1).Length());
}
namespace
{
    float AttackEventSeconds(float rate, float startup, float active, float recovery,
        float editedStartup, float editedActive, const AnimationTimeMap::Map& recoveryMap)
    {
        const float time = std::clamp(rate, 0.f, 1.f) * (startup + active + recovery);
        if (time <= startup && startup > 0.f) return editedStartup * (time / startup);
        if (time <= startup + active && active > 0.f) return editedStartup + editedActive * ((time - startup) / active);
        return editedStartup + editedActive + recovery * static_cast<float>(recoveryMap.EditedAtSource(
            (time - startup - active) / (std::max)(recovery, .001f)));
    }
}

float Player::GetAttackPreviewEventSeconds(int step,bool charged,float release,float rate) const
{
    step=std::clamp(step,1,3);charged=charged && step==1;
    const auto& a=GameTuning::Action();
    const float editedStartup = GetAttackPreviewStartupSeconds(step, charged, release);
    const float originalStartup = step == 2 ? a.Attack2AnticipationSec : step == 3 ? a.Attack3AnticipationSec :
        charged ? editedStartup : a.Attack1RaiseSec;
    const bool full = charged && editedStartup >= a.Attack1ChargeSec - .0001f;
    return AttackEventSeconds(rate, originalStartup, GetRawAttackActiveSec(step), GetRawAttackRecoverySec(step),
        editedStartup, GetAttackActiveSec(step), GetRecoveryTimeMap(step, charged, full ? 3 : step - 1));
}
float Player::RecoverySourceRate(int step,float seconds) const
{
    const auto map = GetRecoveryTimeMap(step);
    const float duration = GetRawAttackRecoverySec(step) * static_cast<float>(map.Length());
    return static_cast<float>(map.SourceAtFloatNormalized(seconds / (std::max)(duration, .001f)));
}
float Player::RecoveryEditedRate(int step,float sourceRate) const
{return static_cast<float>(GetRecoveryTimeMap(step).NormalizedAtSource(sourceRate));}
float Player::MapAttackEventRate(int step,float rate) const
{
    const auto& a = GameTuning::Action();
    const float startup = GetAttackAnticipationSec(step), active = GetAttackActiveSec(step);
    const float originalStartup = step == 2 ? a.Attack2AnticipationSec : step == 3 ? a.Attack3AnticipationSec :
        m_AttackUsesChargeInput ? startup : a.Attack1RaiseSec;
    const float recovery = GetRawAttackRecoverySec(step);
    const auto map = GetRecoveryTimeMap(step);
    const float event = AttackEventSeconds(rate, originalStartup, GetRawAttackActiveSec(step), recovery, startup, active, map);
    const float total = startup + active + recovery * static_cast<float>(map.Length());
    return std::clamp(event / (std::max)(total, .001f), 0.f, 1.f);
}

float Player::GetAttackMoveDistance(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	if (attackStep == 2) return action.Attack2MoveDistance;
	if (attackStep == 3) return action.Attack3MoveDistance;
	const float chargedMoveMultiplier = 1.0f +
		((std::max)(action.ChargedMoveMultiplier, 0.0f) - 1.0f) * m_AttackChargePowerRatio;
	return action.AttackMoveDistance * chargedMoveMultiplier;
}

float Player::GetComboInputStartRate(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	return MapAttackEventRate(attackStep,std::clamp(attackStep == 2 ? action.Combo2InputStartRate : action.ComboInputStartRate, 0.0f, 0.98f));
}

float Player::GetComboInputEndRate(int attackStep) const
{
	const PlayerActionTuning& action = GameTuning::Action();
	const float start = std::clamp(attackStep == 2 ? action.Combo2InputStartRate : action.ComboInputStartRate, 0.f,.98f);
	const float end = attackStep == 2 ? action.Combo2InputEndRate : action.ComboInputEndRate;
	return MapAttackEventRate(attackStep,std::clamp(end, start + 0.01f, 1.0f));
}

float Player::GetComboTransitionRate(int attackStep) const
{
    const float startup = GetAttackAnticipationSec(attackStep);
    const float active = GetAttackActiveSec(attackStep);
    const float recovery = (std::max)(GetAttackRecoverySec(attackStep), 0.001f);
    const int index = attackStep == m_AttackStep ? GetAttackResponseIndex() : std::clamp(attackStep-1,0,2);
    const float open = std::clamp(GameTuning::Action().Response[index].ComboRecoveryOpen,0.5f,1.0f);
    return (startup+active+recovery*RecoveryEditedRate(attackStep,open))/(std::max)(startup+active+recovery,0.001f);
}

void Player::SetAttackState(int attackStep, int phaseIndex)
{
	if (phaseIndex == 1)
	{
		m_AttackStaminaSwingStarted = true;
		AttackResponseMetrics::Active();
		const auto& post = GameTuning::Action();
		if (post.AttackPostEnabled >= .5f)
			Renderer::TriggerAttackPost(post.AttackPostStrength, post.AttackPostDurationSec);
	}
	else if (phaseIndex == 2)
	{
		CommitPendingAttackStamina();
        m_LastRecoverySourceRate=0;
	}
	// phaseIndex: 0=ため、1=攻撃判定、2=硬直。
	if (attackStep == 1)
	{
		m_ActionState = phaseIndex == 0 ? PlayerActionState::Attack1Anticipation :
			phaseIndex == 1 ? PlayerActionState::Attack1Active : PlayerActionState::Attack1Recovery;
		if (m_AttackUsesChargeInput)
		{
			m_ChargeAttackPhase = phaseIndex == 0 ? ChargeAttackPhase::Raise :
				phaseIndex == 1 ? ChargeAttackPhase::Active : ChargeAttackPhase::Recovery;
		}
	}
	else if (attackStep == 2)
	{
		m_ActionState = phaseIndex == 0 ? PlayerActionState::Attack2Anticipation :
			phaseIndex == 1 ? PlayerActionState::Attack2Active : PlayerActionState::Attack2Recovery;
	}
	else
	{
		m_ActionState = phaseIndex == 0 ? PlayerActionState::Attack3Anticipation :
			phaseIndex == 1 ? PlayerActionState::Attack3Active : PlayerActionState::Attack3Recovery;
	}
	if (phaseIndex == 1 && Game::GetInstance())
	{
		const AudioTuning& audio = GameTuning::Audio();
		Game::GetInstance()->PlayAttackSwingSound(audio.PlayerAttackSeVolume, audio.AttackSePitch);
	}
}

bool Player::IsAttackState() const
{
	return m_ActionState == PlayerActionState::Attack1Anticipation ||
		m_ActionState == PlayerActionState::Attack1Active ||
		m_ActionState == PlayerActionState::Attack1Recovery ||
		m_ActionState == PlayerActionState::Attack2Anticipation ||
		m_ActionState == PlayerActionState::Attack2Active ||
		m_ActionState == PlayerActionState::Attack2Recovery ||
		m_ActionState == PlayerActionState::Attack3Anticipation ||
		m_ActionState == PlayerActionState::Attack3Active ||
		m_ActionState == PlayerActionState::Attack3Recovery;
}

int Player::GetCurrentActionTotalFrames() const
{
	if (IsAttackState())
	{
		return SecondsToFrames(GetAttackAnticipationSec(m_AttackStep)) +
			SecondsToFrames(GetAttackActiveSec(m_AttackStep)) +
			SecondsToFrames(GetAttackRecoverySec(m_AttackStep));
	}

	if (m_ActionState == PlayerActionState::DodgeRecovery)
	{
		const PlayerActionTuning& action = GameTuning::Action();
		return SecondsToFrames(action.DodgeDurationSec + action.DodgeRecoverySec);
	}
	if (m_ActionState == PlayerActionState::HitReaction)
	{
		return SecondsToFrames((std::max)(GameTuning::Action().HitReactionDurationSec, 0.10f));
	}
	if (m_ActionState == PlayerActionState::Dead)
	{
		const float duration = m_AnimatedMesh.GetClipDurationSeconds("Death");
		return SecondsToFrames((std::max)(duration, 0.10f));
	}

	return 1;
}

const char* Player::GetActionName() const
{
    if(m_WeaponRecoilElapsed>=0)return "Sword Recoil";
    if(m_DefensePhase!=PlayerDefense::Phase::None)return SelectAnimationClipName();
	switch (m_ActionState)
	{
	case PlayerActionState::Attack1Anticipation:
	case PlayerActionState::Attack1Active:
	case PlayerActionState::Attack1Recovery:
		return "Attack1";
	case PlayerActionState::Attack2Anticipation:
	case PlayerActionState::Attack2Active:
	case PlayerActionState::Attack2Recovery:
		return "Attack2";
	case PlayerActionState::Attack3Anticipation:
	case PlayerActionState::Attack3Active:
	case PlayerActionState::Attack3Recovery:
		return "Attack3";
	case PlayerActionState::DodgeRecovery:
		return "Dodge";
	case PlayerActionState::HitReaction:
		return "Hit Reaction";
	case PlayerActionState::Dead:
		return "Dead";
	case PlayerActionState::Idle:
	default:
		if (m_JumpState != PlayerJumpState::Grounded)
		{
			return GetJumpPhaseName();
		}
		if (m_LocomotionRunLatched && m_CurrentSpeed > 0.05f)
		{
			return "Run";
		}
		return m_CurrentSpeed > 0.05f ? "Walk" : "Idle";
	}
}

int Player::GetActionFrame() const
{
	return static_cast<int>(m_ActionPhaseElapsedSec * 60.0f + 0.5f);
}

int Player::GetActionTotalFrames() const
{
	return GetCurrentActionTotalFrames();
}

float Player::GetActionNormalizedTime() const
{
    if(m_WeaponRecoilElapsed>=0)return std::clamp(m_WeaponRecoilElapsed/(std::max)(m_WeaponRecoilDuration,.001f),0.f,1.f);
	if (IsAttackState())
	{
		const float totalSec =
			GetAttackAnticipationSec(m_AttackStep) +
			GetAttackActiveSec(m_AttackStep) +
			GetAttackRecoverySec(m_AttackStep);
		return std::clamp(GetAttackElapsedSeconds() / (std::max)(totalSec, 0.001f), 0.0f, 1.0f);
	}

	if (m_ActionState == PlayerActionState::DodgeRecovery)
	{
		const PlayerActionTuning& action = GameTuning::Action();
		const float totalSec = action.DodgeDurationSec + action.DodgeRecoverySec;
		return std::clamp(m_ActionPhaseElapsedSec / (std::max)(totalSec, 0.001f), 0.0f, 1.0f);
	}
	if (m_ActionState == PlayerActionState::HitReaction)
	{
		const float totalSec = (std::max)(GameTuning::Action().HitReactionDurationSec, 0.10f);
		return std::clamp(m_ActionPhaseElapsedSec / totalSec, 0.0f, 1.0f);
	}
	if (m_ActionState == PlayerActionState::Dead)
	{
		const float totalSec = (std::max)(m_AnimatedMesh.GetClipDurationSeconds("Death"), 0.10f);
		return std::clamp(m_ActionPhaseElapsedSec / totalSec, 0.0f, 1.0f);
	}

	return 0.0f;
}

bool Player::IsAttackActiveFrame() const
{
	return m_ActionState == PlayerActionState::Attack1Active ||
		m_ActionState == PlayerActionState::Attack2Active ||
		m_ActionState == PlayerActionState::Attack3Active;
}

bool Player::IsInvincibleFrame() const
{
	if (m_ActionState != PlayerActionState::DodgeRecovery) return false;

	const PlayerActionTuning& action = GameTuning::Action();
	return m_ActionPhaseElapsedSec >= action.DodgeInvincibleStartSec &&
		m_ActionPhaseElapsedSec <= action.DodgeInvincibleEndSec;
}

Vector3 Player::GetForwardXZ() const
{
	Vector3 forward(std::sinf(m_Rotation.y), 0.0f, std::cosf(m_Rotation.y));
	if (forward.LengthSquared() <= 0.0001f)
	{
		return Vector3(0.0f, 0.0f, 1.0f);
	}
	forward.Normalize();
	return forward;
}

float Player::GetAttackDebugRadius() const
{
	return GetAttackHitboxTuning(m_AttackStep > 0 ? m_AttackStep : 1).Radius;
}

float Player::GetAttackDebugRange() const
{
	return GetAttackHitboxTuning(m_AttackStep > 0 ? m_AttackStep : 1).Reach;
}

Vector3 Player::GetAttackBladeRoot() const
{
	return m_AttackBladeRoot;
}

Vector3 Player::GetAttackBladeTip() const
{
	return m_AttackBladeTip;
}

Vector3 Player::GetPreviousAttackBladeRoot() const
{
	return m_PreviousAttackBladeRoot;
}

Vector3 Player::GetPreviousAttackBladeTip() const
{
	return m_PreviousAttackBladeTip;
}

bool Player::IsAttackHitWindowActive() const
{
	return m_AttackHitWindowActive;
}

bool Player::IsDodging() const
{
	return m_ActionState == PlayerActionState::DodgeRecovery;
}

float Player::GetDodgeNormalizedTime() const
{
	if (!IsDodging()) return 0.0f;

	return std::clamp(
		m_ActionPhaseElapsedSec / (std::max)(GameTuning::Action().DodgeDurationSec, 0.001f),
		0.0f, 1.0f);
}

float Player::GetCurrentSpeed() const
{
	return m_CurrentSpeed;
}

Vector3 Player::GetMoveVelocity() const
{
	return m_MoveVelocity;
}

Vector3 Player::GetMoveAcceleration() const
{
	return m_MoveAcceleration;
}

Vector3 Player::GetInputDirection() const
{
	return m_InputDirection;
}

float Player::GetRawMoveInputX() const
{
	return m_RawMoveInputX;
}

float Player::GetRawMoveInputZ() const
{
	return m_RawMoveInputZ;
}

Vector3 Player::GetDebugCameraForward() const
{
	return m_DebugCameraForward;
}

Vector3 Player::GetDebugCameraRight() const
{
	return m_DebugCameraRight;
}

Vector3 Player::GetTargetDirection() const
{
	return m_TargetDirection;
}

Vector3 Player::GetMoveDirection() const
{
	return m_MoveDirection;
}

Vector3 Player::GetTargetVelocity() const
{
	return m_TargetVelocity;
}

bool Player::IsGrounded() const
{
	return m_IsGrounded;
}

float Player::GetVerticalVelocity() const
{
	return m_VerticalVelocity;
}

PlayerJumpState Player::GetJumpState() const
{
	return m_JumpState;
}

const char* Player::GetJumpPhaseName() const
{
	switch (m_JumpState)
	{
	case PlayerJumpState::Prepare: return "Jump Prepare";
	case PlayerJumpState::Airborne: return m_VerticalVelocity >= 0.0f ? "Jump Ascending" : "Jump Falling";
	case PlayerJumpState::Landing: return "Jump Landing";
	case PlayerJumpState::Grounded:
	default: return "Grounded";
	}
}

float Player::GetJumpNormalizedTime() const
{
	const AnimationTuning& animation = GameTuning::Animation();
	const float takeOff = std::clamp(animation.JumpPhase.AEnd, 0.01f, 0.60f);
	const float landing = std::clamp(animation.JumpPhase.BEnd, takeOff + 0.05f, 0.99f);
	if (m_JumpState == PlayerJumpState::Prepare)
	{
		return takeOff * std::clamp(
			m_JumpPhaseElapsedSec / (std::max)(animation.JumpPrepareSec, 0.01f), 0.0f, 1.0f);
	}
	if (m_JumpState == PlayerJumpState::Airborne && IsAnimationMeshEnabled())
	{
		return std::clamp(
			GetAnimationTimeSeconds() / (std::max)(GetAnimationDurationSeconds(), 0.001f),
			takeOff, landing);
	}
	if (m_JumpState == PlayerJumpState::Landing)
	{
		const float rate = std::clamp(
			m_JumpPhaseElapsedSec / (std::max)(animation.JumpLandingSec, 0.01f), 0.0f, 1.0f);
		return landing + (1.0f - landing) * rate;
	}
	return 0.0f;
}

float Player::GetLastLandingSpeed() const
{
	return m_LastLandingSpeed;
}

float Player::GetTurnAngleDegrees() const
{
	const float targetYaw = DirectionToYaw(m_TargetDirection);
	const float diff = NormalizeRadian(targetYaw - m_Rotation.y);
	return DirectX::XMConvertToDegrees(diff);
}

bool Player::IsRunInput() const
{
	return m_IsRunInput;
}

Vector3 Player::GetVelocityDirection() const
{
	Vector3 direction(m_MoveVelocity.x, 0.0f, m_MoveVelocity.z);
	if (direction.LengthSquared() > 0.0001f) direction.Normalize();
	else direction = Vector3::Zero;
	return direction;
}

float Player::GetInputVelocityAngleDegrees() const
{
	return m_InputVelocityAngleDeg;
}

float Player::GetFacingInputAngleDegrees() const
{
	return HorizontalAngleDegrees(GetForwardXZ(), m_InputDirection);
}

float Player::GetCurrentTurnSpeed() const
{
	return m_CurrentTurnSpeed;
}

float Player::GetCurrentAccelerationRate() const
{
	return m_CurrentAccelerationRate;
}

float Player::GetCurrentDecelerationRate() const
{
	return m_CurrentDecelerationRate;
}

bool Player::IsReverseTurn() const
{
	return m_IsReverseTurn;
}

float Player::GetReverseTurnElapsedSeconds() const
{
	return m_ReverseTurnElapsedSec;
}

float Player::GetReverseTurnStartSpeed() const
{
	return m_ReverseTurnStartSpeed;
}

float Player::GetReverseTurnMinimumSpeed() const
{
	return m_ReverseTurnMinimumSpeed;
}

float Player::GetReverseTurnFacingCompleteSeconds() const
{
	return m_ReverseTurnFacingCompleteSec;
}

float Player::GetReverseTurnReacceleratedSeconds() const
{
	return m_ReverseTurnReacceleratedSec;
}

float Player::GetMoveInputMagnitude() const
{
	return m_MoveInputMagnitude;
}

bool Player::IsMovementStarting() const
{
	return m_IsMovementStarting;
}

bool Player::IsMovementStopping() const
{
	return m_IsMovementStopping;
}

float Player::GetStartTargetSpeed() const
{
	return m_StartTargetSpeed;
}

float Player::GetStartHalfSpeedSeconds() const
{
	return m_StartHalfSpeedSec;
}

float Player::GetStartNinetySpeedSeconds() const
{
	return m_StartNinetySpeedSec;
}

float Player::GetStopStartSpeed() const
{
	return m_StopStartSpeed;
}

float Player::GetStopHalfSpeedSeconds() const
{
	return m_StopHalfSpeedSec;
}

float Player::GetStopCompleteSeconds() const
{
	return m_StopCompleteSec;
}

float Player::GetAttackMoveValue() const
{
	return m_AttackMoveValue;
}

float Player::GetCurrentAttackMoveDistance() const
{
	return IsAttackState() ? (std::max)(0.0f, (m_Position - m_AttackPoseOrigin.Translation()).Dot(m_AttackDirection)) : 0.0f;
}

float Player::GetCurrentAttackMoveTargetDistance() const
{
	return GetAttackTravelLimit(m_AttackStep);
}

int Player::GetAttackStep() const
{
	return m_AttackStep;
}

int Player::GetComboStage() const
{
	return IsAttackState() ? PlayerCombo::Stage(m_AttackStep) : 0;
}

int Player::GetNextComboAttack() const
{
	return IsAttackState() && !m_ParryFollowUpActive && !m_ParryRiposteActive ? PlayerCombo::NextAttack(m_AttackStep) : 0;
}

bool Player::IsComboInputBuffered() const
{
	return m_ComboInputBuffered;
}

float Player::GetCurrentComboAcceptStartRate() const
{
	return GetNextComboAttack() != 0 ? GetComboInputStartRate(m_AttackStep) : 0.0f;
}

float Player::GetCurrentComboAcceptEndRate() const
{
	return GetNextComboAttack() != 0 ? GetComboInputEndRate(m_AttackStep) : 0.0f;
}

float Player::GetCurrentComboTransitionRate() const
{
	return GetNextComboAttack() != 0 ? GetComboTransitionRate(m_AttackStep) : 0.0f;
}

bool Player::IsChargingAttack() const
{
	return m_AttackUsesChargeInput &&
		m_ChargeAttackPhase == ChargeAttackPhase::ChargeHold;
}

ChargeAttackPhase Player::GetChargeAttackPhase() const
{
	return m_ChargeAttackPhase;
}

const char* Player::GetChargeAttackPhaseName() const
{
	switch (m_ChargeAttackPhase)
	{
	case ChargeAttackPhase::Raise: return "Raise";
	case ChargeAttackPhase::ChargeHold: return "ChargeHold";
	case ChargeAttackPhase::Active: return "Active";
	case ChargeAttackPhase::Recovery: return "Recovery";
	case ChargeAttackPhase::None:
	default: return "None";
	}
}

float Player::GetCurrentChargeTimeSec() const
{
	return m_CurrentChargeTimeSec;
}

float Player::GetAttackChargeRatio() const
{
	return m_AttackChargeRatio;
}

float Player::GetAttackChargePowerRatio() const
{
	return m_AttackChargePowerRatio;
}

bool Player::IsCurrentAttackFullCharged() const
{
	return m_CurrentAttackFullCharged;
}

float Player::GetCurrentAttackDamageMultiplier() const
{
	if(m_ParryRiposteActive)return PlayerDefense::RiposteDamageMultiplier;
	const float maximum = (std::max)(GameTuning::Action().ChargedDamageMultiplier, 0.0f);
	return 1.0f + (maximum - 1.0f) * m_AttackChargePowerRatio;
}

bool Player::IsFullChargeEffectActive() const
{
	return m_FullChargeEffectPlayed &&
		m_FullChargeEffectElapsedSec >= 0.0f &&
		m_FullChargeEffectElapsedSec <
		(std::max)(GameTuning::Action().FullChargeEffectDurationSec, 0.01f);
}

float Player::GetFullChargeEffectNormalizedTime() const
{
	const float duration = (std::max)(GameTuning::Action().FullChargeEffectDurationSec, 0.01f);
	return std::clamp(m_FullChargeEffectElapsedSec / duration, 0.0f, 1.0f);
}

AnimationTuning Player::GetModelAnimationTuning() const
{
	auto a = GameTuning::Animation();
	if (m_UseHunterMotionV2)
	{
		// Asset phase landmarks, not combat duration changes. Original profile untouched.
		a.Attack1Phase.AEnd=a.Attack2Phase.AEnd=a.Attack3Phase.AEnd=0.34f;
		a.Attack1Phase.BEnd=a.Attack2Phase.BEnd=a.Attack3Phase.BEnd=0.66f;
		a.Attack1RaiseEndNormalizedTime=0.23f;
		a.Attack2StartNormalizedTime=a.Attack3StartNormalizedTime=0.0f;
		a.CrossFadeMethod=1.0f;
	}
	return a;
}

const char* Player::SelectAnimationClipName() const
{
    if(m_WeaponRecoilElapsed>=0 && m_AnimatedMesh.HasAnimationClip("AttackDeflected")){
        const char* recoil=m_WeaponRecoilAttackStep==2?"AttackDeflected02":m_WeaponRecoilAttackStep==3?"AttackDeflected03":"AttackDeflected";
        return m_AnimatedMesh.HasAnimationClip(recoil)?recoil:"AttackDeflected";
    }
    switch(m_DefensePhase){
    case PlayerDefense::Phase::Enter:return "GuardEnter";
    case PlayerDefense::Phase::Hold:return "GuardLoop";
    case PlayerDefense::Phase::Deflect:return "JustGuardDeflect";
    case PlayerDefense::Phase::Counter:return "GuardCounter";
    case PlayerDefense::Phase::Exit:return "GuardExit";
    default:break;}
	if (m_ActionState == PlayerActionState::Attack1Anticipation ||
		m_ActionState == PlayerActionState::Attack1Active ||
		m_ActionState == PlayerActionState::Attack1Recovery)
	{
		return "Attack01";
	}

	if (m_ActionState == PlayerActionState::Attack2Anticipation ||
		m_ActionState == PlayerActionState::Attack2Active ||
		m_ActionState == PlayerActionState::Attack2Recovery)
	{
		return "Attack02";
	}

	if (m_ActionState == PlayerActionState::Attack3Anticipation ||
		m_ActionState == PlayerActionState::Attack3Active ||
		m_ActionState == PlayerActionState::Attack3Recovery)
	{
		return "Attack03";
	}

	if (m_ActionState == PlayerActionState::DodgeRecovery)
	{
		return m_DodgeAnimationClip.c_str();
	}

	if (m_ActionState == PlayerActionState::HitReaction)
	{
		return "Hit";
	}

	if (m_ActionState == PlayerActionState::Dead)
	{
		return "Death";
	}

	if (m_JumpState != PlayerJumpState::Grounded)
	{
		return "Jump";
	}
    if(m_MainTurnActive && MainPlayerMotionPaths::TurnClip(m_MainTurnClip))return m_MainTurnClip.c_str();
    const std::string currentClip=m_AnimatedMesh.GetCurrentClipName();
    if(PlayerLocomotion::HoldReleasedIdle(m_UseMainMotionSet && m_RenderedPlayerModel==0,
        m_IsGrounded && m_JumpState==PlayerJumpState::Grounded,
        m_ActionState==PlayerActionState::Idle && m_DefensePhase==PlayerDefense::Phase::None && m_WeaponRecoilElapsed<0,
        m_MoveInputMagnitude,currentClip))return "Idle";
    const bool actionExitIntent=UsesMotionDrivenGait() && m_ActionState==PlayerActionState::Idle &&
        m_MoveInputMagnitude>.01f && m_InputDirection.LengthSquared()>.0001f &&
        (IsAttackClipName(currentClip) || IsDodgeClipName(currentClip) || currentClip=="GuardCounter" || currentClip=="GuardExit");
    // UpdateMove ran while the action still owned movement. Select the held
    // direction immediately, instead of restarting two blends via one Idle
    // frame. This changes pose selection only, not movement or cancel timing.
    const bool movingPose=m_CurrentSpeed>.05f || actionExitIntent ||
        (UsesMotionDrivenGait() && m_TargetVelocity.LengthSquared()>.00000001f);
    const Vector3 poseVelocity=actionExitIntent?m_InputDirection:m_MoveVelocity;
	if(UsesMotionDrivenGait() && movingPose && m_LockOnTarget && m_LockOnTargetVisible)
    {
        Vector3 forward=m_LockOnTarget->GetPosition()-m_Position;forward.y=0;
        if(forward.LengthSquared()>.0001f)forward.Normalize();else forward=GetForwardXZ();
        const Vector3 right(forward.z,0,-forward.x);
        const bool backward=PlayerLocomotion::BackwardTravel(poseVelocity.Dot(forward),poseVelocity.Dot(right),
            PlayerLocomotion::BackwardClip(currentClip));
        const char* gait = PlayerLocomotion::MovingClipName(m_LocomotionRunLatched,backward);
        if (m_AnimatedMesh.HasAnimationClip(gait)) return gait;
    }

	if (m_LocomotionRunLatched && movingPose)
	{
		return "Run";
	}

	return movingPose ? "Walk" : "Idle";
}

void Player::UpdateAnimation(float poseDeltaTime, bool contactsOnly, bool advanceGait)
{
	if (m_UseAnimatedMesh && GameTuning::Player().UseAnimatedModel >= 0.5f)
	{
		const char* clipName = SelectAnimationClipName();
        const bool compactEligible=m_RenderedPlayerModel==0 &&
            (IsAttackClipName(clipName) || (m_UseMainMotionSet && std::strcmp(clipName,"GuardCounter")==0));
        if (!compactEligible) m_AnimatedMesh.SetCompactWallAttack(false);
        else if (std::strcmp(m_AnimatedMesh.GetCurrentClipName(),clipName) != 0)
        {
            // Latch the authored close cut on entry, rather than switching
            // trajectories halfway through an active swing near a wall.
            const std::string_view previous = m_AnimatedMesh.GetCurrentClipName();
            const bool parryChain = m_LoadedAnimationSourceMode == 0 && WeaponContact::Settings().WallsEnabled &&
                (AnimationTransition::ParryFollowUp(previous, clipName) ||
                 (m_AnimatedMesh.IsCompactWallAttack() &&
                  PlayerCombo::TransitionAttack(previous, clipName) == PlayerCombo::Order.back()));
            bool closeWall = false;
            if (m_UseMainMotionSet || parryChain)
            {
                const auto grounds = Game::GetInstance()->GetObjects<FieldGround>();
                const Vector3 start = m_Position + Vector3(0,2.6f,0);
                const auto blocked = [&](const Vector3& offset) {
                    return std::any_of(grounds.begin(), grounds.end(), [&](const FieldGround* ground) {
                        Vector3 hit;
                        std::string name;
                        return ground->RaycastVisionObstacle(start, start + offset, hit, name);
                    });
                };
                if (m_UseMainMotionSet)
                    closeWall = blocked(Vector3::UnitX * 4.25f) || blocked(-Vector3::UnitX * 4.25f) ||
                        blocked(Vector3::UnitZ * 4.25f) || blocked(-Vector3::UnitZ * 4.25f);
                else
                {
                    const Vector3 forward = m_AttackDirection;
                    const Vector3 right(forward.z, 0, -forward.x);
                    closeWall = !blocked(forward * 3.55f) &&
                        (blocked(right * 3.3f) || blocked(-right * 3.3f) || blocked(-forward * 3.3f));
                }
            }
            m_AnimatedMesh.SetCompactWallAttack(closeWall && m_AnimatedMesh.HasAnimationClip("Wall" + std::string(clipName)));
        }
        // Source gait keys are authored in distance units. Collision may reject
        // some/all requested travel; only the resolved displacement can advance
        // their planted foot at the same world speed as the actor.
        float resolvedGaitSpeed=m_CurrentSpeed;
        const bool resolvedGait=m_UseMainMotionSet && m_RenderedPlayerModel==0 &&
            m_ContactResolved && !contactsOnly && Application::GetDeltaTime()>.00001f;
        if(resolvedGait){
            Vector3 displacement=m_Position-m_ContactFrameStart;displacement.y=0;
            resolvedGaitSpeed=displacement.Length()/Application::GetDeltaTime();
        }
        const bool blockedLocomotion=!advanceGait && resolvedGait && m_ActionState==PlayerActionState::Idle &&
            m_DefensePhase==PlayerDefense::Phase::None && m_IsGrounded &&
            m_CurrentSpeed>.2f && resolvedGaitSpeed<.025f && IsLocomotionClipName(clipName);
        if(blockedLocomotion)clipName="Idle";
		const bool loop =
			std::strcmp(clipName, "Idle") == 0 ||
			std::strcmp(clipName, "Walk") == 0 ||
			std::strcmp(clipName, "Run") == 0 || std::strncmp(clipName,"Strafe",6)==0 || std::strncmp(clipName,"Backward",8)==0;
		const AnimationTuning animation = GetModelAnimationTuning();
		const std::string previousClipName = m_AnimatedMesh.GetCurrentClipName();
		std::string targetClipName = clipName;
		const int comboAttack = PlayerCombo::TransitionAttack(previousClipName, targetClipName);
		const bool parryFollowUp = AnimationTransition::ParryFollowUp(previousClipName, targetClipName);
		const auto idlePair = targetClipName == "Idle" ? GetAttackIdlePair(PlayerCombo::ClipAttack(previousClipName)) : SavedAttackPair{};
		const bool attackIdle = idlePair.BlendSec >= 0.0f;
		const auto* transitionTrim = previousClipName != targetClipName && comboAttack == 0 && !attackIdle ?
			GameTuning::FindTransitionTrim(previousClipName, targetClipName) : nullptr;
		WalkAttackConnection::Key walkAttackKey;
		bool keyedWalkAttack = false;
        MotionConnection::Entry motionConnection;
        bool keyedMotion=false;
        if(!contactsOnly && previousClipName!=targetClipName && m_IsGrounded &&
           MotionConnection::Supported(previousClipName,targetClipName)){
            const MotionConnection::Context context{m_RenderedPlayerModel,
                m_AnimatedMesh.GetSkeletonSignature(),previousClipName,targetClipName,
                m_AnimatedMesh.GetClipSourcePath(previousClipName),
                m_AnimatedMesh.GetClipSourcePath(targetClipName),
                m_AnimatedMesh.GetClipDurationSeconds(previousClipName),
                m_AnimatedMesh.GetClipDurationSeconds(targetClipName)};
            std::string error;
            keyedMotion=MotionConnection::Load(context,motionConnection,error) &&
                (targetClipName!="Attack01" || !m_AttackUsesChargeInput || UsesChargeDrawback());
        }
		if (!contactsOnly && previousClipName == "Walk" && targetClipName == "Attack01" &&
			m_IsGrounded && m_RenderedPlayerModel == 0 &&
			(!m_AttackUsesChargeInput || UsesChargeDrawback()))
		{
			const WalkAttackConnection::Context context{m_RenderedPlayerModel,
				m_AnimatedMesh.GetSkeletonSignature(), m_AnimatedMesh.GetClipSourcePath("Walk"),
				m_AnimatedMesh.GetClipSourcePath("Attack01"),
				m_AnimatedMesh.GetClipDurationSeconds("Walk"),
				m_AnimatedMesh.GetClipDurationSeconds("Attack01")};
			WalkAttackConnection::Table table;
			std::string error;
			keyedWalkAttack = WalkAttackConnection::Load(context, table, error) &&
				WalkAttackConnection::Evaluate(table, GetAnimationNormalizedTime(), walkAttackKey);
		}
		float outgoingCut = -1.0f;
		if (transitionTrim && transitionTrim->SourceEnd < 1.0f)
		{
			outgoingCut = transitionTrim->SourceEnd;
			if (IsAttackClipName(previousClipName))
			{
				const auto& phase = GetAnimationPhaseTuning(previousClipName.c_str(), animation);
				const float activeStart = std::clamp(phase.AEnd, .01f, .97f);
				outgoingCut = (std::max)(outgoingCut, std::clamp(phase.BEnd, activeStart + .01f, .99f));
			}
			else if (IsDodgeClipName(previousClipName))
			{
				const auto& action = GameTuning::Action();
				const float total = (std::max)(action.DodgeDurationSec + action.DodgeRecoverySec, .01f);
				const float recoveryStart = m_UseHunterMotionV2 ? .614f : std::clamp(action.DodgeDurationSec / total, 0.0f, 1.0f);
				outgoingCut = (std::max)(outgoingCut, recoveryStart);
			}
		}
        const bool mainTurnClip=m_MainTurnActive && MainPlayerMotionPaths::TurnClip(targetClipName);
		if (previousClipName != targetClipName || m_AnimatedMesh.GetBlendRate() >= 1.0f)
		{
			int blendMethod = keyedMotion?1:animation.ResolveBlendMethod(previousClipName, targetClipName);
			if(previousClipName=="Walk" && targetClipName=="Attack01" &&
				m_IsGrounded && m_RenderedPlayerModel==0)
				blendMethod=keyedWalkAttack && walkAttackKey.Method>=0?
					walkAttackKey.Method:AnimationTransition::WalkAttackQuintic;
			const bool slowingGait =
				(PlayerLocomotion::MovingClip(previousClipName) && targetClipName == "Idle") ||
				(previousClipName == "Run" && targetClipName == "Walk") ||
				(previousClipName == "BackwardRun" && targetClipName == "BackwardWalk");
			// Soften the first frames of a stop or slowdown without delaying the
			// input, and honor an explicit locomotion blend set in the workshop.
			if (UsesMotionDrivenGait() && !m_UseMainMotionSet && m_LoadedAnimationSourceMode == 0 &&
				slowingGait && blendMethod == 1 && animation.TransitionBlendMethod[0] < 0.0f)
				blendMethod = AnimationTransition::IncomingMotionOffset;
			m_AnimatedMesh.SetCrossFadeMethod(blendMethod);
		}
		if (outgoingCut >= 0.0f && m_AnimatedMesh.GetCrossFadeMethod() == 0)
			m_AnimatedMesh.SetCrossFadeMethod(1);
		float blendSeconds = animation.BlendSec;
        if(targetClipName.find("AttackDeflected")==0)blendSeconds=.04f;
        if(targetClipName=="JustGuardDeflect")
            blendSeconds=(std::min)(animation.ActionEnterBlendSec,.5f*PlayerDefense::ParryCueSec());
		float startNormalizedTime = 0.0f;
		bool restartAnimation = false;
		if (IsLocomotionClipName(previousClipName) && IsLocomotionClipName(targetClipName))
		{
			blendSeconds = animation.LocomotionBlendSec;
		}
		else if (parryFollowUp)
		{
			blendSeconds = (std::min)(PlayerDefense::ParryBlendSec(), GetAttackAnticipationSec(PlayerCombo::ParryAttack));
		}
		else if (!IsAttackClipName(previousClipName) && IsAttackClipName(targetClipName))
		{
			blendSeconds = previousClipName == "Idle" ? GameTuning::Action().IdleAttackBlendSec :
                previousClipName == "Run" ? GameTuning::Action().RunAttackBlendSec : GameTuning::Action().WalkAttackBlendSec;
		}
		else if (targetClipName == "Hit")
		{
			blendSeconds = animation.ActionEnterBlendSec;
		}
		else if (targetClipName == "Death")
		{
			blendSeconds = animation.ActionEnterBlendSec;
		}
		else if ((IsAttackClipName(previousClipName) || previousClipName == "Hit") && IsLocomotionClipName(targetClipName))
		{
			blendSeconds = IsAttackClipName(previousClipName) ? GameTuning::Action().AttackIdleBlendSec : animation.ActionExitBlendSec;
			if (attackIdle)
			{
				blendSeconds = idlePair.BlendSec;
				startNormalizedTime = idlePair.Cut.TargetStart;
			}
		}
		else if (IsDodgeClipName(targetClipName))
		{
			blendSeconds = IsAttackClipName(previousClipName) ? GameTuning::Action().AttackDodgeBlendSec : animation.DodgeEnterBlendSec;
		}
		else if (IsDodgeClipName(previousClipName) && IsLocomotionClipName(targetClipName))
		{
			blendSeconds = animation.DodgeExitBlendSec;
            if(m_UseMainMotionSet && targetClipName!="Idle")
                blendSeconds=(std::max)(blendSeconds,animation.LocomotionBlendSec);
		}
		else if (previousClipName == "Jump" && IsLocomotionClipName(targetClipName))
		{
			blendSeconds = animation.JumpExitBlendSec;
		}
        if(mainTurnClip)blendSeconds=.02f; // Ends before the authored yaw curve begins to turn.
        else if(MainPlayerMotionPaths::TurnClip(previousClipName) && IsLocomotionClipName(targetClipName))blendSeconds=.04f;
		if (std::strcmp(clipName, "Attack02") == 0)
		{
			startNormalizedTime = std::clamp(animation.Attack2StartNormalizedTime, 0.0f, 0.40f);
			if (comboAttack == 2)
				blendSeconds = animation.GetAttack3To2VisualBlendSec();
		}
		else if (std::strcmp(clipName, "Attack03") == 0)
		{
			startNormalizedTime = std::clamp(animation.Attack3StartNormalizedTime, 0.0f, 0.40f);
			if (comboAttack == 3)
				blendSeconds = animation.Attack2To3BlendSec;
		}
		else if (std::strcmp(clipName, "Jump") == 0)
		{
			blendSeconds = animation.JumpBlendSec;
			restartAnimation = m_JumpAnimationRestartPending;
			if (m_JumpState == PlayerJumpState::Landing)
			{
				startNormalizedTime = std::clamp(
					animation.JumpPhase.BEnd,
					0.20f, 0.99f);
			}
		}
		else if (std::strcmp(clipName, "Hit") == 0)
		{
			restartAnimation = m_HitAnimationRestartPending;
		}
		else if (std::strcmp(clipName, "Death") == 0)
		{
			restartAnimation = m_DeathAnimationRestartPending;
		}

		// Live blade contacts use this pose. Reach the authored destination before
		// its first active frame, even if the workshop blend is longer.
		if (comboAttack != 0 && m_ComboMotion.EntryBlendSec >= 0.0f)
			blendSeconds = m_ComboMotion.EntryBlendSec;
		if (comboAttack != 0 && (m_AnimatedMesh.GetCrossFadeMethod() == AnimationTransition::IncomingMotionOffset ||
			m_ComboMotion.EntryStart >= 0.0f || (comboAttack == 2 && animation.Attack3To2VisualBlendSec >= 0.0f)))
			blendSeconds = (std::min)(blendSeconds, GetAttackAnticipationSec(comboAttack));
		const bool attackClip = IsAttackClipName(targetClipName);
		if (transitionTrim && targetClipName == "Attack01" && m_AttackStep == 1)
		{
			// A charge mode that can release immediately has no guaranteed
			// startup span in which to finish the head cut safely.
			if (!m_AttackUsesChargeInput || UsesChargeDrawback())
			{
				m_ComboMotion.EntryStart = transitionTrim->TargetStart;
				blendSeconds = (std::min)(blendSeconds, GetAttackAnticipationSec(1));
			}
			else outgoingCut = -1.0f;
		}
		if (keyedWalkAttack)
		{
			const float activeStart = std::clamp(animation.Attack1Phase.AEnd, .01f, .97f);
			m_ComboMotion.EntryStart = std::clamp(walkAttackKey.Target, 0.f, activeStart - .001f);
			m_ComboMotion.EntryBlendSec = (std::min)(walkAttackKey.Blend, GetAttackAnticipationSec(1));
			blendSeconds = m_ComboMotion.EntryBlendSec;
		}
        if(keyedMotion){
            blendSeconds=motionConnection.Value.BlendSeconds;
            const float targetDuration=(std::max)(.01f,m_AnimatedMesh.GetClipDurationSeconds(targetClipName));
            startNormalizedTime=motionConnection.Value.TargetSeconds/targetDuration;
            if(targetClipName=="Attack01" && (!m_AttackUsesChargeInput || UsesChargeDrawback())){
                const float startup=std::clamp(animation.Attack1Phase.AEnd,.01f,.97f);
                m_ComboMotion.EntryStart=std::clamp(startNormalizedTime,0.f,startup-.001f);
                m_ComboMotion.EntryBlendSec=(std::min)(blendSeconds,GetAttackAnticipationSec(1));
                blendSeconds=m_ComboMotion.EntryBlendSec;
            }
        }
		float attackSampleNormalized = startNormalizedTime;
		float playbackRate = AnimationSpeedForClip(clipName, m_CurrentSpeed);
        const bool mainLocomotion=m_UseMainMotionSet && IsLocomotionClipName(targetClipName) && targetClipName!="Idle";
        const bool motionDrivenGait=UsesMotionDrivenGait() && PlayerLocomotion::MovingClip(targetClipName);
        if(mainLocomotion || motionDrivenGait)
        {
            // Workshop and gameplay share LocomotionBlendSec. Do not silently
            // replace the edited value with a directional hard-coded minimum.
            const float scale=(std::max)(.001f,std::abs(m_Scale.x)/.032f);
            const bool running=targetClipName=="Run" || targetClipName.starts_with("StrafeRun") || targetClipName=="BackwardRun";
            const float gaitSpeed=motionDrivenGait ? m_TargetVelocity.Length() :
                resolvedGait && IsLocomotionClipName(previousClipName)?resolvedGaitSpeed:m_CurrentSpeed;
            // Restore the original Walk/Run cadence. Directional clips use the
            // same source duration, so they share its configured playback rate.
            playbackRate=AnimationSpeedForClip(running?"Run":"Walk",gaitSpeed/scale);
            if(IsLocomotionClipName(previousClipName) && previousClipName!="Idle" && previousClipName!=targetClipName)
            {
                // Reverse cycles retain their existing closest-pose search.
                // Speed changes also compare feet/knees, but keep the current
                // phase unless the sampled alternative improves it materially.
                const float phase=GetAnimationNormalizedTime();
                if(PlayerLocomotion::NeedsPhaseMatch(previousClipName,targetClipName))
                    startNormalizedTime=m_AnimatedMesh.FindClosestLocomotionPhase(targetClipName);
                else if(PlayerLocomotion::NeedsSeededPhaseMatch(previousClipName,targetClipName))
                    startNormalizedTime=m_AnimatedMesh.FindClosestLocomotionPhase(targetClipName,phase);
                else startNormalizedTime=phase;
            }
            else if(previousClipName!=targetClipName && (IsAttackClipName(previousClipName) ||
                IsDodgeClipName(previousClipName) || previousClipName=="GuardCounter" ||
                previousClipName=="GuardExit" || (m_IsGrounded &&
                    (previousClipName=="Hit" || previousClipName=="Jump"))))
                startNormalizedTime=m_AnimatedMesh.FindClosestLocomotionPhase(targetClipName);
            else if(previousClipName=="Idle" && previousClipName!=targetClipName && !keyedMotion)
            {
                // Start from the gait phase whose feet and knees are closest to
                // the displayed idle pose. The search only changes the visual
                // clip time; movement and collision retain their gameplay clock.
                startNormalizedTime=m_AnimatedMesh.FindClosestLocomotionPhase(targetClipName);
            }
        }
		if (!m_UseMainMotionSet && !motionDrivenGait && ((previousClipName=="Walk" && targetClipName=="Run") ||
			(previousClipName=="Run" && targetClipName=="Walk")))
		{
			const auto& contact=GameTuning::Action();
			const bool sourceRun=previousClipName=="Run";
			const float sourceLeft=m_UseHunterMotionV2?0.f:(sourceRun?contact.RunLeftFootNormalizedTime:contact.WalkLeftFootNormalizedTime);
			const float sourceRight=m_UseHunterMotionV2?.5f:(sourceRun?contact.RunRightFootNormalizedTime:contact.WalkRightFootNormalizedTime);
			const float targetLeft=m_UseHunterMotionV2?0.f:(sourceRun?contact.WalkLeftFootNormalizedTime:contact.RunLeftFootNormalizedTime);
			const float targetRight=m_UseHunterMotionV2?.5f:(sourceRun?contact.WalkRightFootNormalizedTime:contact.RunRightFootNormalizedTime);
			startNormalizedTime=LocomotionPhase::Map(GetAnimationNormalizedTime(),sourceLeft,sourceRight,targetLeft,targetRight);
		}
		if (m_UseHunterMotionV2 && (targetClipName == "Walk" || targetClipName == "Run"))
		{
			const float stride = targetClipName == "Run" ? 2.25f : 1.05f;
			playbackRate = m_CurrentSpeed * m_AnimatedMesh.GetClipDurationSeconds(clipName) / (stride * 3.2f);
		}
        if(keyedMotion && !attackClip)
            startNormalizedTime=motionConnection.Value.TargetSeconds/
                (std::max)(.01f,m_AnimatedMesh.GetClipDurationSeconds(targetClipName));
		if (std::strcmp(clipName, "Jump") == 0)
		{
			const float clipSeconds = m_AnimatedMesh.GetClipDurationSeconds("Jump");
			const float takeOff = std::clamp(animation.JumpPhase.AEnd, 0.01f, 0.60f);
			const float landing = std::clamp(animation.JumpPhase.BEnd, takeOff + 0.05f, 0.99f);
			if (clipSeconds > 0.0f)
			{
				if (m_JumpState == PlayerJumpState::Prepare)
				{
					playbackRate = animation.JumpSpeed * clipSeconds * takeOff /
						(std::max)(animation.JumpPrepareSec, 0.01f);
				}
				else if (m_JumpState == PlayerJumpState::Airborne)
				{
					const float airborneSeconds =
						2.0f * (std::max)(GameTuning::Player().JumpPower, 0.1f) /
						(std::max)(GameTuning::Player().Gravity, 0.1f);
					playbackRate = animation.JumpSpeed * clipSeconds * (landing - takeOff) /
						(std::max)(airborneSeconds, 0.05f);
				}
				else if (m_JumpState == PlayerJumpState::Landing)
				{
					playbackRate = animation.JumpSpeed * clipSeconds * (1.0f - landing) /
						(std::max)(animation.JumpLandingSec, 0.01f);
				}
			}
		}
		else if (attackClip)
		{
			float recoveryRate = -1.0f;
			attackSampleNormalized = GetAttackVisualMotionNormalized(recoveryRate);
			if (recoveryRate >= 0.0f)
			{
				const auto* edit = m_AnimatedMesh.GetPoseEdit(clipName);
				if (edit && !edit->Timeline.Removed.empty() &&
					GetRecoveryTimeMap(m_AttackStep).CrossedSplice(m_LastRecoverySourceRate, recoveryRate))
					m_AnimatedMesh.BlendFromCurrentPose(std::clamp(animation.TimelineSpliceBlendSec[m_AttackStep - 1], 0.f, .2f));
				m_LastRecoverySourceRate = recoveryRate;
			}
			playbackRate = 0.0f;
		}
		if (IsDodgeClipName(targetClipName))
		{
			// Dodge全体の再生完了を、ゲーム側の移動+回復時間に合わせる。
			const float desiredSeconds =
				GameTuning::Action().DodgeDurationSec + GameTuning::Action().DodgeRecoverySec;
			const float clipSeconds = m_AnimatedMesh.GetClipDurationSeconds(clipName);
			if (desiredSeconds > 0.01f && clipSeconds > 0.0f)
			{
				playbackRate *= clipSeconds / desiredSeconds;
			}
		}
		if (std::strcmp(clipName, "Hit") == 0)
		{
			const float desiredSeconds = (std::max)(GameTuning::Action().HitReactionDurationSec, 0.10f);
			const float clipSeconds = m_AnimatedMesh.GetClipDurationSeconds("Hit");
			if (clipSeconds > 0.0f)
			{
				playbackRate *= clipSeconds / desiredSeconds;
			}
		}
		if (std::strcmp(clipName, "Death") == 0)
		{
			m_DeathAnimationRestartPending = false;
		}

		const float currentDuration = m_AnimatedMesh.GetCurrentDurationSeconds();
		const float phaseNormalizedTime =
			previousClipName == clipName && !restartAnimation && currentDuration > 0.0f
			? std::clamp(m_AnimatedMesh.GetCurrentTimeSeconds() / currentDuration, 0.0f, 1.0f)
			: startNormalizedTime;
		if (!attackClip && !m_UseHunterMotionV2 && !mainLocomotion && !mainTurnClip && !(m_UseMainMotionSet && IsDodgeClipName(targetClipName)))
		{
			playbackRate *= ::GetAnimationPhaseSpeedMultiplier(
				clipName,
				phaseNormalizedTime,
				animation);
		}

        if(mainTurnClip)playbackRate=0; // One gameplay timer owns both the sampled FBX and actor yaw.
		if (advanceGait)
		{
			const float deltaTime = poseDeltaTime >= 0.0f ? poseDeltaTime : Application::GetDeltaTime();
			if (motionDrivenGait)
			{
				float turnTravelScale = 1.0f;
				if (m_IsGrounded && !m_LockOnTarget)
				{
					const auto& turn = GameTuning::Player();
					const float minimumTravel = std::clamp(turn.ReverseTurnReleaseSpeedRatio, 0.25f, 1.0f);
					// Displacement still follows the raw input. Shorten the step
					// while the body catches up to a sharp change of direction.
					turnTravelScale = PlayerTurning::AlignedStride(GetFacingInputAngleDegrees(), minimumTravel);
				}
				else if (!m_UseMainMotionSet && m_LoadedAnimationSourceMode == 0 && m_IsGrounded &&
					m_LockOnTarget && m_LockOnTargetVisible)
				{
					const auto& turn = GameTuning::Player();
					const float minimumTravel = std::clamp(turn.ReverseTurnReleaseSpeedRatio, 0.25f, 1.0f);
					// Use the pose blend to release the stride when switching
					// between forward and backward gait with a lock-on target.
					const bool entering = previousClipName != targetClipName;
					const char* outgoing = entering ? previousClipName.c_str() : m_AnimatedMesh.GetPreviousClipName();
					if (PlayerLocomotion::NeedsPhaseMatch(outgoing, targetClipName))
					{
						const float seconds = entering ? blendSeconds : m_AnimatedMesh.GetBlendDurationSeconds();
						const float progress = entering ? 0.0f : m_AnimatedMesh.GetBlendRate();
						const float endProgress = seconds > 0.0f ? progress + deltaTime / seconds : 1.0f;
						turnTravelScale = std::lerp(minimumTravel, 1.0f, Smooth01(endProgress));
					}
				}
				playbackRate = ApplyLocomotionFrame(targetClipName, phaseNormalizedTime, playbackRate,
					blendSeconds, deltaTime, turnTravelScale);
				if (!m_UseMainMotionSet && !keyedMotion && m_TargetVelocity.Length() > .2f &&
					m_CurrentSpeed < .025f && m_ContactResolved)
				{
					// Collision consumed the requested step. Show a settled stance
					// instead of cycling the legs against a wall; the next update
					// still attempts travel, so leaving the wall resumes the gait.
					clipName = "Idle";
					targetClipName = "Idle";
					playbackRate = AnimationSpeedForClip(clipName, 0.0f);
					blendSeconds = animation.LocomotionBlendSec;
					startNormalizedTime = 0.0f;
					outgoingCut = -1.0f;
					m_AnimatedMesh.SetCrossFadeMethod(AnimationTransition::IncomingMotionOffset);
				}
			}
			ResolveMovementContact();
		}
		m_AnimatedMesh.SetUsePlaybackKeys(!(advanceGait && motionDrivenGait && targetClipName != "Idle"));
		if(!m_IsGrounded)m_AnimatedMesh.CancelWalkAttackContact();
		if(!contactsOnly && previousClipName=="Walk" && targetClipName=="Attack01" && m_IsGrounded){
			const auto& footstep=GameTuning::Action();
			const auto groundProbe=[](const Vector3& sole,Vector3& hit,Vector3& normal){
				Game* game=Game::GetInstance();
				if(!game)return false;
				float nearest=(std::numeric_limits<float>::max)();
				bool found=false;
				for(const FieldGround* ground:game->GetObjects<FieldGround>()){
					if(!ground)continue;
					Vector3 point,surfaceNormal;
					if(!ground->RaycastGround(sole+Vector3(0,.5f,0),1.3f,point,surfaceNormal))continue;
					const float distance=std::abs(point.y-sole.y);
					if(distance<nearest){nearest=distance;hit=point;normal=surfaceNormal;found=true;}
				}
				return found;
			};
			m_AnimatedMesh.BeginWalkAttackContact(GetRenderWorld(),GetAnimationNormalizedTime(),
				footstep.WalkLeftFootNormalizedTime,footstep.WalkRightFootNormalizedTime,
				GetAttackAnticipationSec(1),keyedWalkAttack?walkAttackKey.Support:-1,
				keyedWalkAttack?walkAttackKey.Lift:.12f,groundProbe);
		}
		m_AnimatedMesh.SetWalkAttackContactWorld(GetRenderWorld());
        if(!m_IsGrounded)m_AnimatedMesh.CancelMotionConnection();
        if(keyedMotion && targetClipName=="Attack01")
            MotionConnection::LimitToStartup(motionConnection,GetAttackAnticipationSec(1));
        if(keyedMotion && motionConnection.Value.ContactEnabled)
            m_AnimatedMesh.BeginMotionConnection(GetRenderWorld(),motionConnection,
                m_AnimatedMesh.GetCurrentTimeSeconds());
        m_AnimatedMesh.SetMotionConnectionWorld(GetRenderWorld());
		if(!contactsOnly && previousClipName=="Walk" && targetClipName=="Attack01" &&
			m_AnimatedMesh.GetCrossFadeMethod()==AnimationTransition::WalkAttackQuintic){
			constexpr float h=1.f/240.f;
			const float elapsed=m_ActionPhaseElapsedSec;
			const float end=CalculateAttack1ChargePoseNormalized(
				GetAttackStartupSeconds(1,m_AttackUsesChargeInput),m_AttackUsesChargeInput,GetAttackResponseIndex());
			const auto* speed=m_AnimatedMesh.GetGameplaySpeedMap("Attack01");
			const auto sampleAt=[&](float time){
				const float source=CalculateAttack1ChargePoseNormalized(time,m_AttackUsesChargeInput,GetAttackResponseIndex());
				if(m_ComboMotion.EntryStart<0.f)return source;
				if(m_ComboMotion.EntryBlendSec>=0.f)
					return AnimationTimeMap::RetimePose(speed,m_ComboMotion.EntryStart,end,
						AnimationTransition::ComboStartupPose(m_ComboMotion.EntryStart,end,time,
							GetAttackAnticipationSec(1),animation.Attack1Phase.ASpeed*
							GameTuning::Action().Response[GetAttackResponseIndex()].StartupRate));
				const float start=GetAttackMotionStartNormalized();
				return end<=start+.001f || source>=end?source:
					std::lerp(std::clamp(m_ComboMotion.EntryStart,0.f,end-.001f),end,
						std::clamp((source-start)/(end-start),0.f,1.f));
			};
			const float first=attackSampleNormalized,second=sampleAt(elapsed+h),third=sampleAt(elapsed+2*h);
			m_AnimatedMesh.SetTransitionPhaseDynamics((second-first)/h,
				(third-2.f*second+first)/(h*h));
		}
		m_AnimatedMesh.Play(
			clipName,
			loop,
			playbackRate,
			restartAnimation,
			blendSeconds,
			startNormalizedTime,
			outgoingCut,
			transitionTrim && loop ? transitionTrim->TargetStart - startNormalizedTime : 0.0f);
        if(previousClipName!=m_AnimatedMesh.GetCurrentClipName())TraceDefense("animation_committed");
        if(mainTurnClip)m_AnimatedMesh.SetCurrentNormalizedTime(MainTurnNormalized());
		if (attackClip)
		{
			m_AnimatedMesh.SetCurrentNormalizedTime(attackSampleNormalized);
			AttackResponseMetrics::Animation();
		}
        if(m_WeaponRecoilElapsed>=0){
            m_AnimatedMesh.Play(clipName,false,0.f);
            m_AnimatedMesh.SetCurrentNormalizedTime(AnimationTimeMap::RetimePose(
                m_AnimatedMesh.GetGameplaySpeedMap(clipName), 0.f, 1.f,
                m_WeaponRecoilElapsed / (std::max)(m_WeaponRecoilDuration, .001f)));
            const auto& contact=WeaponContact::Settings();
            m_AnimatedMesh.SampleContactReverseRecoil(m_WeaponRecoilElapsed,
                (std::min)(contact.ReverseSec,m_WeaponRecoilDuration*.75f),contact.ReverseLookbackSec);
        }
        if(m_DefensePhase!=PlayerDefense::Phase::None){
            m_AnimatedMesh.Play(clipName,m_DefensePhase==PlayerDefense::Phase::Hold,0.f);
            const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clipName);
            const float duration = (std::max)(m_AnimatedMesh.GetClipDurationSeconds(clipName) *
                AnimationTimeMap::PhaseDurationScale(speed, 0.f, 1.f), .01f);
            const float progress = m_DefensePhase == PlayerDefense::Phase::Hold ?
                std::fmod(m_DefenseTime, duration) / duration : m_DefenseTime / duration;
            m_AnimatedMesh.SetCurrentNormalizedTime(AnimationTimeMap::RetimePose(speed, 0.f, 1.f, progress));
        }
        if (IsDodgeClipName(targetClipName))
        {
            const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clipName);
            if (speed || m_UseMainMotionSet || m_UseHunterMotionV2)
            {
                const auto& a = GameTuning::Action();
                const float total = (std::max)(a.DodgeDurationSec + a.DodgeRecoverySec, .01f);
                const float elapsed = m_ActionPhaseElapsedSec;
                const float recovery = m_UseHunterMotionV2 ? .614f : std::clamp(a.DodgeDurationSec / total, 0.f, 1.f);
                const bool moving = elapsed <= a.DodgeDurationSec;
                const float source = !m_UseHunterMotionV2 ? elapsed / total : moving
                    ? recovery * elapsed / (std::max)(a.DodgeDurationSec, .01f)
                    : recovery + (1.f - recovery) * (elapsed - a.DodgeDurationSec) / (std::max)(a.DodgeRecoverySec, .01f);
                m_AnimatedMesh.Play(clipName, false, 0.f);
                m_AnimatedMesh.SetCurrentNormalizedTime(AnimationTimeMap::RetimePose(speed,
                    moving ? 0.f : recovery, moving ? recovery : 1.f, source));
            }
        }
		if (std::strcmp(clipName, "Jump") == 0)
		{
			m_JumpAnimationRestartPending = false;
		}
		if (std::strcmp(clipName, "Hit") == 0)
		{
			m_HitAnimationRestartPending = false;
		}
		{
			PerformanceProfiler::Scope profile(PerformanceProfiler::Section::PlayerAnimation);
			float drawback = 0.0f;
			if (m_AttackStep == 1 && m_AttackUsesChargeInput)
			{
				if (m_ActionState == PlayerActionState::Attack1Anticipation)
					drawback = CalculateChargeDrawback(m_CurrentChargeTimeSec);
				else if (m_ActionState == PlayerActionState::Attack1Active)
					drawback = CalculateDrawbackRelease(m_Attack1ReleaseDrawback,m_ActionPhaseElapsedSec);
			}
			SetChargePoseLayer(drawback);
            if(m_DefensePhase==PlayerDefense::Phase::None)UpdateAttack1BodyPose(false);
            else m_AnimatedMesh.SetAttack1BodyPose({});
            const float pulse=m_WeaponImpactAge<.18f?std::sin(DirectX::XM_PI*m_WeaponImpactAge/.18f):0;
            const auto& impact=WeaponContact::Settings();
            const Vector3 impactWorld=impact.ArmIKEnabled?m_WeaponImpactDirection*(std::clamp(impact.ArmPush,0.f,.2f)*pulse):Vector3::Zero;
            m_AnimatedMesh.SetWeaponImpactOffset(Vector3::TransformNormal(impactWorld,GetRenderWorld().Invert()));
			const float poseDelta = poseDeltaTime >= 0 ? poseDeltaTime : Application::GetDeltaTime();
			const bool useBlendSpace = animation.UseLocomotionBlendSpace >= 0.5f && !contactsOnly &&
				loop && m_IsGrounded && m_JumpState == PlayerJumpState::Grounded &&
				m_ActionState == PlayerActionState::Idle && m_DefensePhase == PlayerDefense::Phase::None &&
				m_WeaponRecoilElapsed < 0.0f;
			if (useBlendSpace)
			{
				PrepareLocomotionBlendSpaceSamples();
				// Sample the actual planar travel after collision and in the actor's own axes.
				// Keep the existing clip, clock, movement and facing in charge of gameplay.
				Vector3 velocity = Vector3::Zero;
				if (m_ContactResolved && poseDelta > 0.00001f)
					velocity = (m_Position - m_ContactFrameStart) / poseDelta;
				velocity.y = 0.0f;
				const Vector3 forward = GetForwardXZ();
				const Vector3 right(forward.z, 0.0f, -forward.x);
				const auto& player = GameTuning::Player();
				m_AnimatedMesh.SetLocomotionBlendSpace({velocity.Dot(right), velocity.Dot(forward),
					velocity.Length(), player.WalkSpeed, player.RunSpeed});
			}
			else m_AnimatedMesh.ClearLocomotionBlendSpace();
			// Resolve only a penetrating Idle shoe after the transition solvers.
			// This changes the rendered leg pose, never actor movement or collision.
			CpuSkinnedMesh::FootGroundContext floorContext;
			floorContext.Enabled=m_IsGrounded && targetClipName=="Idle" && !contactsOnly;
			floorContext.ModelToWorld=GetRenderWorld();
			if(floorContext.Enabled)floorContext.Probe=[](const Vector3& sole,Vector3& hit,Vector3& normal){
				Game* game=Game::GetInstance();if(!game)return false;
				for(const FieldGround* ground:game->GetObjects<FieldGround>())
					if(ground && ground->RaycastGround(sole+Vector3(0,.8f,0),2.f,hit,normal))return true;
				return false;
			};
			m_AnimatedMesh.SetFootGroundContext(floorContext);
			m_AnimatedMesh.Update(
				poseDelta,
				m_UseHunterMotionV2 ? 0 : static_cast<int>(GameTuning::Player().SkinningMatrixMode),contactsOnly);
			if (!contactsOnly && m_ComboMotion.TravelBlendSec > 0.0f)
				m_ComboMotion.TravelBlendElapsed = (std::min)(m_ComboMotion.TravelBlendSec,
					m_ComboMotion.TravelBlendElapsed + poseDelta);
            if(!contactsOnly)m_AnimatedMesh.RecordContactReversePose(
                poseDeltaTime>=0?poseDeltaTime:Application::GetDeltaTime());
		}
		return;
	}

}

void Player::EmitActionNoise(EnemyNoiseType type, float radius)
{
	if (!Game::GetInstance() || radius <= 0.0f) return;
	EnemyNoiseEvent noise;
	noise.Position = m_Position;
	noise.Radius = radius;
	noise.Loudness = (std::max)(GameTuning::Action().NoiseIntensity, 0.0f);
	noise.Type = type;
	noise.Source = this;
	Game::GetInstance()->EmitEnemyNoise(noise);
}

void Player::TriggerFootstep(bool running, const char* footName, float normalizedTime)
{
	const PlayerActionTuning& action = GameTuning::Action();
	const float pitchMin = (std::min)(action.FootstepPitchMin, action.FootstepPitchMax);
	const float pitchMax = (std::max)(action.FootstepPitchMin, action.FootstepPitchMax);
	const float variationRate = static_cast<float>((m_FootstepEventCount * 37u) % 101u) / 100.0f;
	const float pitch = pitchMin + (pitchMax - pitchMin) * variationRate;
	if (Game::GetInstance())
	{
		m_FootstepRandomState ^= m_FootstepRandomState << 13;
		m_FootstepRandomState ^= m_FootstepRandomState >> 17;
		m_FootstepRandomState ^= m_FootstepRandomState << 5;
		int variation = static_cast<int>(m_FootstepRandomState % 4u);
		if (variation == m_NextFootstepVariation) variation = (variation + 1) % 4;
		m_NextFootstepVariation = variation;
		Game::GetInstance()->PlayFootstepSound(
			variation,
			running ? action.RunFootstepVolume : action.WalkFootstepVolume,
			pitch);
	}
	++m_FootstepEventCount;
	m_LastFootContact = footName ? footName : "Unknown";
	m_LastFootstepNormalizedTime = normalizedTime;

	// Walkはプレイヤーへ聞こえるSEだけ。Runだけが360度の敵聴覚へ通知される。
	if (running) EmitActionNoise(EnemyNoiseType::Footstep, action.RunNoiseRadius);
}

void Player::UpdateFootstepAndActionAudio()
{
	const char* clipName = GetCurrentAnimationClipName();
	const std::string clip = clipName ? clipName : "";
	const bool walking = clip == "Walk" || clip=="StrafeLeft" || clip=="StrafeRight" || clip=="BackwardWalk";
	const bool running = clip == "Run" || clip.starts_with("StrafeRun") || clip=="BackwardRun";
	const float normalized = GetAnimationNormalizedTime();

	if ((walking || running) && m_IsGrounded && m_CurrentSpeed > 0.05f && m_ActionState == PlayerActionState::Idle)
	{
		if (m_LastFootstepClip != clip)
		{
			m_LastFootstepClip = clip;
			m_PreviousFootstepNormalizedTime = normalized;
		}
		else
		{
			const PlayerActionTuning& action = GameTuning::Action();
			const float leftContact = std::clamp(
				(m_UseHunterMotionV2 || m_UseMainMotionSet) ? 0.0f : running ? action.RunLeftFootNormalizedTime : action.WalkLeftFootNormalizedTime,
				0.0f, 1.0f);
			const float rightContact = std::clamp(
				(m_UseHunterMotionV2 || m_UseMainMotionSet) ? 0.5f : running ? action.RunRightFootNormalizedTime : action.WalkRightFootNormalizedTime,
				0.0f, 1.0f);
			const auto crossed = [previous = m_PreviousFootstepNormalizedTime, normalized](float contact)
			{
				return normalized >= previous
					? previous < contact && normalized >= contact
					: previous < contact || normalized >= contact;
			};
			if (crossed(leftContact)) TriggerFootstep(running, "Left", normalized);
			if (crossed(rightContact)) TriggerFootstep(running, "Right", normalized);
			m_PreviousFootstepNormalizedTime = normalized;
		}
	}
	else
	{
		m_LastFootstepClip.clear();
		m_PreviousFootstepNormalizedTime = normalized;
	}

	if (m_ActionState == PlayerActionState::DodgeRecovery && !m_DodgeNoiseEmitted &&
		normalized >= std::clamp(GameTuning::Action().DodgeNoiseNormalizedTime, 0.0f, 1.0f))
	{
		EmitActionNoise(EnemyNoiseType::Dodge, GameTuning::Action().DodgeNoiseRadius);
		m_DodgeNoiseEmitted = true;
	}

	if (m_ActionState == PlayerActionState::DodgeRecovery && !m_DodgeSoundPlayed)
	{
		const AudioTuning& audio = GameTuning::Audio();
		if (normalized >= std::clamp(audio.DodgeSeNormalizedTime, 0.0f, 1.0f))
		{
			if (Game::GetInstance()) Game::GetInstance()->PlayDodgeSound(audio.DodgeSeVolume, audio.DodgeSePitch);
			m_DodgeSoundPlayed = true;
		}
	}
}

bool Player::IsAnimationMeshEnabled() const
{
	return m_UseAnimatedMesh && m_AnimatedMesh.IsLoaded();
}

const char* Player::GetCurrentAnimationClipName() const
{
	if (!IsAnimationMeshEnabled()) return GetActionName();
	return m_AnimatedMesh.GetCurrentClipName();
}

float Player::GetAnimationTimeSeconds() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCurrentTimeSeconds() : 0.0f;
}

float Player::GetAnimationDurationSeconds() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCurrentDurationSeconds() : 0.0f;
}

float Player::GetAnimationPlaybackRate() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetPlaybackRate() : 0.0f;
}

float Player::GetAnimationNormalizedTime() const
{
	const float duration = GetAnimationDurationSeconds();
	return duration > 0.0f
		? std::clamp(GetAnimationTimeSeconds() / duration, 0.0f, 1.0f)
		: 0.0f;
}

unsigned int Player::GetFootstepEventCount() const { return m_FootstepEventCount; }
const char* Player::GetLastFootContact() const { return m_LastFootContact.c_str(); }
float Player::GetLastFootstepNormalizedTime() const { return m_LastFootstepNormalizedTime; }

const char* Player::GetAnimationPhaseName() const
{
	return ::GetAnimationPhaseName(
		GetCurrentAnimationClipName(),
		GetAnimationNormalizedTime(),
		GetModelAnimationTuning());
}

float Player::GetAnimationPhaseSpeedMultiplier() const
{
	if (m_UseMainMotionSet && (IsLocomotionClipName(GetCurrentAnimationClipName()) || IsDodgeClipName(GetCurrentAnimationClipName()))) return 1.0f;
	if (m_UseHunterMotionV2 && !IsAttackClipName(GetCurrentAnimationClipName())) return 1.0f;
	return ::GetAnimationPhaseSpeedMultiplier(
		GetCurrentAnimationClipName(),
		GetAnimationNormalizedTime(),
		GetModelAnimationTuning());
}

void Player::SetAttackAnimationPreview(
	bool enabled,
	int attackStep,
	bool charged,
	float elapsedSec,
	float releaseSec)
{
	if (enabled && !m_AttackAnimationPreviewEnabled)
	{
		// 途中のGameplay AttackをPreviewへ持ち込まない。消費や判定を発生させずIdleへ戻す。
		m_ActionState = PlayerActionState::Idle;
		m_ActionFrame = 0;
		m_ActionPhaseElapsedSec = 0.0f;
		m_AttackStep = 0;
		m_ComboInputBuffered = false;
		ResetAttackChargeState(false);
		m_AttackHitTargets.clear();
		m_AttackBladeSampleValid = false;
		m_AttackHitWindowActive = false;
		m_AttackMoveValue = 0.0f;
		m_CurrentAttackMoveDistance = 0.0f;
		m_MoveVelocity = Vector3::Zero;
		m_MoveAcceleration = Vector3::Zero;
		m_TargetVelocity = Vector3::Zero;
		m_CurrentSpeed = 0.0f;
		Input::SetVibration(0, 0.0f);
	}

	if (m_AttackAnimationPreviewEnabled && !enabled)
	{
		m_AnimatedMesh.SetAttack1BodyPose({});
		m_AttackPreviewVisualOffset = Vector3::Zero;
		m_AttackBodyTwist = 0;
		SetChargePoseLayer(0.0f);
		m_AttackBladeSampleValid = false;
	}
	m_AttackAnimationPreviewEnabled = enabled;
	m_AttackAnimationPreviewStep = std::clamp(attackStep, 1, 3);
	m_AttackAnimationPreviewCharged = charged && m_AttackAnimationPreviewStep == 1;
	m_AttackAnimationPreviewElapsedSec = (std::max)(elapsedSec, 0.0f);
	m_AttackAnimationPreviewReleaseSec = (std::max)(releaseSec, 0.0f);
}

void Player::InitWorkshopPreview(int model,const PlayerPoseAnimation::Clip& clip)
{
    const float selection=GameTuning::Player().UseTemporaryPlayerModel;
    struct RestoreSelection{float Value;~RestoreSelection(){GameTuning::Player().UseTemporaryPlayerModel=Value;}} restore{selection};
    GameTuning::Player().UseTemporaryPlayerModel=float(std::clamp(model,0,2));
    Init();m_Rotation=Vector3::Zero;
    m_AnimatedMesh.SetPoseEdit(clip);m_AnimatedMesh.SetPoseEditsEnabled(true);
}

bool Player::IsAttackAnimationPreviewEnabled() const
{
	return m_AttackAnimationPreviewEnabled;
}

float Player::GetAnimationBlendRate() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetBlendRate() : 1.0f;
}

float Player::GetAnimationBlendDurationSeconds() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetBlendDurationSeconds() : 0.0f;
}

const char* Player::GetPreviousAnimationClipName() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetPreviousClipName() : "None";
}

const char* Player::GetAnimationCrossFadeMethodName() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCrossFadeMethodName() : "None";
}

bool Player::IsAnimationPoseDrawable() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.IsLastPoseDrawable() : true;
}

bool Player::DidAnimationUseBasePoseFallback() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.DidUseBasePoseFallback() : false;
}

float Player::GetAnimationBaseDiagonal() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetLastBaseDiagonal() : 0.0f;
}

float Player::GetAnimationSkinnedDiagonal() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetLastSkinnedDiagonal() : 0.0f;
}

float Player::GetAnimationCenterMove() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetLastCenterMove() : 0.0f;
}

int Player::GetAnimationSkinningMatrixMode() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetSkinningMatrixMode() : 0;
}

size_t Player::GetAnimationClipChannelCount() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCurrentClipChannelCount() : 0;
}

size_t Player::GetAnimationClipMatchedChannelCount() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCurrentClipMatchedChannelCount() : 0;
}

size_t Player::GetAnimationBoneCount() const
{
	return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetBoneCount() : 0;
}

size_t Player::GetAnimationVertexCount() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetVertexCount() : 0; }
size_t Player::GetAnimationIndexCount() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetIndexCount() : 0; }
size_t Player::GetAnimationSubsetCount() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetSubsetCount() : 0; }
size_t Player::GetAnimationMaterialCount() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetMaterialCount() : 0; }
size_t Player::GetAnimationTextureCount() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetTextureCount() : 0; }
const char* Player::GetAnimationModelKindName() const
{
	return m_UseHunterMotionV2 ? "Hunter Motion v02" : m_LoadedPlayerModel == 1 ? "Temporary" : "Original";
}
