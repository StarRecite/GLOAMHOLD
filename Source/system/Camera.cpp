#include "Renderer.h"
#include "Camera.h"
#include "CameraVisibility.h"
#include "Application.h"
#include "DebugTuningOverlay.h"
#include "Enemy.h"
#include "FieldGround.h"
#include "Game.h"
#include "GameTuning.h"
#include "HunterPlayer.h"
#include "Input.h"

#include <algorithm>
#include <cmath>

using namespace DirectX::SimpleMath;

namespace
{
	constexpr float ComboImpactRiseSec = .065f;
	constexpr float ComboImpactDurationSec = .34f;

	float WrapAngle(float angle)
	{
		while (angle > DirectX::XM_PI) angle -= DirectX::XM_2PI;
		while (angle < -DirectX::XM_PI) angle += DirectX::XM_2PI;
		return angle;
	}

	float MoveToward(float current, float target, float maxDelta)
	{
		if (current < target) return (std::min)(current + maxDelta, target);
		if (current > target) return (std::max)(current - maxDelta, target);
		return target;
	}

	float SmoothStep01(float value)
	{
		value = std::clamp(value, 0.0f, 1.0f);
		return value * value * (3.0f - 2.0f * value);
	}

	float ExponentialAlpha(float deltaTime, float smoothTimeSec)
	{
		if (smoothTimeSec <= 0.0001f) return 1.0f;
		return 1.0f - std::exp(-(std::max)(0.0f, deltaTime) / smoothTimeSec);
	}

	float LerpFloat(float a, float b, float t)
	{
		return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
	}

	float ViewAspectRatio()
	{
		return static_cast<float>((std::max)(1u, Application::GetWidth())) /
			static_cast<float>((std::max)(1u, Application::GetHeight()));
	}

	float CollisionClearance(const CameraTuning& tuning)
	{
		return (std::max)(CameraVisibility::Safe(tuning.CollisionRadius, .32f, .12f, 5.0f),
			CameraVisibility::NearPlaneClearance(ViewAspectRatio()) + .02f);
	}

	float CloseFraming(float boom, float distance)
	{
		return SmoothStep01(1.0f - boom / (.65f * distance));
	}

	float CombatFramingFov(const Vector3& eye, Vector3 forward, const Vector3& player,
		const Vector3& enemy, float enemyScale, float aspect)
	{
		Vector3 right = Vector3::UnitY.Cross(forward);
		if (right.LengthSquared() < .0001f) return 180.0f;
		forward.Normalize();
		right.Normalize();
		const Vector3 up = forward.Cross(right);
		const auto extent = [&](const Vector3& point, float radius) {
			const Vector3 offset = point - eye;
			const float depth = offset.Dot(forward) - radius;
			if (depth <= CameraVisibility::NearPlane) return 100.0f;
			return (std::max)(std::abs(offset.Dot(up)), (std::abs(offset.Dot(right)) + radius) / aspect) / depth;
		};
		// Keep the player's upper body and the opponent's attack pose inside the inner viewport.
		const float halfHeight = (std::max)({extent(player + Vector3(0, 2.5f, 0), .85f),
			extent(player + Vector3(0, 5.1f, 0), .55f), extent(enemy + Vector3(0, .5f, 0) * enemyScale, .55f),
			extent(enemy + Vector3(0, 6.3f, 0) * enemyScale, .85f)});
		return DirectX::XMConvertToDegrees(2.0f * std::atan(halfHeight / .85f));
	}

	Vector3 ShoulderAim(const Vector3& focus, const Vector3& chest, const Vector3& right, float close, float shoulder)
	{
		return Vector3::Lerp(focus, chest, .72f * close) + right * std::clamp(.36f * shoulder, -.85f, .85f);
	}

	float EnemyFraming(const Vector3& eye, const Vector3& aim, const Vector3& chest, const Vector3& enemy, float close)
	{
		Vector3 forward = aim - eye;
		Vector3 right = Vector3::UnitY.Cross(forward);
		if (right.LengthSquared() < .0001f) return -10.0f;
		forward.Normalize();
		right.Normalize();
		const Vector3 up = forward.Cross(right);
		const Vector3 fromEye = enemy - eye, toPlayer = chest - eye;
		const float enemyDepth = fromEye.Dot(forward), playerDepth = toPlayer.Dot(forward);
		if (enemyDepth <= CameraVisibility::NearPlane || playerDepth <= CameraVisibility::NearPlane) return -10.0f;
		const float verticalScale = std::tan(DirectX::XMConvertToRadians(
			LerpFloat(45.0f, CameraVisibility::WideFovDegrees, close) * .5f));
		const float horizontalScale = verticalScale * ViewAspectRatio();
		const float enemyX = fromEye.Dot(right) / (enemyDepth * horizontalScale);
		const float enemyY = fromEye.Dot(up) / (enemyDepth * verticalScale);
		const float playerX = toPlayer.Dot(right) / (playerDepth * horizontalScale);
		const float playerHalfWidth = .78f / (playerDepth * horizontalScale);
		const float separation = (std::min)(.35f, std::abs(enemyX - playerX) - playerHalfWidth);
		return separation - 2.0f * (std::max)(0.0f, std::abs(enemyX) - .70f)
			- (std::max)(0.0f, std::abs(enemyY) - .70f);
	}

