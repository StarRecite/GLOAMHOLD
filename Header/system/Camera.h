#pragma once

#include <SimpleMath.h>
#include <algorithm>

class Enemy;
namespace CameraVisibility { class ViewFrustum; }

// TPS用カメラ。
// マウス入力からカメラの向きと位置を作り、プレイヤーはこのカメラ方向だけを参照する。
// こうしておくと、プレイヤー側がWin32やマウス処理の詳細に依存しない。
class Camera
{
#if defined(_DEBUG)
	friend struct TorchBillboardReview;
	friend struct TorchShadowReview;
    friend struct GameplayContactReview;
    friend struct BloodImpactReview;
    friend struct BodyBloodReview;
    friend struct GripClearReview;
    friend struct WeaponSlowReview;
    friend struct SwordVisibilityReview;
    friend struct MovementTurningReview;
    friend struct StickyUIStaminaReview;
    friend struct FeedbackSprintReview;
    friend struct PlayerFillReview;
    friend struct CameraDirectionalImpactReview;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
private:
	bool m_TitlePoseActive = false;
	// 実際にカメラを置く位置。
	DirectX::SimpleMath::Vector3 m_Position = DirectX::SimpleMath::Vector3::Zero;

	// カメラが追いかける目標位置。基本的にはプレイヤー位置を入れる。
	DirectX::SimpleMath::Vector3 m_Target = DirectX::SimpleMath::Vector3::Zero;

	// 実際に注視する中心点。追従補間を入れてもYaw/Pitchとは独立して扱う。
	DirectX::SimpleMath::Vector3 m_FocusTarget = DirectX::SimpleMath::Vector3::Zero;
	// View Matrixが実際に見る点。Player基準のCamera Positionとは分離し、LockPointへ追従する。
	DirectX::SimpleMath::Vector3 m_ViewFocus = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_DesiredViewFocus = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_DesiredPosition = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_LockOnPoint = DirectX::SimpleMath::Vector3::Zero;

	// Rendererへ渡すビュー行列。
	DirectX::SimpleMath::Matrix m_ViewMatrix{};

	// Rendererへ渡す射影行列。敵の頭上HPバーなど、3D座標を2D画面位置へ変換する時にも使う。
	DirectX::SimpleMath::Matrix m_ProjectionMatrix{};

	float m_ShakeRemaining = 0.0f, m_ShakeDuration = 0.0f, m_ShakePower = 0.0f;
    DirectX::SimpleMath::Vector3 m_ShakeOffset = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_ShakeDirection = DirectX::SimpleMath::Vector3::Zero;
	float m_ComboImpactAge = 0.0f;
	float m_ComboImpactPeak = 0.0f;
	float m_ComboFovReduction = 0.0f;
	const Enemy* m_ComboImpactTarget = nullptr;
    DirectX::SimpleMath::Vector3 m_RipostePosition = DirectX::SimpleMath::Vector3::Zero;
    float m_RiposteBlend = 0.0f;
    bool m_RiposteActive = false;
    float m_Yaw = DirectX::XM_PI;       // 左右角度。カメラ基準移動のForward/Rightを作るために使う。
	float m_Pitch = 0.0f;               // 上下角度。水平を0度として、範囲を調整値で制限する。
	float m_Distance = 13.0f;           // 目標位置からカメラ距離。
	float m_CollisionDistance = 13.0f;  // 壁で縮んだ実Camera距離。復帰時だけ滑らかに戻す。
	float m_PresentationApproach = 0.0f; // Clear trial only; never written to shared camera tuning.
	float m_TargetHeight = 4.4f;        // 足元ではなく頭付近を見るための高さ補正。
	bool m_DodgeHeightLocked = false;
	float m_DodgeCameraY = 0.0f, m_DodgeFocusY = 0.0f, m_DodgeAnchorY = 0.0f;
	bool m_LockOnEnabled = false;
	DirectX::SimpleMath::Vector3 m_LockOnTarget = DirectX::SimpleMath::Vector3::Zero;
	float m_LockOnFocusBlend = 0.0f;
	// 手動で上下を動かした直後は自動Pitch補正を待つ。
	float m_LockOnManualReturnDelayRemainingSec = 0.0f;
	// ロック開始時の補間と、ロック中の敵方向の変化を別々に扱う。
	float m_LockOnRawTargetYaw = DirectX::XM_PI;
	bool m_HasLockOnBearing = false;
	float m_LockOnTargetYaw = DirectX::XM_PI;
	float m_LockOnYawDifference = 0.0f;
	float m_LockOnYawVelocity = 0.0f;
	float m_LockOnBasePitch = 0.0f;
	float m_LockOnTargetPitch = 0.0f;
	float m_LockOnPitchDifference = 0.0f;
	float m_LockOnPitchVelocity = 0.0f;
	float m_LockOnTargetDistance = 0.0f;