	Vector3 SweepAimOffset(const Vector3& eye, const Vector3& aim, const Vector3& shoulder,
		const WeaponContact::Blade& blade, float close)
	{
		Vector3 forward = aim - eye;
		Vector3 right = Vector3::UnitY.Cross(forward);
		if (right.LengthSquared() < .0001f) return Vector3::Zero;
		const float distance = forward.Length();
		forward /= distance;
		right.Normalize();
		const Vector3 up = forward.Cross(right);
		const float vertical = std::tan(DirectX::XMConvertToRadians(
			LerpFloat(45.0f, CameraVisibility::WideFovDegrees, close) * .5f));
		const float horizontal = vertical * ViewAspectRatio();
		float lowX = 0.0f, highX = 0.0f, lowY = 0.0f, highY = 0.0f;
		for (const Vector3& point : {shoulder, blade.Root, blade.Tip})
		{
			const Vector3 delta = point - eye;
			const float depth = delta.Dot(forward);
			if (depth <= .25f) continue;
			const float x = delta.Dot(right) / depth, y = delta.Dot(up) / depth;
			lowX = (std::min)(lowX, x); highX = (std::max)(highX, x);
			lowY = (std::min)(lowY, y); highY = (std::max)(highY, y);
		}
		const auto shift = [](float low, float high, float extent, float limit) {
			const float inner = extent * .78f;
			const float needed = (std::max)(0.0f, high - inner) + (std::min)(0.0f, low + inner);
			return std::clamp(needed, -limit * extent, limit * extent);
		};
		return (right * shift(lowX, highX, horizontal, .55f) + up * shift(lowY, highY, vertical, .80f)) *
			(distance / (1.0f - .72f * close));
	}
}

void Camera::Init()
{
    ResetForTarget(Vector3::Zero, DirectX::XM_PI);
}

void Camera::ResetForTarget(Vector3 target, float yawRadians)
{
    m_PresentationApproach = 0.0f;
    m_DodgeHeightLocked = false;
    m_ShakeRemaining = m_ShakeDuration = m_ShakePower = 0.0f;
    m_ShakeOffset = m_ShakeDirection = Vector3::Zero;
	// まず原点を見るカメラとして初期化する。実際の追従先はGame::Updateで毎フレーム渡される。
	m_Target = target;
	m_FocusTarget = m_Target;

	// 背面からプレイヤーを見る初期角度。
	m_Yaw = WrapAngle(yawRadians);

	// 水平開始だと背中装甲と同じ高さへカメラが入りやすいため、少し上から見下ろすTPS角度で始める。
	// 操作後は従来どおりDebug設定のMin/MaxPitch範囲内で自由に回せる。
	m_Pitch = DirectX::XMConvertToRadians(-12.0f);
	m_Distance = GameTuning::Camera().Distance;
	m_CollisionDistance = m_Distance;
	m_TargetHeight = GameTuning::Camera().Height;
	m_ViewFocus = m_Target + Vector3(0.0f, m_TargetHeight, 0.0f);
	m_DesiredViewFocus = m_ViewFocus;
	m_DesiredPosition = m_Position;
	m_LockOnPoint = m_Target;
	m_LockOnEnabled = false;
	m_LockOnTarget = Vector3::Zero;
	m_LockOnFocusBlend = 0.0f;
	m_LockOnManualReturnDelayRemainingSec = 0.0f;
	m_LockOnRawTargetYaw = m_Yaw;
	m_HasLockOnBearing = false;
	m_LockOnTargetYaw = m_Yaw;
	m_LockOnYawDifference = 0.0f;
	m_LockOnYawVelocity = 0.0f;
	m_LockOnBasePitch = m_Pitch;
	m_LockOnTargetPitch = m_Pitch;
	m_LockOnPitchDifference = 0.0f;
	m_LockOnPitchVelocity = 0.0f;
	m_LockOnTargetDistance = 0.0f;
	m_ComboImpactAge = m_ComboImpactPeak = m_ComboFovReduction = 0.0f;
	m_ComboImpactTarget = nullptr;
    m_RiposteActive=false;m_RiposteBlend=0;m_RipostePosition=Vector3::Zero;
	Update(true);
}

void Camera::Update(bool initializeOnly)
{
	CameraTuning& tuning = GameTuning::Camera();
	const float deltaTime = initializeOnly ? 0.0f : Application::GetDeltaTime();
	const Vector3 previousRight(std::cos(m_Yaw), 0.0f, -std::sin(m_Yaw));
	const float previousShoulder = (m_Position - m_DesiredPosition).Dot(previousRight);
	m_Distance = std::clamp(tuning.Distance - m_PresentationApproach, 1.0f, 80.0f);
	m_TargetHeight = std::clamp(tuning.Height, -10.0f, 30.0f);

	// 秒指定の指数補間でPlayerを追う。固定Lerp係数を使わないため30/60FPSで追従感が変わらない。
	const float followMultiplier = std::clamp(tuning.FollowSpeed, 0.0f, 4.0f);
	const float followRate = followMultiplier <= 0.0f ? 0.0f : ExponentialAlpha(
		deltaTime * followMultiplier, std::clamp(tuning.PositionSmoothTimeSec, 0.0f, 2.0f));
	m_FocusTarget = Vector3::Lerp(m_FocusTarget, m_Target, followRate);
	if (m_LockOnEnabled)
	{
		// The orbit and aim use the same current horizontal pivot.
		m_FocusTarget.x = m_Target.x;
		m_FocusTarget.z = m_Target.z;
	}
	if (m_DodgeHeightLocked) m_FocusTarget.y = m_DodgeAnchorY;

	// Input側で前フレームからのマウス移動量を計算済みなので、それをカメラ角度に変換する。
	const DirectX::XMFLOAT2 mouseMove = initializeOnly ? DirectX::XMFLOAT2{} : Input::GetMouseMove();
	const DirectX::XMFLOAT2 rightStick = initializeOnly ? DirectX::XMFLOAT2{} : Input::GetCameraInput();

	// マウス/右スティックでカメラだけを回す。
	// ゲーム画面上のカーソル移動をそのまま視点へ反映する。
	// ここではプレイヤーのRotationを変更しない。Playerは移動入力がある時だけMoveDirectionへ向く。
	bool manualCameraInput = false;
	if (!DebugTuningOverlay::WantsMouseCapture())
	{
		const float mouseSensitivity = std::clamp(tuning.MouseSensitivity, 0.0f, 5.0f);
		const float yawSpeed = (std::max)(0.0f, tuning.YawSpeed);
		const float pitchSpeed = (std::max)(0.0f, tuning.PitchSpeed);
		if (!m_LockOnEnabled) m_Yaw += mouseMove.x * yawSpeed * mouseSensitivity;
		m_Pitch -= mouseMove.y * pitchSpeed * mouseSensitivity;
		manualCameraInput = (!m_LockOnEnabled && std::fabs(mouseMove.x) > 0.01f) || std::fabs(mouseMove.y) > 0.01f;

	}
	// A mouse hovering the panel only captures that device. Pad UI navigation
	// is gated independently by Input::GetCameraInput().
	{
		// Input側でRadial DeadZoneと0～1再マッピング済み。ここでは二重補正しない。
		if (!m_LockOnEnabled && std::fabs(rightStick.x) > 0.00001f)
		{
			m_Yaw += rightStick.x * (std::max)(0.0f, tuning.StickYawSpeed) * deltaTime;
			manualCameraInput = true;
		}
		if (std::fabs(rightStick.y) > 0.00001f)
		{
			m_Pitch += rightStick.y * (std::max)(0.0f, tuning.StickPitchSpeed) * deltaTime;
			manualCameraInput = true;
		}
	}
	if (m_LockOnEnabled && manualCameraInput)
	{
		m_LockOnManualReturnDelayRemainingSec =
			(std::max)(0.0f, tuning.LockOnManualReturnDelaySec);
		m_LockOnPitchVelocity = 0.0f;
	}
	else
	{
		m_LockOnManualReturnDelayRemainingSec =
			(std::max)(0.0f, m_LockOnManualReturnDelayRemainingSec - deltaTime);
	}

	// Rotating with the target and easing into a newly acquired lock are separate.
	const float focusStep = (std::max)(0.0f, tuning.LockOnFocusSpeed) * deltaTime;
	if (m_LockOnEnabled)
	{
		Vector3 toTarget = m_LockOnTarget - m_Target;
		m_LockOnPoint = m_LockOnTarget + Vector3(0.0f, tuning.LockOnTargetHeight, 0.0f);
		const float heightDifference =
			m_LockOnPoint.y -
			(m_Target.y + m_TargetHeight);
		toTarget.y = 0.0f;
		m_LockOnTargetDistance = toTarget.Length();
		if (m_LockOnTargetDistance > 0.0001f)
		{
			const float screenRightOffset = DirectX::XMConvertToRadians(
				std::clamp(tuning.LockOnEnemyScreenRightDeg, -30.0f, 30.0f));
			const float bearing = WrapAngle(std::atan2f(toTarget.x, toTarget.z) - screenRightOffset);
			if (m_HasLockOnBearing)
			{
				const float turn = WrapAngle(bearing - m_LockOnRawTargetYaw);
				m_Yaw = WrapAngle(m_Yaw + turn);
				m_LockOnTargetYaw = WrapAngle(m_LockOnTargetYaw + turn);
			}
			m_HasLockOnBearing = true;
			m_LockOnRawTargetYaw = bearing;

			// These limits ease out the acquisition offset in the rotating frame.
			const float rawTargetDifference = WrapAngle(bearing - m_LockOnTargetYaw);
			const float closeDistance = (std::max)(tuning.LockOnCloseDistance, 0.01f);
			const float distanceRate = SmoothStep01(m_LockOnTargetDistance / closeDistance);
			const float minimumCloseScale =
				std::clamp(tuning.LockOnCloseYawSpeedScale, 0.1f, 1.0f);
			const float closeScale = minimumCloseScale + (1.0f - minimumCloseScale) * distanceRate;
			const float targetYawStep =
				(std::max)(tuning.LockOnTargetYawSmoothingSpeed, 0.0f) * closeScale * deltaTime;
			m_LockOnTargetYaw = WrapAngle(
				m_LockOnTargetYaw + std::clamp(rawTargetDifference, -targetYawStep, targetYawStep));

			m_LockOnYawDifference = WrapAngle(m_LockOnTargetYaw - m_Yaw);
			{
				const float absoluteYawErrorDeg = DirectX::XMConvertToDegrees(std::fabs(m_LockOnYawDifference));
				const float deadZoneDeg = std::clamp(tuning.LockOnYawDeadZoneDeg, 0.0f, 30.0f);
				const float slowThresholdDeg = std::clamp(
					tuning.LockOnYawSlowThresholdDeg, deadZoneDeg + 0.01f, 178.0f);
				const float fastThresholdDeg = std::clamp(
					tuning.LockOnYawFastThresholdDeg, slowThresholdDeg + 0.01f, 179.0f);
				const float slowScale = std::clamp(tuning.LockOnYawSlowSpeedScale, 0.0f, 1.0f);
				const float normalScale = std::clamp(tuning.LockOnYawNormalSpeedScale, slowScale, 1.0f);
				float errorSpeedScale = 0.0f;
				if (absoluteYawErrorDeg > deadZoneDeg && absoluteYawErrorDeg <= slowThresholdDeg)
				{
					const float t = SmoothStep01((absoluteYawErrorDeg - deadZoneDeg) / (slowThresholdDeg - deadZoneDeg));
					errorSpeedScale = LerpFloat(0.05f, slowScale, t);
				}
				else if (absoluteYawErrorDeg <= fastThresholdDeg && absoluteYawErrorDeg > slowThresholdDeg)
				{
					const float t = SmoothStep01((absoluteYawErrorDeg - slowThresholdDeg) / (fastThresholdDeg - slowThresholdDeg));
					errorSpeedScale = LerpFloat(slowScale, normalScale, t);
				}
				else if (absoluteYawErrorDeg > fastThresholdDeg)
				{
					const float t = SmoothStep01((absoluteYawErrorDeg - fastThresholdDeg) / (180.0f - fastThresholdDeg));
					errorSpeedScale = LerpFloat(normalScale, 1.0f, t);
				}
				const float maxYawSpeed =
					(std::max)(tuning.LockOnCameraMaxYawSpeed, 0.0f) * closeScale * errorSpeedScale;
				const float desiredYawVelocity = std::clamp(
					m_LockOnYawDifference * (std::max)(tuning.LockOnCameraYawSpeed, 0.0f),
					-maxYawSpeed, maxYawSpeed);
				m_LockOnYawVelocity = MoveToward(
					m_LockOnYawVelocity,
					desiredYawVelocity,
					(std::max)(tuning.LockOnCameraYawAcceleration, 0.0f) * deltaTime);
				m_Yaw = WrapAngle(m_Yaw + m_LockOnYawVelocity * deltaTime);
			}

			// 高低差が小さい時はLock開始時のPitchを維持する。大きい時だけ穏やかに補正する。
			const float heightDeadZone = (std::max)(tuning.LockOnPitchHeightDeadZone, 0.0f);
			float correctedHeight = 0.0f;
			if (std::fabs(heightDifference) > heightDeadZone)
			{
				correctedHeight = std::copysign(std::fabs(heightDifference) - heightDeadZone, heightDifference);
			}
			const float pitchOffset = std::atan2f(
				correctedHeight,
				(std::max)(m_LockOnTargetDistance, closeDistance)) *
				std::clamp(tuning.LockOnPitchHeightInfluence, 0.0f, 1.0f);
			m_LockOnTargetPitch = m_LockOnBasePitch + pitchOffset;
			m_LockOnPitchDifference = m_LockOnTargetPitch - m_Pitch;
			if (m_LockOnManualReturnDelayRemainingSec <= 0.0f)
			{
				const float maxPitchSpeed = (std::max)(tuning.LockOnCameraPitchSpeed, 0.0f);
				const float desiredPitchVelocity = std::clamp(
					m_LockOnPitchDifference * 2.0f, -maxPitchSpeed, maxPitchSpeed);
				m_LockOnPitchVelocity = MoveToward(
					m_LockOnPitchVelocity,
					desiredPitchVelocity,
					(std::max)(tuning.LockOnCameraPitchAcceleration, 0.0f) * deltaTime);
				m_Pitch += m_LockOnPitchVelocity * deltaTime;
			}
			else
			{
				m_LockOnPitchVelocity = MoveToward(
					m_LockOnPitchVelocity, 0.0f,
					(std::max)(tuning.LockOnCameraPitchAcceleration, 0.0f) * deltaTime);
			}
		}
		else
		{
			m_HasLockOnBearing = false;
			m_LockOnYawVelocity = 0.0f;
		}
		m_LockOnFocusBlend = (std::min)(1.0f, m_LockOnFocusBlend + focusStep);
	}
	else
	{
		m_LockOnFocusBlend = (std::max)(0.0f, m_LockOnFocusBlend - focusStep);
		m_LockOnManualReturnDelayRemainingSec = 0.0f;
		m_LockOnRawTargetYaw = m_Yaw;
		m_HasLockOnBearing = false;
		m_LockOnTargetYaw = m_Yaw;
		m_LockOnYawDifference = 0.0f;
		m_LockOnYawVelocity = 0.0f;
		m_LockOnTargetPitch = m_Pitch;
		m_LockOnPitchDifference = 0.0f;
		m_LockOnPitchVelocity = 0.0f;
		m_LockOnTargetDistance = 0.0f;
		m_LockOnPoint = m_Target + Vector3(0.0f, m_TargetHeight, 0.0f);
	}

	// 上下角度は調整値で制限する。
	// カメラPitchは移動方向のYには使わないため、見上げ/見下ろし中もプレイヤーは水平移動する。
	float minPitch = DirectX::XMConvertToRadians(tuning.MinPitchDeg);
	float maxPitch = DirectX::XMConvertToRadians(tuning.MaxPitchDeg);
	if (minPitch > maxPitch)
	{
		std::swap(minPitch, maxPitch);
	}
	m_Pitch = std::clamp(m_Pitch, minPitch, maxPitch);

	// Camera PositionはPlayerだけを基準にする。Enemy移動はこの位置へ直接加算しない。
	const Vector3 focus = m_FocusTarget + Vector3(0.0f, m_TargetHeight, 0.0f);
	Vector3 lockViewPoint = m_LockOnPoint;
	lockViewPoint.y -= tuning.LockOnTargetScreenYOffset;
	const float lockFocusWeight = std::clamp(tuning.LockOnFocusWeight, 0.0f, 1.0f);
	m_DesiredViewFocus = Vector3::Lerp(
		focus,
		lockViewPoint,
		m_LockOnFocusBlend * lockFocusWeight);
	const float horizontalViewAlpha = m_LockOnEnabled ? 1.0f : ExponentialAlpha(
		deltaTime, std::clamp(tuning.LockOnViewHorizontalSmoothTimeSec, 0.0f, 2.0f));
	float verticalViewAlpha = ExponentialAlpha(
		deltaTime, std::clamp(tuning.LockOnViewVerticalSmoothTimeSec, 0.0f, 2.0f));
	const float cosPitch = std::cosf(m_Pitch);

	// 球面座標の考え方で、Yaw/Pitch/距離からカメラのオフセットを作る。
	Vector3 offset;
	offset.x = std::sinf(m_Yaw) * cosPitch * m_Distance;
	offset.y = std::sinf(m_Pitch) * m_Distance;
	offset.z = std::cosf(m_Yaw) * cosPitch * m_Distance;

	auto* game = Game::GetInstance();
	const bool fadeWalls = tuning.WallFadeEnabled >= .5f &&
		CameraVisibility::Safe(tuning.WallOpacity, 1.0f, .05f, 1.0f) < .999f;
	const auto grounds = game && (tuning.CollisionEnabled >= .5f || fadeWalls) ?
		game->GetObjects<FieldGround>() : std::vector<FieldGround*>{};
	const bool passThrough = tuning.CollisionEnabled < .5f || CameraVisibility::UseWallPassThrough(
		tuning.CollisionEnabled, tuning.WallPassThroughEnabled, tuning.WallFadeEnabled, tuning.WallOpacity);
	const float radius = CollisionClearance(tuning);
	const auto sweep = [&](const Vector3& from, Vector3 to)
	{
		if (Vector3::DistanceSquared(from, to) < 1e-10f) return from;
		for (const auto* ground : grounds)
			to = ground->ClipCameraPosition(from, to, radius, passThrough);
		return to;
	};

	// A lagged follow point can cut through an inside corner. Check it from
	// the current player anchor before starting the camera boom sweep.
	Vector3 playerAnchor = m_Target + Vector3(0.0f, m_TargetHeight, 0.0f);
	Vector3 collisionFocus = focus;
	if (m_DodgeHeightLocked)
		playerAnchor.y = collisionFocus.y = m_DodgeCameraY;
	collisionFocus = sweep(playerAnchor, collisionFocus);
	m_DesiredPosition = collisionFocus - offset;
	if (m_DodgeHeightLocked) m_DesiredPosition.y = m_DodgeCameraY;
	const Vector3 clippedPosition = sweep(collisionFocus, m_DesiredPosition);

	const Vector3 desiredFromFocus = m_DesiredPosition - collisionFocus;
	const float desiredDistance = desiredFromFocus.Length();
	const float availableDistance = (clippedPosition - collisionFocus).Length();
	m_CollisionDistance = CameraVisibility::RecoverBoom(
		m_CollisionDistance, (std::min)(availableDistance, desiredDistance),
		tuning.CollisionRecoverySpeed * deltaTime);
	m_Position = availableDistance > 0.0001f ?
		Vector3::Lerp(collisionFocus, clippedPosition, m_CollisionDistance / availableDistance) : collisionFocus;
	if (!grounds.empty())
	{
		const Vector3 orbitRight(std::cos(m_Yaw), 0.0f, -std::sin(m_Yaw));
		const float close = CloseFraming(m_CollisionDistance, m_Distance);
		const float shoulder = 2.4f * close;
		if (shoulder > 0.0f)
		{
			const float right = (std::max)(0.0f, (sweep(m_Position, m_Position + orbitRight * shoulder) - m_Position).Dot(orbitRight));
			const float left = (std::max)(0.0f, (m_Position - sweep(m_Position, m_Position - orbitRight * shoulder)).Dot(orbitRight));
			// Keep the last shoulder when clearance is close so brushing a
			// corner does not flip the view back and forth.
			constexpr float switchMargin = .35f;
			const bool useLeft = previousShoulder < -.02f ? left + switchMargin >= right : left > right + switchMargin;
			float target = useLeft ? -left : right;
			Enemy* framedThreat = nullptr;
			if (!manualCameraInput && close > .25f)
			{
				const Vector3 chest(m_Target.x, (m_DodgeHeightLocked ? m_DodgeAnchorY : m_Target.y) + 2.9f, m_Target.z);
				const Vector3 orbitForward(-orbitRight.z, 0.0f, orbitRight.x);
				Enemy* threat = nullptr;
				float nearest = 6.0f * 6.0f;
				game->VisitObjects([&](auto* object) {
					auto* enemy = dynamic_cast<Enemy*>(object);
					if (!enemy || !enemy->IsAlive() || !enemy->HasAggro()) return;
					const Vector3 direction = enemy->GetPosition() - m_Target;
					const float distance = direction.LengthSquared();
					if (distance >= nearest || orbitForward.Dot(direction) <= .35f * std::sqrt(distance)) return;
					threat = enemy;
					nearest = distance;
				});
				if (threat)
				{
					const Vector3 enemyUpper = threat->GetPosition() + Vector3(0,3.6f,0);
					const bool behindWall = std::any_of(grounds.begin(), grounds.end(), [&](const FieldGround* ground) {
						Vector3 hit;
						std::string name;
						return ground->RaycastVisionObstacle(chest, enemyUpper, hit, name);
					});
					if (!behindWall)
					{
						framedThreat = threat;
						const auto framing = [&](float offset) {
							return EnemyFraming(m_Position + orbitRight * offset,
								ShoulderAim(m_ViewFocus, chest, orbitRight, close, offset), chest, enemyUpper, close);
						};
						float best = framing(target);
						if (best < .12f)
						{
							// The widest shoulder can line up the enemy with the player's back.
							// All alternative offsets lie within the already-swept interval.
							for (const float candidate : {0.0f, -.5f * left, .5f * right, -left, right})
							{
								const float score = framing(candidate);
								if (score <= best + .08f) continue;
								target = candidate;
								best = score;
							}
						}
					}
				}
			}
			const float offset = initializeOnly ? target : MoveToward(previousShoulder, target, 10.0f * deltaTime);
			const float actualShoulder = std::clamp(offset, -left, right);
			m_Position += orbitRight * actualShoulder;
			WeaponContact::Blade blade{};
			if (framedThreat)
			{
				const EnemyState state = framedThreat->GetState();
				const Vector3 enemyUpper = framedThreat->GetPosition() + Vector3(0,3.6f,0);
				const bool sweeping = (state == EnemyState::AttackWindup || state == EnemyState::AttackActive) &&
					framedThreat->GetSweepBlade(blade);
				const bool approaching = close > .55f && (state == EnemyState::Alert || state == EnemyState::Chase);
				if (sweeping || approaching)
				{
					// Leave room for the upright sword before the first windup pose is sampled.
					if (!sweeping) blade = {enemyUpper, enemyUpper + Vector3(0,2.9f,0)};
					const Vector3 chest(m_Target.x, (m_DodgeHeightLocked ? m_DodgeAnchorY : m_Target.y) + 2.9f, m_Target.z);
					const Vector3 aim = ShoulderAim(m_DesiredViewFocus, chest, orbitRight, close, actualShoulder);
					const Vector3 correction = SweepAimOffset(m_Position, aim, enemyUpper, blade, close);
					m_DesiredViewFocus += correction;
					if (correction.y > 0.0f)
						verticalViewAlpha = (std::max)(verticalViewAlpha, ExponentialAlpha(deltaTime, .065f));
				}
			}
		}
	}
	m_ViewFocus.x = LerpFloat(m_ViewFocus.x, m_DesiredViewFocus.x, horizontalViewAlpha);
	m_ViewFocus.z = LerpFloat(m_ViewFocus.z, m_DesiredViewFocus.z, horizontalViewAlpha);
	m_ViewFocus.y = LerpFloat(m_ViewFocus.y, m_DesiredViewFocus.y, verticalViewAlpha);
	if (m_DodgeHeightLocked) m_ViewFocus.y = m_DodgeFocusY;

	m_ComboFovReduction = 0.0f;
	if (m_ComboImpactPeak > 0.0f)
	{
		m_ComboImpactAge += deltaTime;
		const auto* player = game ? game->GetFirstObject<Player>() : nullptr;
		const auto* enemy = player ? player->GetLockOnTarget() : nullptr;
		if (m_ComboImpactAge >= ComboImpactDurationSec || !m_LockOnEnabled || !enemy ||
			enemy != m_ComboImpactTarget || !enemy->IsAlive() ||
			!player->IsAlive() || !player->IsLockOnTargetVisible() || manualCameraInput || m_DodgeHeightLocked ||
			m_CollisionDistance < .9f * m_Distance)
		{
			m_ComboImpactPeak = 0.0f;
			m_ComboImpactTarget = nullptr;
			return;
		}
		const Vector3 enemyChest = m_LockOnTarget + Vector3(0, 3.2f * enemy->GetModelSizeMultiplier(), 0);
		bool nearbyThreat = false;
		game->VisitObjects([&](auto* object) {
			const auto* other = dynamic_cast<const Enemy*>(object);
			if (other && other != enemy && other->IsAlive() && other->HasAggro() &&
				Vector3::DistanceSquared(m_Target, other->GetPosition()) < 64.0f)
				nearbyThreat = true;
		});
		if (nearbyThreat) return;
		const bool occluded = std::any_of(grounds.begin(), grounds.end(), [&](const FieldGround* ground) {
			Vector3 hit;
			std::string name;
			return ground->RaycastVisionObstacle(m_Position, enemyChest, hit, name);
		});
		if (occluded) return;

		const float pulse = SmoothStep01(m_ComboImpactAge / ComboImpactRiseSec) *
			(1.0f - SmoothStep01((m_ComboImpactAge - ComboImpactRiseSec) / (ComboImpactDurationSec - ComboImpactRiseSec)));
		const float requiredFov = CombatFramingFov(m_Position, GetViewDirection(), m_Target,
			m_LockOnTarget, enemy->GetModelSizeMultiplier(), ViewAspectRatio());
		m_ComboFovReduction = std::clamp(45.0f - requiredFov, 0.0f, m_ComboImpactPeak * pulse);
	}
}