	DirectX::SimpleMath::Vector3 GetViewDirection() const;
	float GetVerticalFov() const;

public:
	// 初期角度、距離、追従高さを設定する。
	void Init();
	void ResetForTarget(DirectX::SimpleMath::Vector3 target, float yawRadians);
    void RequestShake(float power, float duration);
    void RequestDirectionalShake(float power, float duration,
        DirectX::SimpleMath::Vector3 worldDirection);
    void UpdateShake(float deltaTime);
	void RequestComboImpact(int comboStage, const Enemy& target);
    void SetRiposteTarget(const Enemy* target);

	// マウス入力からカメラ位置を更新する。
	void Update(bool initializeOnly = false);

	// Rendererへビュー行列と射影行列を渡す。
	void SetCamera(int mode = 0);
	// Title-only authored camera; does not read gameplay input or collision.
	void SetTitlePose(DirectX::SimpleMath::Vector3 eye,
		DirectX::SimpleMath::Vector3 focus, float fovDegrees);

	// 現状は所有リソースがないが、将来カメラ用リソースを持つ時の終了口。
	void Uninit();

	// 追従対象の位置を設定する。Game側からPlayerの位置が渡される。
	void SetTarget(DirectX::SimpleMath::Vector3 target);
	void SetPresentationApproach(float distance) { m_PresentationApproach = std::clamp(distance,0.0f,2.0f); }
	// 回避開始直前の高さを保持する。XZ追従と水平操作は継続する。
	void SetDodgeHeightLock(bool enabled);

	// PlayerのEキーロック状態を受け取り、Yawと注視点を敵へゆっくり戻す。
	void SetLockOnTarget(bool enabled, DirectX::SimpleMath::Vector3 target);
#if defined(_DEBUG)
	// Stageの再現テスト専用。通常プレイやReleaseからは呼ばない。
	void SetDebugAngles(float yawRadians, float pitchRadians);
#endif
	bool IsLockOnEnabled() const;
	float GetLockOnFocusBlend() const;
	float GetLockOnManualReturnDelayRemainingSec() const;
	float GetLockOnRawTargetYaw() const;
	float GetLockOnTargetYaw() const;
	float GetLockOnYawDifference() const;
	float GetLockOnYawVelocity() const;
	float GetLockOnTargetPitch() const;
	float GetLockOnPitchDifference() const;
	float GetLockOnPitchVelocity() const;
	float GetLockOnTargetDistance() const;
	DirectX::SimpleMath::Vector3 GetLockOnPoint() const;
	DirectX::SimpleMath::Vector3 GetDesiredPosition() const;
	DirectX::SimpleMath::Vector3 GetViewFocus() const;
	DirectX::SimpleMath::Vector3 GetDesiredViewFocus() const;

	// カメラの現在位置を返す。Debug表示でTPS構図を確認するために使う。
	DirectX::SimpleMath::Vector3 GetPosition() const;
	DirectX::SimpleMath::Vector3 GetRenderPosition() const;
	bool IsRiposteCameraActive() const { return m_RiposteBlend > .01f; }
	CameraVisibility::ViewFrustum GetVisibilityFrustum() const;

	// カメラが追いかけているプレイヤー基準位置を返す。
	DirectX::SimpleMath::Vector3 GetTarget() const;

	// 左右角度を返す。プレイヤーはこの値だけ追従し、上下角度には追従しない。
	float GetYaw() const;

	// 上下角度を返す。デバッグ表示で確認するために使う。
	float GetPitch() const;

	// カメラの前方向をXZ平面に落として返す。W/S移動に使う。
	DirectX::SimpleMath::Vector3 GetForwardXZ() const;

	// カメラの右方向をXZ平面に落として返す。A/D移動に使う。
	DirectX::SimpleMath::Vector3 GetRightXZ() const;

	// 現在のカメラ距離を返す。Debug表示で調整値の反映を確認する。
	float GetDistance() const;
	float GetCollisionDistance() const;

	// 現在の注視高さを返す。Debug表示で調整値の反映を確認する。
	float GetTargetHeight() const;

	// HUDで敵の頭上などを画面座標へ変換するため、現在のビュー行列を返す。
	const DirectX::SimpleMath::Matrix& GetViewMatrix() const;

	// HUDで敵の頭上などを画面座標へ変換するため、現在の射影行列を返す。
	const DirectX::SimpleMath::Matrix& GetProjectionMatrix() const;
};