Vector3 Camera::GetViewDirection() const
{
	const float close = CloseFraming(m_CollisionDistance, m_Distance);
	const Vector3 orbitRight(std::cos(m_Yaw), 0.0f, -std::sin(m_Yaw));
	const float floorY = m_DodgeHeightLocked ? m_DodgeAnchorY : m_Target.y;
	const Vector3 chest(m_Target.x, floorY + 2.9f, m_Target.z);
	const float shoulder = (m_Position - m_DesiredPosition).Dot(orbitRight);
	const Vector3 direction = ShoulderAim(m_ViewFocus, chest, orbitRight, close, shoulder) - m_Position;
	if (direction.Cross(Vector3::UnitY).LengthSquared() < .0001f)
		return Vector3(std::sin(m_Yaw), 0.0f, std::cos(m_Yaw));
	return direction;
}

float Camera::GetVerticalFov() const
{
	const float close = CloseFraming(m_CollisionDistance, m_Distance);
	return DirectX::XMConvertToRadians(LerpFloat(45.0f, CameraVisibility::WideFovDegrees, close) - m_ComboFovReduction);
}

CameraVisibility::ViewFrustum Camera::GetVisibilityFrustum() const
{
	// Use the draw camera's framing without its short-lived positional shake.
	return {m_Position, GetViewDirection(), GetVerticalFov(), ViewAspectRatio()};
}

void Camera::SetCamera(int mode)
{
	if (m_TitlePoseActive && mode == 0)
	{
		Renderer::SetViewMatrix(&m_ViewMatrix);
		Renderer::SetProjectionMatrix(&m_ProjectionMatrix);
		return;
	}
	if (mode == 0)
	{
		// Camera PositionはPlayer追従、Camera Rotationは独立したView Focus追従として扱う。
		// Collisionで位置が前へ押されても、最新位置からView Focusを見直すのでEnemyを見失いにくい。
		const Vector3 up = Vector3(0.0f, 1.0f, 0.0f);

		const Vector3 forward = GetViewDirection();
		Vector3 eye = GetRenderPosition();
        Vector3 aim=eye+forward;
        if(m_RiposteBlend>0.0f){
            // Frame both upper bodies from the enemy's shoulder side.
            Vector3 toward=m_RipostePosition-m_Target;toward.y=0;
            if(toward.LengthSquared()>.01f){
                toward.Normalize();const Vector3 side(toward.z,0,-toward.x);
                const auto& tuning=GameTuning::Camera();
                const float distance=std::clamp(tuning.RiposteCameraDistance,.6f,8.f);
                const float orbit=DirectX::XMConvertToRadians(std::clamp(tuning.RiposteCameraOrbitDeg,-140.f,140.f));
                const Vector3 shoulder=m_RipostePosition+Vector3(0,std::clamp(tuning.RiposteCameraEyeHeight,1.f,7.f),0)+
                    (side*std::sin(orbit)+toward*std::cos(orbit))*distance;
                const Vector3 center=(m_Target+m_RipostePosition)*.5f+Vector3(0,std::clamp(tuning.RiposteCameraFocusHeight,1.f,7.f),0);
                eye=Vector3::Lerp(eye,shoulder,m_RiposteBlend);
                aim=Vector3::Lerp(aim,center,m_RiposteBlend);
            }
        }
		m_ViewMatrix = DirectX::XMMatrixLookAtLH(eye, aim, up);
		Renderer::SetViewMatrix(&m_ViewMatrix);

		constexpr float farPlane = 1000.0f;

		// ウィンドウサイズに合わせた遠近法射影を設定する。
		// HUD側で敵の頭上を画面座標へ投影するため、行列をメンバにも保持しておく。
		m_ProjectionMatrix =
			DirectX::XMMatrixPerspectiveFovLH(GetVerticalFov(), ViewAspectRatio(), CameraVisibility::NearPlane, farPlane);
		Renderer::SetProjectionMatrix(&m_ProjectionMatrix);
	}
	else if (mode == 1)
	{
		// 2D表示やデバッグ表示で使える正射影モード。
		const Vector3 pos = { 0.0f, 0.0f, -10.0f };
		const Vector3 tgt = { 0.0f, 0.0f, 1.0f };
		const Vector3 up = Vector3(0.0f, 1.0f, 0.0f);
		m_ViewMatrix = DirectX::XMMatrixLookAtLH(pos, tgt, up);
		Renderer::SetViewMatrix(&m_ViewMatrix);

		constexpr float nearPlane = 1.0f;
		constexpr float farPlane = 1000.0f;

		m_ProjectionMatrix = DirectX::XMMatrixOrthographicLH(
			static_cast<float>(Application::GetWidth()),
			static_cast<float>(Application::GetHeight()),
			nearPlane,
			farPlane);
		m_ProjectionMatrix = DirectX::XMMatrixTranspose(m_ProjectionMatrix);
		Renderer::SetProjectionMatrix(&m_ProjectionMatrix);
	}
}

void Camera::SetTitlePose(Vector3 eye, Vector3 focus, float fovDegrees)
{
	m_TitlePoseActive = true;
	m_Position = eye;
	m_ViewFocus = focus;
	m_ViewMatrix = DirectX::XMMatrixLookAtLH(eye, focus, Vector3::UnitY);
	m_ProjectionMatrix = DirectX::XMMatrixPerspectiveFovLH(
		DirectX::XMConvertToRadians(std::clamp(fovDegrees, 25.0f, 75.0f)),
		ViewAspectRatio(), CameraVisibility::NearPlane, 1000.0f);
}

void Camera::Uninit()
{
}

void Camera::SetTarget(Vector3 target)
{
	// カメラが追いかける中心点を更新する。
	m_Target = target;
}

void Camera::SetDodgeHeightLock(bool enabled)
{
    if (enabled && !m_DodgeHeightLocked)
    {
        m_DodgeCameraY = m_Position.y;
        m_DodgeFocusY = m_ViewFocus.y;
        m_DodgeAnchorY = m_FocusTarget.y;
    }
    m_DodgeHeightLocked = enabled;
}

void Camera::SetLockOnTarget(bool enabled, Vector3 target)
{
	const bool lockStarted = enabled && !m_LockOnEnabled;
	m_LockOnEnabled = enabled;
	if (enabled)
	{
		m_LockOnTarget = target;
		if (lockStarted)
		{
			// 現在角度を開始点にするため、E/R3を押した瞬間もCameraはSnapしない。
			m_LockOnRawTargetYaw = m_Yaw;
			m_HasLockOnBearing = false;
			m_LockOnTargetYaw = m_Yaw;
			m_LockOnYawDifference = 0.0f;
			m_LockOnYawVelocity = 0.0f;
			m_LockOnBasePitch = m_Pitch;
			m_LockOnTargetPitch = m_Pitch;
			m_LockOnPitchDifference = 0.0f;
			m_LockOnPitchVelocity = 0.0f;
		}
	}
}

#if defined(_DEBUG)
void Camera::SetDebugAngles(float yawRadians, float pitchRadians)
{
	m_Yaw = WrapAngle(yawRadians);
	m_Pitch = pitchRadians;
	m_LockOnRawTargetYaw = m_Yaw;
	m_HasLockOnBearing = false;
	m_LockOnTargetYaw = m_Yaw;
	m_LockOnYawDifference = 0.0f;
	m_LockOnYawVelocity = 0.0f;
	m_LockOnBasePitch = m_Pitch;
	m_LockOnTargetPitch = m_Pitch;
	m_LockOnPitchDifference = 0.0f;
	m_LockOnPitchVelocity = 0.0f;
}
#endif

bool Camera::IsLockOnEnabled() const
{
	return m_LockOnEnabled;
}

float Camera::GetLockOnFocusBlend() const
{
	return m_LockOnFocusBlend;
}

float Camera::GetLockOnManualReturnDelayRemainingSec() const
{
	return m_LockOnManualReturnDelayRemainingSec;
}

float Camera::GetLockOnRawTargetYaw() const { return m_LockOnRawTargetYaw; }
float Camera::GetLockOnTargetYaw() const { return m_LockOnTargetYaw; }
float Camera::GetLockOnYawDifference() const { return m_LockOnYawDifference; }
float Camera::GetLockOnYawVelocity() const { return m_LockOnYawVelocity; }
float Camera::GetLockOnTargetPitch() const { return m_LockOnTargetPitch; }
float Camera::GetLockOnPitchDifference() const { return m_LockOnPitchDifference; }
float Camera::GetLockOnPitchVelocity() const { return m_LockOnPitchVelocity; }
float Camera::GetLockOnTargetDistance() const { return m_LockOnTargetDistance; }
Vector3 Camera::GetLockOnPoint() const { return m_LockOnPoint; }
Vector3 Camera::GetDesiredPosition() const { return m_DesiredPosition; }
Vector3 Camera::GetViewFocus() const { return m_ViewFocus; }
Vector3 Camera::GetDesiredViewFocus() const { return m_DesiredViewFocus; }

Vector3 Camera::GetPosition() const
{
	return m_Position;
}

Vector3 Camera::GetRenderPosition() const
{
	return m_Position + m_ShakeOffset;
}

Vector3 Camera::GetTarget() const
{
	return m_Target;
}

float Camera::GetYaw() const
{
	return m_Yaw;
}

float Camera::GetPitch() const
{
	return m_Pitch;
}

Vector3 Camera::GetForwardXZ() const
{
	// 実際のCamera -> View Focusを使い、PlayerForwardとは独立させる。
	Vector3 forward = GetViewDirection();
	forward.y = 0.0f;
	if (forward.LengthSquared() <= 0.0001f)
	{
		forward = Vector3(std::sinf(m_Yaw), 0.0f, std::cosf(m_Yaw));
	}
	forward.Normalize();
	return forward;
}

Vector3 Camera::GetRightXZ() const
{
	// 実際のCamera Forwardと直交する右方向を返す。
	const Vector3 forward = GetForwardXZ();
	Vector3 right(forward.z, 0.0f, -forward.x);
	right.Normalize();
	return right;
}

float Camera::GetDistance() const
{
	return m_Distance;
}

float Camera::GetCollisionDistance() const
{
	return m_CollisionDistance;
}

float Camera::GetTargetHeight() const
{
	return m_TargetHeight;
}

const Matrix& Camera::GetViewMatrix() const
{
	// 3D空間上の点を画面上の位置へ変換するHUD処理で使う。
	return m_ViewMatrix;
}

const Matrix& Camera::GetProjectionMatrix() const
{
	// 3D空間上の点を画面上の位置へ変換するHUD処理で使う。
	return m_ProjectionMatrix;
}


void Camera::RequestShake(float power, float duration)
{
    if(!std::isfinite(power) || !std::isfinite(duration))return;
    power = std::clamp(power, 0.0f, 0.2f);
    duration = std::clamp(duration, 0.0f, 0.4f);
    if (duration <= 0 || power <= 0) return;
    if(m_ShakeRemaining<=0 || power>m_ShakePower)m_ShakeDirection=Vector3::Zero;
    m_ShakePower = m_ShakeRemaining > 0 ? (std::max)(m_ShakePower,power) : power;
    m_ShakeDuration = (std::max)(m_ShakeRemaining,duration);
    m_ShakeRemaining = m_ShakeDuration;
}

void Camera::RequestDirectionalShake(float power,float duration,Vector3 worldDirection)
{
    if(!std::isfinite(power) || !std::isfinite(duration) || power<=0 || duration<=0 ||
       !std::isfinite(worldDirection.x) || !std::isfinite(worldDirection.y) ||
       !std::isfinite(worldDirection.z))return;
    worldDirection.y=0;
    if(worldDirection.LengthSquared()<=1e-8f){RequestShake(power,duration);return;}
    const bool strongest=m_ShakeRemaining<=0 || std::clamp(power,0.f,.2f)>m_ShakePower;
    RequestShake(power,duration);
    if(strongest && m_ShakeRemaining>0){
        worldDirection.Normalize();
        m_ShakeDirection=worldDirection;
    }
}

void Camera::RequestComboImpact(int comboStage, const Enemy& target)
{
	if (comboStage < 2 || !target.IsAlive()) return;
	m_ComboImpactAge = 0.0f;
	m_ComboImpactPeak = comboStage == 2 ? 1.7f : 3.0f;
	m_ComboImpactTarget = &target;
}

void Camera::UpdateShake(float dt)
{
    if(!std::isfinite(dt) || dt<0)return;
    m_RiposteBlend=std::clamp(m_RiposteBlend+(m_RiposteActive?1.f:-1.f)*dt/
        std::clamp(GameTuning::Camera().RiposteCameraBlendSec,.05f,1.f),0.f,1.f);
    if(m_ShakeRemaining <= 0) { m_ShakeOffset = Vector3::Zero; return; }
    // Sample the impact frame at phase zero, including pulses shorter than a frame.
    const float t = m_ShakeDuration - m_ShakeRemaining;
    const float envelope = m_ShakeRemaining / m_ShakeDuration;
    m_ShakeRemaining = (std::max)(0.0f, m_ShakeRemaining - dt);
    const Vector3 direction=m_ShakeDirection.LengthSquared()>1e-8f?m_ShakeDirection:GetRightXZ();
    m_ShakeOffset = (direction * std::cos(t * 105.0f) +
        Vector3::UnitY * (0.45f * std::sin(t * 137.0f))) * m_ShakePower * envelope * envelope;
    if (m_DodgeHeightLocked) m_ShakeOffset.y = 0.0f;
    // The rendered eye must keep its clearance even while the combat pose is
    // frozen in hit stop and only the shake continues to update.
    auto* game = Game::GetInstance();
    const auto& tuning = GameTuning::Camera();
	const bool fadeWalls = tuning.WallFadeEnabled >= .5f &&
		CameraVisibility::Safe(tuning.WallOpacity, 1.0f, .05f, 1.0f) < .999f;
	if (game && (tuning.CollisionEnabled >= .5f || fadeWalls))
    {
        Vector3 eye = m_Position + m_ShakeOffset;
        const float radius = CollisionClearance(tuning);
        const bool passThrough = tuning.CollisionEnabled < .5f || CameraVisibility::UseWallPassThrough(
            tuning.CollisionEnabled, tuning.WallPassThroughEnabled, tuning.WallFadeEnabled, tuning.WallOpacity);
        for (const auto* ground : game->GetObjects<FieldGround>())
            eye = ground->ClipCameraPosition(m_Position, eye, radius, passThrough);
        m_ShakeOffset = eye - m_Position;
    }
}

void Camera::SetRiposteTarget(const Enemy* target)
{
    if(target)m_RipostePosition=target->GetPosition();
    m_RiposteActive=target!=nullptr;
}
