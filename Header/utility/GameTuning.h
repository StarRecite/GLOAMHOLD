#pragma once
#include "BloodSimulation.h"
#include "AnimationTransition.h"

#include <DirectXMath.h>
#include <SimpleMath.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <vector>
#include <string>

// Playerの調整値。
// 実行中に頻繁に触りたい値をここへ集め、プレイヤー処理とデバッグツールの依存先を1つにする。
struct PlayerTuning
{
	// WASD移動の1フレームあたりの速度。
	float MoveSpeed = 0.45f;

	// 歩きの最高速度。単位は1秒あたりの移動量。
	float WalkSpeed = 6.0f;

	// 走りの最高速度。Shiftを押している時に使う。
	float RunSpeed = 14.0f;

	// Legacy acceleration/inertia values below remain serializable for old INIs.
	// Ordinary movement now follows input immediately; they do not affect its velocity.
	// 歩き始めに速度を増やす強さ。大きいほど素早く歩き速度へ到達する。
	float WalkAcceleration = 36.0f;

	// 走り始めに速度を増やす強さ。大きいほど素早く走り速度へ到達する。
	float RunAcceleration = 54.0f;

	// 歩き入力を離した時に速度を落とす強さ。急停止しすぎない範囲で調整する。
	float WalkDeceleration = 42.0f;

	// 走り入力を離した時に速度を落とす強さ。慣性を少し残して止めるために使う。
	float RunDeceleration = 48.0f;

	// Start直後はすぐ反応し、高速域へ近づくほど穏やかに速度を乗せるための倍率。
	float StartInitialAccelerationScale = 1.10f;
	float StartHighSpeedAccelerationScale = 0.32f;

	// Stop開始直後は慣性を見せ、停止直前は足滑りを残さないための減速度倍率。
	float StopHighSpeedDecelerationScale = 0.50f;
	float StopLowSpeedDecelerationScale = 1.35f;

	// 実速度に応じたWalk / Runアニメーション切替のヒステリシス。
	// Run入力を離しても高速度中はRunを保ち、減速してからWalkへ戻す。
	float RunAnimationEnterSpeedRatio = 0.55f;
	float RunAnimationExitSpeedRatio = 0.50f;

	// この速度未満を完全停止として丸める。微小な滑りやIdleへの遷移遅れを調整する。
	float StopSpeedThreshold = 0.01f;

	// Player接地判定Ray。GroundFollowSpeedが0なら従来どおり即座に地面へ合わせる。
	float GroundRayStartHeight = 3.0f;
	float GroundRayLength = 10.0f;
	float GroundFollowSpeed = 0.0f;

	// カメラYawへ追従する速さ。小さいほどゆっくり向きを変える。
	float TurnSpeed = 0.10f;

	// 待機中の旋回速度。止まっている時は向きだけ素早く合わせられるようにする。
	float TurnSpeedIdle = 8.0f;

	// 歩き中の旋回速度。移動中の方向転換が急に見えないよう調整する。
	float TurnSpeedWalk = 6.0f;

	// 走り中の旋回速度。速度が高いほど大回りに見せるため、歩きより少し低めにする。
	float TurnSpeedRun = 4.0f;

	// 入力方向から実際の進行方向へ追従する指数応答率 [1/s]。体の旋回とは独立。
	float MoveDirectionFollowRate = 20.0f;
	// 通常移動中に体が目標方向へ向き直る速さ [rad/s]。
	float MoveFacingTurnSpeed = 12.0f;
	// 旧設定の保存互換用。攻撃の向きは振り始めに一度だけ確定する。
	float AttackFacingTurnSpeed = 18.0f;

	// 移動方向が入力方向へ切り替わる慣性の倍率。1で現在の操作感、大きいほど大回り。
	// 停止時の減速や体の向きの旋回速度とは別に調整する。
	float DirectionChangeInertia = 1.0f;

	// 入力ありの方向転換中に落ちる移動速度の倍率。0で減速を抑える、1で現在の減速。
	// 入力を離した時の通常停止には適用しない。
	float DirectionChangeDecelerationScale = 1.0f;

	// Run中の通常カーブで、入力方向へVelocityを寄せる強さ。1.0で従来、上げるほど90度カーブが小回りになる。
	float RunCurveTurnResponsiveness = 1.45f;

	// Run中、本当にほぼ真逆へ入力した時だけ薄い反転補正へ入る。
	float ReverseTurnEnterAngleDeg = 150.0f;

	// 反転開始後、Velocity方向が入力へ十分近づいた時の解除角度。
	// Enterより小さくしてThreshold付近のON/OFFを防ぐ。
	float ReverseTurnExitAngleDeg = 25.0f;

	// Run減速度へ掛ける弱い倍率。0ならReverse Turn補正を完全に無効化してA/B比較できる。
	float ReverseTurnDecelerationScale = 0.30f;

	// 弧を描いて向きを変えている間も維持する最低速度。完全停止へ近づけない。
	float ReverseTurnReleaseSpeedRatio = 0.78f;

	// Reverse Turn中だけ、Run旋回速度へ掛ける倍率。VelocityとFacingの両方へ同じ値を使う。
	float ReverseTurnSpeedScale = 2.65f;

	// Characterモデルの表示スケール。
	float ModelScale = 3.2f;

	float AnimatedModelScale = 0.032f;

	// 0=Original、1=旧Temporary、2=専用骨格/アニメーションのHunter Motion v02。
	float UseTemporaryPlayerModel = 0.0f;
    // Model 0 only. Separate FBX candidates; 0 restores the original animation paths.
    float UseMainMotionSet = 0.0f;
    // Animation FBXs only: 0=current, 1=verified original 10/10 source files.
    float AnimationSourceMode = 0.0f;
    // Optional fixed-angle stationary lock-on turns; restart loads their separate FBXs.
    float UseMainTurnMotions = 0.0f;

	// Visual toggle only: keep attack collision and the armed holding pose active.
	float ShowSwordModel = 1.0f;

	// 0なら表示確認用の静的モデル、1ならボーンアニメーション用モデルを描画する。
	// アニメーション側を調整中でも、プレイヤーが画面から消えないよう切り替え口を用意する。
	float UseAnimatedModel = 1.0f;

	// CPUスキニングで使うボーン行列の掛け順。
	// 0～5は掛け順違い、6～11は最後に転置した候補。体が崩れた時にDebug中に切り替えて探す。
	float SkinningMatrixMode = 0.0f;

	// Spaceジャンプ離陸時の上方向速度（秒単位）。
	float JumpPower = 12.0f;

	// ジャンプ中の重力加速度（秒単位）。
	float Gravity = 28.0f;

	// FBXモデルの読み込み軸を立たせるためのピッチ補正角度。
	float ModelPitchOffsetDeg = 90.0f;

	// FBXモデルが逆向きに出る場合に合わせるためのヨー補正角度。
	float ModelYawOffsetDeg = -135.0f;

	// FBXモデルの横倒れ補正用ロール角度。
	float ModelRollOffsetDeg = 0.0f;

	float AnimatedModelPitchOffsetDeg = 0.0f;
	float AnimatedModelYawOffsetDeg = 180.0f;
	float AnimatedModelRollOffsetDeg = 0.0f;

	// E/R3を押した瞬間だけロック対象を探す開始距離と、成立後の解除距離。
	// 維持距離を広くして、境界付近や敵を追い越した時の不要な解除を防ぐ。
	float TargetAcquireDistance = 22.0f;
	float TargetBreakDistance = 36.0f;
	// 距離がほぼ同じ候補だけ、Camera正面に近いEnemyを優先するための補助値。
	float TargetAcquireAngleDeg = 50.0f;
	// ロック中にPlayerが敵へ向き直る速さ。
	float TargetFacingSpeed = 12.0f;

	// 新規ロック候補として許容するPlayerとEnemyの高さ差。
	float LockOnMaxHeightDifference = 8.0f;
	// 新規取得・維持時のLOSをPlayer胸元から調べる高さ。
	float LockOnRayOriginHeight = 2.8f;

	// ロック対象が壁へ隠れた時、内部参照だけを保持する猶予時間。
	float LockOnOcclusionGraceTime = 1.0f;

	// PlayerからLockOn判定Rayを飛ばすEnemy側の高さ。
	float LockOnRayTargetHeight = 3.2f;

	// ロック対象の頭上HPを表示できる最大距離。
	float EnemyHPDisplayDistance = 36.0f;
	// 一度表示されたHPバーを距離境界で点滅させないための非表示距離。
	float EnemyHPHideDistance = 38.0f;
	float EnemyHPBarHeight = 5.5f;
	float EnemyHPBarScale = 1.0f;
};

// 攻撃FBXのActive区間内で動かす簡易武器カプセル軌道。
struct AttackHitboxTuning
{
	float WindowStart = 0.12f;
	float WindowEnd = 0.90f;
	float Reach = 4.4f;
	float Radius = 0.55f;
	float ArcStartDeg = -18.0f;
	float ArcEndDeg = 18.0f;
	float HeightStart = 5.2f;
	float HeightEnd = 1.5f;
	float RootForward = 0.75f;
	float RootHeight = 2.7f;
};

// Enemyが状況に応じて選ぶ1種類分の攻撃設定。
// 5種類すべてを同じ形式にすることで、距離・時間・判定・後隙をImGuiから比較調整できる。
struct EnemyAttackTuning
{
	float Enabled = 1.0f;
	float BaseWeight = 1.0f;
	float MinStartDistance = 0.0f;
	float MaxStartDistance = 4.0f;
	float WindupSec = 0.55f;
	float ActiveSec = 0.20f;
	float RecoverySec = 0.80f;
	float Damage = 10.0f;
	float Range = 3.2f;
	float LungeDistance = 0.75f;
	float AngleDeg = 55.0f;
	float HitWindowStart = 0.35f;
	float HitWindowEnd = 0.72f;
	float DirectionLockRate = 0.65f;
	float CooldownSec = 1.80f;
};

// HP、スタミナ、攻撃、回避の調整値。
// アニメーションが入る前でも、消費量や受付時間を実行中に詰められるように分けておく。
struct AttackResponseTuning
{
    float StartupRate = 1.0f, SwingRate = 1.0f, RecoveryRate = 1.0f;
    float InputBufferSec = 0.133f;
    float ComboRecoveryOpen = 0.75f, DodgeRecoveryOpen = 0.75f, MoveRecoveryOpen = 0.90f;
    float HitStopScale = 1.0f, CameraShakeScale = 1.0f;
    float ForwardAssist = 0.0f, TurnAssistDeg = 20.0f;
    float ComboBufferSec = 0.25f; // Combo retention only; dodge/counter capture stays separate.
	// Kept in saved tuning for compatibility. Gameplay now accepts the final
	// nonzero direction through the actual swing start, including charge hold.
	float DirectionSteerEndRate = 1.0f;
};
struct PlayerActionTuning
{
    AttackResponseTuning Response[4] {
        {1.0f,1.35f,1.0f,0.133f,0.75f,0.75f,0.90f,1.0f,1.0f,0.0f,20.0f},
        {1.0f,1.15f,1.0f,0.133f,0.80f,0.80f,0.90f,1.0f,1.0f,0.0f,20.0f},
        {1.0f,1.25f,1.0f,0.133f,0.85f,0.85f,0.90f,1.0f,1.0f,0.0f,20.0f},
        {1.0f,1.25f,1.0f,0.133f,0.85f,0.85f,0.90f,1.0f,1.0f,0.0f,20.0f}
    }; // Attack1, Attack2, Attack3, full charge
    float IdleAttackBlendSec = 0.06f, WalkAttackBlendSec = 0.07f, RunAttackBlendSec = 0.08f;
    float AttackIdleBlendSec = 0.12f, AttackDodgeBlendSec = 0.06f;
	// Playerの最大HP。HUD表示と被ダメージ判定で共通利用する。
	float MaxHp = 100.0f;

	// スタミナゲージの最大値。
	float MaxStamina = 100.0f;

	// 右クリックの通常攻撃で消費するスタミナ。
	float AttackStaminaCost = 22.0f;

	// マウスホイール回避で消費するスタミナ。
	float DodgeStaminaCost = 30.0f;

	// 回避で一度に移動する距離。
	float DodgeDistance = 6.3f;

	// スタミナを消費してから回復が始まるまでの待ち時間。
	float StaminaRegenDelaySec = 1.1f;

	// 空のスタミナが最大まで戻るまでの時間。
	float StaminaRegenFullSec = 1.35f;

	// Attack1で武器を振り上げる時間。
	float AttackAnticipationSec = 0.20f;

	// Attack1を振り上げた姿勢で止め、攻撃前の重さを作る時間。
	float Attack1HoldSec = 0.50f;

	// Enemy Attackと同じく、完全停止せずPhase Aを連続低速再生するAttack1のStartup時間。
	// 上の2値は旧設定ファイルの読み込み互換用として残し、新しいAttack1はこの値を使用する。
	float Attack1WindupSec = 0.55f;

	// Attack1RaiseSecは短押しでも必ず見せる予備動作。
	// Attack1ChargeSecは右クリックを押し始めてから最大溜め・自動Swingまでの総時間。
	float Attack1RaiseSec = 0.28f;
	float Attack1ChargeSec = 1.60f;
	// この総押下時間までは通常攻撃として扱い、それ以降を途中溜めとして補間する。
	float Attack1ChargeThresholdSec = 0.22f;

	// Full Charge時のリスク・リターン。通常攻撃値からこの倍率まで溜め率で補間する。
	float ChargedAttackStaminaCost = 32.0f;
	float ChargedDamageMultiplier = 1.30f;
	float ChargedKnockbackMultiplier = 1.15f;
	float ChargedHitStopMultiplier = 2.125f;
	float ChargedMoveMultiplier = 1.10f;

	// 最大溜め成立をPlayer胸元から一度だけ知らせる短いオレンジEffect。
	float FullChargeEffectDurationSec = 0.25f;
	float FullChargeEffectDelaySec = 0.0f;
	float FullChargeEffectScale = 100.0f;

	// 最大溜め到達フレームでも完全静止しないよう、Phase A終端付近を滑らかに微動させる。
	float Attack1FullChargeLoopRangeNormalized = 0.012f;
	float Attack1FullChargeLoopHz = 0.80f;

	// 攻撃が出ている時間。後で当たり判定を有効にする時間に使う。
	float AttackActiveSec = 0.22f;

	// 攻撃1回で敵に与えるダメージ。
	float AttackDamage = 25.0f;

	// 攻撃中に前へ踏み込む距離。アニメーション追加後はモーションの前進量に合わせて調整する。
	float AttackMoveDistance = 1.2f;

	// プレイヤー前方のどこまで攻撃が届くか。
	float AttackRange = 5.0f;

	// 攻撃判定の横幅。大きいほど多少横にずれた敵にも当たる。
	float AttackRadius = 2.0f;
	// Shared attack contact allowances. The side bonus applies to regular enemies
	// and the boss; the forward bonus also applies to the player's sword.
	float EnemyAttackLateralBonus = 0.30f;
	float SharedAttackForwardBonus = 0.35f;

	// 攻撃後の硬直時間。連打しすぎを防ぎ、重さを出すための値。
	float AttackRecoverySec = 0.32f;

	// 2段目攻撃のため時間。1段目より少し短くしてテンポを作る。
	float Attack2AnticipationSec = 0.14f;

	// 2段目攻撃が出ている時間。
	float Attack2ActiveSec = 0.12f;

	// 2段目攻撃後の硬直時間。
	float Attack2RecoverySec = 0.34f;

	// 3段目攻撃のため時間。最後の一撃として少し重くする。
	float Attack3AnticipationSec = 0.20f;

	// 3段目攻撃が出ている時間。
	float Attack3ActiveSec = 0.16f;

	// 3段目攻撃後の硬直時間。
	float Attack3RecoverySec = 0.48f;

	// 各攻撃の武器軌道。Windowは各Active区間内の0～1。
	AttackHitboxTuning Attack1Hitbox{};
	// Attack1だけ武器FBXの左右方向に合わせ、Arcの進行方向を反転する。時間・高さ・判定窓は変えない。
	float Attack1ReverseArcDirection = 1.0f;
	AttackHitboxTuning Attack2Hitbox{ 0.08f, 0.90f, 4.25f, 0.58f, -78.0f, 72.0f, 3.1f, 2.8f, 0.70f, 2.65f };
	AttackHitboxTuning Attack3Hitbox{ 0.06f, 0.94f, 4.65f, 0.62f, 78.0f, -82.0f, 3.8f, 1.9f, 0.78f, 2.75f };
	float EnemyHitSphereRadius = 1.35f;
	float EnemyHitSphereHeight = 2.6f;

	// 次段攻撃を受け付け始める正規化時間。0.0～1.0で攻撃全体のどこから受け付けるかを表す。
	float ComboInputStartRate = 0.45f;

	// 次段攻撃を受け付け終える正規化時間。遅すぎる入力を切るための値。
	float ComboInputEndRate = 0.92f;

	// 旧設定ファイルとの互換用。実行時刻はResponseのComboRecoveryOpenで調整する。
	float Combo1TransitionRate = 1.0f;

	// Attack2は独立した受付範囲と接続点を持つ。
	float Combo2InputStartRate = 0.42f;
	float Combo2InputEndRate = 0.90f;
	float Combo2TransitionRate = 1.0f;

	// 段ごとの踏み込み距離。AttackMoveDistanceはAttack1として互換性を保つ。
	float Attack2MoveDistance = 1.0f;
	float Attack3MoveDistance = 1.35f;

	// 回避全体の時間。今は移動自体は即時だが、硬直と無敵の基準時間にする。
	float DodgeDurationSec = 0.35f;

	// 回避中の無敵開始時間。
	float DodgeInvincibleStartSec = 0.02f;

	// 回避中の無敵終了時間。
	float DodgeInvincibleEndSec = 0.22f;

	// 回避後の硬直時間。回避連打を防ぎ、スタミナ管理を意味のあるものにする。
	float DodgeRecoverySec = 0.22f;

	// 攻撃命中時にゲーム更新を止める基準時間。
	float HitStopSec = 0.04f;
	float HitSEVolume = 1.0f;

	// Attack afterimages are used only by the player rendering pass.
	float AttackMotionBlurEnabled = 1.0f;
	float AttackMotionBlurSwordStrength = 0.35f;
	float AttackMotionBlurBodyStrength = 0.16f;
	float AttackMotionBlurDurationSec = 0.075f;
	float AttackPostEnabled = 1.0f;
	float AttackPostStrength = 0.22f;
	float AttackPostDurationSec = 0.18f;
	float HitPostEnabled = 1.0f;
	float HitPostStrength = 0.28f;
	float HitPostDurationSec = 0.12f;
	float RipostePostEnabled = 1.0f;
	float RipostePostStrength = 0.55f;
	float RipostePostDurationSec = 0.22f;
	float ParryPostEnabled = 1.0f;
	float ParryPostStrength = 0.38f;
	float ParryPostDurationSec = 0.24f;

	// カメラシェイクの強さ。0なら無効。
	float CameraShakePower = 0.025f;

	// カメラシェイクの継続時間。0なら無効。
	float CameraShakeSec = 0.10f;
	// Impact feedback is capped independently of the legacy attack duration.
	// Five frames at the provisional 60 Hz reference; 0 disables impact shake.
	float ImpactShakeMaxSec = 5.0f / 60.0f;

	// Successful parries have independent feedback; zero disables each effect.
	float ParryHitStopSec = 0.06f;
	float ParryCameraShakePower = 0.05f;
	float ParryCameraShakeSec = 0.10f;

	// 現在のEnemy全体で共通利用する最大HPと被弾リアクション。
	float EnemyMaxHp = 100.0f;
	float EnemyHitReactionSec = 0.28f;
	float EnemyHitKnockbackDistance = 0.65f;
	float EnemyHitLeanDeg = 13.0f;
	float EnemyHitEffectSec = 0.18f;
	float EnemyHitEffectDelaySec = 0.0f;
	float EnemyHitEffectSizePx = 46.0f;

	// Enemyの近距離攻撃とPlayer被弾リアクション。
	float EnemyAttackDamage = 10.0f;
	float EnemyAttackRange = 3.2f;
	float EnemyAttackIntervalSec = 1.8f;
	float EnemyDetectRange = 24.0f;
	float EnemyVisionDistance = 24.0f;
	// 一度発見したPlayerを完全に忘れる距離。新規発見距離より長くして境界での点滅を防ぐ。
	float EnemyForgetPlayerDistance = 36.0f;
	float EnemyVisionAngleDeg = 100.0f;
	float EnemyEyeHeight = 3.2f;
	float EnemyVisionTargetHeight = 2.4f;
	float EnemyVisionRayStartForward = 0.25f;
	float EnemyLoseSightSec = 1.0f;
	float EnemyHearingRange = 14.0f;
	float EnemyEarHeight = 2.8f;
	float EnemyHearingOcclusionEnabled = 1.0f;
	float EnemyHearingResponseSec = 0.12f;
	float EnemyHearingMemorySec = 2.5f;
	float EnemyInvestigateStopDistance = 0.9f;

	// 足接地の正規化時刻。Walkは音声だけ、Runは同時にEnemyNoiseEventを発生させる。
	float WalkLeftFootNormalizedTime = 0.12f;
	float WalkRightFootNormalizedTime = 0.62f;
	float RunLeftFootNormalizedTime = 0.08f;
	float RunRightFootNormalizedTime = 0.58f;
	float WalkFootstepVolume = 0.32f;
	float RunFootstepVolume = 0.46f;
	float FootstepPitchMin = 0.95f;
	float FootstepPitchMax = 1.06f;
	float RunNoiseRadius = 12.0f;
	float DodgeNoiseRadius = 17.0f;
	float AttackNoiseRadius = 21.0f;
	float NoiseIntensity = 1.0f;
	float DodgeNoiseNormalizedTime = 0.30f;
	float EnemyMoveSpeed = 5.5f;
	float EnemyWalkSpeed = 5.5f;
	float EnemyAcceleration = 18.0f;
	float EnemyDeceleration = 24.0f;
	float EnemyTurnSpeed = 5.0f;
	float EnemyStopDistance = 2.8f;
	float EnemyCombatPreferredDistance = 3.6f;
	float EnemyCombatRetreatDistance = 2.1f;
	float EnemyCombatOrbitSpeed = 2.5f;
	float EnemyCombatRetreatSpeed = 2.4f;
	float EnemyCombatObserveSec = 0.45f;
	float EnemyCombatOrbitSec = 0.75f;
	float EnemyCombatPostAttackSec = 0.42f;
	float EnemyCombatOrbitChance = 0.55f;
	float EnemyCombatOrbitWeight = 1.25f;
	float EnemyCombatRetreatExtraDistance = 0.5f;
	// 0 disables coordination; otherwise counts enemies in windup or active attack.
	float EnemyMaxConcurrentAttackIntents = 1.0f;
	float EnemyAlertSec = 0.30f;
	float EnemyAnimationBlendSec = 0.12f;
	float EnemyMoveAnimationReferenceSpeed = 5.5f;
	float EnemyGroundOffset = 0.0f;
	float EnemyGroundRayStartHeight = 3.0f;
	float EnemyGroundRayLength = 8.0f;
	float EnemyGroundSnapDistance = 1.5f;
	float EnemyGroundFollowSpeed = 14.0f;
	float EnemyMaxGroundCorrection = 0.50f;
	float EnemyMaxGroundSlopeDeg = 50.0f;
	float EnemyAttackWindupSec = 0.55f;
	float EnemyAttackActiveSec = 0.20f;
	float EnemyAttackHitRate = 0.42f;
	float EnemyAttackHitWindowStart = 0.35f;
	float EnemyAttackHitWindowEnd = 0.72f;
	float EnemyAttackDirectionLockRate = 0.65f;
	// 1: the lunge and hit cone follow visible yaw; 0: legacy target direction.
	float EnemyAttackVisualDirectionAlignment = 1.0f;
	float EnemyAttackRecoverySec = 0.80f;
	float EnemyAttackLungeDistance = 0.75f;
	float EnemyAttackAngleDeg = 55.0f;

	// 0で従来の単一攻撃、1で距離・横移動・Playerの攻撃状態に応じた5種類選択。
	float EnemyAttackVariationEnabled = 1.0f;
	// 同じ攻撃を連続で選びにくくする倍率。0なら直前と同じ攻撃を候補からほぼ外す。
	float EnemyAttackRepeatPenalty = 0.18f;
	// 0なら最高Scoreを確定選択、1ならScore比率の重み付き抽選を毎回行う。
	float EnemyAttackRandomness = 0.35f;
	// SweepがPlayerの横移動へ反応し始める基準速度。
	float EnemyAttackLateralSpeedReference = 3.0f;
	// Gap Closerの距離Bonusが強くなる基準距離。
	float EnemyAttackFarDistanceReference = 3.8f;
	// Playerが攻撃中の時にQuickへ加算するScore。
	float EnemyAttackCommittedBonus = 0.55f;

	// Standard / Quick / Delayed / Gap Closer / Sweep の順。
	std::array<EnemyAttackTuning, 5> EnemyAttacks
	{
		EnemyAttackTuning{ 1.0f, 1.00f, 0.0f, 4.1f, 0.55f, 0.20f, 0.82f, 10.0f, 3.2f, 0.75f, 55.0f, 0.35f, 0.72f, 0.65f, 1.75f },
		EnemyAttackTuning{ 1.0f, 0.78f, 0.0f, 2.8f, 0.30f, 0.16f, 0.66f, 8.0f, 2.8f, 0.40f, 45.0f, 0.28f, 0.66f, 0.78f, 1.35f },
		EnemyAttackTuning{ 1.0f, 0.72f, 1.0f, 4.3f, 1.00f, 0.22f, 1.05f, 12.0f, 3.5f, 0.85f, 60.0f, 0.38f, 0.72f, 0.42f, 2.05f },
		EnemyAttackTuning{ 1.0f, 1.15f, 3.0f, 8.5f, 0.48f, 0.28f, 1.00f, 11.0f, 3.3f, 4.00f, 48.0f, 0.28f, 0.76f, 0.82f, 2.15f },
		EnemyAttackTuning{ 1.0f, 0.90f, 0.7f, 4.1f, 0.76f, 0.28f, 0.98f, 10.0f, 3.55f, 0.45f, 112.0f, 0.28f, 0.78f, 0.50f, 1.95f }
	};
	float EnemyCollisionRadius = 1.0f;
	float EnemyDeathFallSec = 0.65f;
	float HitReactionDurationSec = 0.55f;
	float HitKnockbackDistance = 1.25f;
	float HitKnockbackDurationSec = 0.20f;
};

// 暗い雰囲気の画作りに関係するライト調整値。
// Rendererへ直接散らさずここに置くことで、デバッグツールからまとめて編集できる。
struct SceneLightTuning
{
	float OverallBrightness = 0.90f;
	// Neutral white local fill, independent of torch slots and their shadows.
	float PlayerFillEnabled = 1.0f;
	float PlayerFillIntensity = 0.28f;
	float PlayerFillRange = 6.0f;
	float PlayerFillHeight = 2.8f;
	DirectX::SimpleMath::Color PlayerFillColor = DirectX::SimpleMath::Color(1, 1, 1, 1);
	float PlayerFillCeiling = 0.85f;
	float PlayerFillWrap = 0.15f;
	// A faint cool lift on the enemy and sword during ordinary windup only.
	float EnemyWindupFillStrength = 0.35f;

	// 平行光源の向き。Apply時にNormalizeして使う。
	DirectX::SimpleMath::Vector4 Direction = DirectX::SimpleMath::Vector4(-0.45f, -1.0f, 0.55f, 0.0f);

	// 光が当たった部分の色と強さ。
	DirectX::SimpleMath::Color Diffuse = DirectX::SimpleMath::Color(1.10f, 0.88f, 0.68f, 1.0f);

	// 影側に残す環境光。暗さを保ちながら完全な黒つぶれを防ぐ。
	DirectX::SimpleMath::Color Ambient = DirectX::SimpleMath::Color(0.40f, 0.42f, 0.48f, 1.0f);

	// 画面クリア色。背景の黒さや雰囲気を調整する。
	DirectX::SimpleMath::Color ClearColor = DirectX::SimpleMath::Color(0.012f, 0.016f, 0.026f, 1.0f);
};

// Directional Light用リアルタイムシャドウの品質と投影範囲。
// 既存のSceneLightTuning::Directionを光源方向として共有し、見た目と影の向きがずれないようにする。
struct ShadowTuning
{
	float Enabled = 1.0f;
	// 0の間はPlayer / EnemyだけをCasterにする。Stageは影を受けるため、接地影は維持される。
	float StageCasterEnabled = 0.0f;
	float Strength = 0.68f;
	// Player周辺で最も強い松明を使い、既存Shadow Mapの方向を補正する。
	float PlayerShadowLengthScale = 1.0f;
	float TorchDirectionInfluence = 0.90f;
	float TorchLightShadowAmount = 0.72f;
	float ContactShadowStrength = 0.16f;
	float ContactShadowRadius = 0.90f;
	float DirectionSmoothSec = 0.28f;
	// 松明ごとの床投影影。既存Directional Shadow Mapへ追加し、近い松明を最大3本だけ評価する。
	float TorchCharacterShadowEnabled = 1.0f;
	float TorchCharacterShadowMaxLights = 3.0f;
	float TorchCharacterShadowOpacity = 0.40f;
	float TorchCharacterShadowStrengthMultiplier = 4.0f;
	float TorchCharacterShadowMaxOpacity = 0.65f;
	float TorchCharacterShadowMaxCombinedOpacity = 0.94f;
	// 旧・受け側の追加減光。保存互換のみ。現在は各松明の寄与だけを遮蔽する。
	float TorchCharacterShadowReceiverDarkening = 0.72f;
	float TorchCharacterShadowBorderFade = 0.12f;
	float TorchCharacterShadowDepthBias = 280.0f;
	float TorchCharacterShadowSlopeBias = 0.75f;
	float TorchCharacterShadowMinLength = 1.15f;
	float TorchCharacterShadowMaxLength = 4.60f;
	float TorchCharacterShadowWidth = 0.72f;
	float TorchCharacterShadowFadeStart = 0.70f;
	float TorchCharacterShadowDebugDraw = 0.0f;
	float MapSize = 2048.0f;
	float AreaSize = 104.0f;
	float ForwardOffset = 20.0f;
	float NearPlane = 0.5f;
	float FarPlane = 180.0f;
	float DepthBias = 1100.0f;
	float SlopeScaledDepthBias = 1.5f;
	float PcfEnabled = 1.0f;
	float PcfRadius = 1.0f;
};

struct DungeonTorchTuning
{
    // Applied to existing saved mount heights when placing the whole fixture.
    static constexpr float MountHeightLift = 0.40f;
    static constexpr float MountHeightScale = 2.0f;
    DirectX::SimpleMath::Vector3 MountOffset{0.0f, 2.65f, 0.0f};
    DirectX::SimpleMath::Vector3 MountRotationDeg{};
    DirectX::SimpleMath::Vector3 LightColor{1.0f, 0.58f, 0.24f};
    float LightIntensity = 4.0f;
    float LightRange = 18.0f;
};

// 松明炎の質点・バネ、Shader、Lightを同じ調整ファイルで共有する。
struct TorchTuning
{
    float TorchHeightOffset = 3.65f;
    float SpringCoefficient = 36.0f;
    float Damping = 6.8f;
    float UpwardForce = 5.5f;
    float NaturalNoiseStrength = 1.25f;
    float NoiseFrequency = 3.2f;
    float PlayerWindPower = 0.78f;
    float WalkWindMultiplier = 1.08f;
    float RunWindMultiplier = 1.30f;
    float DodgeWindMultiplier = 1.60f;
    float InfluenceRadius = 8.0f;
    float FlameWidth = 1.05f;
    float FlameHeight = 1.85f;
    float EmissiveIntensity = 1.85f;
    float BloomEnabled = 1.0f;
    float BloomThreshold = 1.25f;
    float BloomIntensity = 0.18f;
    float BlurRadius = 0.60f;
    float LightIntensity = 2.1f;
	float LightRadius = 15.00f;
    float FlickerStrength = 0.025f;
    float FlickerSpeed = 1.0f;
    float ParticleAmount = 8.0f; // 炎本体はSpring Mesh。0～12個の火の粉数として使う。
    float DebugDraw = 0.0f;
    float FluidEnabled = 0.0f; // 試験用。既定の本編は従来方式。
    float FluidResolution = 64.0f;
    float FluidHz = 30.0f;
    float FluidPressureIterations = 16.0f;
    float FluidDensitySource = 5.0f;
    float FluidTemperatureSource = 7.0f;
    float FluidBuoyancy = 1.8f;
    float FluidUpwardSpeed = 0.8f;
    float FluidVorticity = 0.6f;
    float FluidDensityDecay = 1.5f;
    float FluidTemperatureDecay = 2.0f;
    float FluidMix = 0.75f;
    float FluidResetSerial = 0.0f; // 保存対象外。ImGuiの初期化操作だけに使用。
};

// TPSカメラの操作感に関係する調整値。
struct CameraTuning
{
	// マウス入力全体に掛ける感度倍率。Yaw/Pitch速度を同時に少しだけ変えたい時に使う。
	float MouseSensitivity = 1.0f;

	// TPSカメラのプレイヤーからの距離。
	float Distance = 11.0f;

	// TPSカメラの注視高さ。足元ではなく上半身付近を見るために使う。
	float Height = 4.2f;

	// カメラ中心がプレイヤー位置へ追従する速さ。1.0なら遅れなしで追従する。
	float FollowSpeed = 1.0f;

	// Player位置へ追従する時定数。秒指定にして30/60FPSで同じ追従感にする。
	float PositionSmoothTimeSec = 0.10f;

	// マウスX 1ピクセルあたりのYaw変化量。
	float YawSpeed = 0.0045f;

	// マウスY 1ピクセルあたりのPitch変化量。
	float PitchSpeed = 0.0045f;

	// 右スティックX入力で1秒間にYawを動かす量。
	float StickYawSpeed = 2.8f;

	// 右スティックY入力で1秒間にPitchを動かす量。
	float StickPitchSpeed = 2.4f;

	// Pitchの下限角度。水平を0度として下方向を負の値にする。
	float MinPitchDeg = -35.0f;

	// Pitchの上限角度。水平を0度として上方向を正の値にする。
	float MaxPitchDeg = 35.0f;

	// 壁で縮んだCamera距離を障害物がなくなった後に戻す速度。
	float CollisionRecoverySpeed = 8.0f;
	// Camera Collision Rayの壁からの余白。実質的なカメラ半径として扱う。
	float CollisionRadius = 0.32f;
	float CollisionEnabled = 1.0f;
	float WallFadeEnabled = 1.0f;
	float WallPassThroughEnabled = 1.0f;
	float WallOpacity = 0.22f;
	float TorchFadeOpacity = 0.22f;
	float WallFadeInSec = 0.12f;
	float WallFadeOutSec = 0.25f;
	float WallFadeRadius = 0.80f;
	float WallFadeEnemyRange = 24.0f;
	float RiposteCameraDistance = 1.92f;
	float RiposteCameraOrbitDeg = 51.34f;
	float RiposteCameraEyeHeight = 3.5f;
	float RiposteCameraFocusHeight = 3.1f;
	float RiposteCameraBlendSec = 0.18f;

	// ロック中のCamera追従。Yaw誤差から目標角速度を作り、最大速度と加速度で急旋回を防ぐ。
	float LockOnCameraYawSpeed = 5.0f;
	float LockOnCameraMaxYawSpeed = 5.2f;
	float LockOnCameraYawAcceleration = 14.0f;
	// PlayerがEnemyを通過した時も、追従先Yawそのものをこの速度以下で動かす。
	float LockOnTargetYawSmoothingSpeed = 6.3f;
	// 角度誤差が小さい時の微振動を止め、誤差が大きい時だけ最大速度を使う。
	float LockOnYawDeadZoneDeg = 3.0f;
	float LockOnYawSlowThresholdDeg = 20.0f;
	float LockOnYawFastThresholdDeg = 45.0f;
	float LockOnYawSlowSpeedScale = 0.18f;
	float LockOnYawNormalSpeedScale = 0.55f;
	// 高低差がDeadZoneを超えた時だけ使う穏やかなPitch追従。
	float LockOnCameraPitchSpeed = 0.45f;
	float LockOnCameraPitchAcceleration = 1.8f;
	float LockOnPitchHeightDeadZone = 0.8f;
	float LockOnPitchHeightInfluence = 0.45f;
	// 至近距離では方向変化が大きいため、Yaw最大速度を抑えてCamera酔いを防ぐ。
	float LockOnCloseDistance = 5.0f;
	float LockOnCloseYawSpeedScale = 0.70f;
	// 手動で視点を動かした後、自動Yaw復帰を再開するまでの猶予。
	float LockOnManualReturnDelaySec = 0.30f;
	float LockOnFocusSpeed = 4.0f;
	float LockOnTargetHeight = 3.2f;
	// LockPointより少し下を注視し、Enemyを画面中央よりわずかに上へ置く。
	float LockOnTargetScreenYOffset = 0.40f;
	// 注視点の左右と上下を別の時定数で追従させ、Pitchだけを穏やかにする。
	float LockOnViewHorizontalSmoothTimeSec = 0.10f;
	float LockOnViewVerticalSmoothTimeSec = 0.22f;

	// ロック中、敵をプレイヤーより画面右側へ見せるためのカメラ横ずらし角度。
	float LockOnEnemyScreenRightDeg = 20.0f;

	// 注視点をPlayer(0.0)からEnemy(1.0)へ寄せる割合。中間に置いて両者を画面内へ残す。
	float LockOnFocusWeight = 0.72f;
};

// ゲームパッドの入力感度と走り判定。DualSense/XInputで同じ値を使う。
struct ControllerTuning
{
	float LeftStickDeadZone = 0.12f;
	float RightStickDeadZone = 0.12f;
	// Enter/Exitを分け、境界付近でWalk/Runが細かく往復しないようにする。
	float RunEnterThreshold = 0.72f;
	float RunExitThreshold = 0.62f;
	float InvertCameraY = 0.0f;
	float RumblePower = 0.28f;
	float RumbleFrames = 5.0f;
};

// SEとは独立して調整するBGM全体の音量。
struct AudioTuning
{
	float BgmVolume = 0.65f;
	float PlayerAttackSeVolume = 0.45f;
	float EnemyAttackSeVolume = 0.58f;
	float AttackSePitch = 1.0f;
	float DodgeSeVolume = 0.52f;
	float DodgeSePitch = 1.0f;
	// 入力時ではなく、回避FBXで地面を蹴り始める位置へ同期させる正規化時間。
	float DodgeSeNormalizedTime = 0.16f;
};

struct AnimationPhaseTuning
{
	float AEnd = 0.33f;
	float BEnd = 0.66f;
	float ASpeed = 1.0f;
	float BSpeed = 1.0f;
	float CSpeed = 1.0f;
};

// アニメーション速度の調整値。
// 各アクションの見た目の速さを、プレイヤー移動や攻撃判定の時間と合わせるために使う。
struct AnimationTuning
{
	float IdleSpeed = 1.0f;
    float UseLocomotionBlendSpace = 0.0f;
	// Walk / Runは実速度に合わせてMin〜Normal〜Maxの範囲で滑らかに変化させる。
	float WalkSpeedMin = 0.65f;
	float WalkSpeedNormal = 1.0f;
	float WalkSpeedMax = 1.25f;
	float RunSpeedMin = 0.70f;
	float RunSpeedNormal = 1.0f;
	float RunSpeedMax = 1.30f;
	float JumpSpeed = 1.0f;
	// Space入力直後からFBXを再生し、この時間だけ地上で予備動作してから上昇を始める。
	float JumpPrepareSec = 0.10f;
	float JumpLandingSec = 0.14f;
	float JumpBlendSec = 0.08f;
	// 既存値は右クリックで開始する溜め攻撃1へ引き続き使用する。
	float Attack1Speed = 1.0f;
	// 左クリックで開始する溜めなし攻撃1専用の見た目速度。
	float Attack1NoChargeSpeed = 1.0f;
	// Attack1の振り上げ後、低速で溜め始めるFBX正規化位置。
	float Attack1HoldStartNormalizedTime = 0.10f;

	// 低速溜めで進めてよいFBX位置の上限。Attack1Phase.AEnd以下で使用する。
	float Attack1HoldEndNormalizedTime = 0.28f;

	// 溜め区間だけに使う実再生倍率。0にはせず、わずかに姿勢を動かし続ける。
	float Attack1HoldPlaybackSpeed = 0.22f;

	// 振り下ろし区間の進み方。全体時間と終端姿勢は維持し、1より大きいほど初速を強くする。
	float Attack1ActivePlaybackSpeed = 1.15f;

	// Phase A内の振り上げ終端と、振り上げ／溜めそれぞれの進み方。
	// 速度は区間終端を変えないカーブ倍率なので、ゲーム側の攻撃発生時刻には影響しない。
	float Attack1RaiseEndNormalizedTime = 0.10f;
	float Attack1RaisePlaybackSpeed = 1.0f;
	float Attack1RaiseDecelStart = 0.70f;
	float Attack1RaiseDecelStrength = 0.06f;
	float Attack1ChargePlaybackSpeed = 1.0f;
	// Separate charge-only local-pose layer; no authored clip keys are changed.
	float ChargeDrawbackEnabled = 1.0f;
	float ChargeDrawbackStrength = 1.0f;
	float ChargeDrawbackCurve = 1.4f;
	float ChargeDrawbackReleaseSec = 0.06f;
	float Attack1FullBodyEnabled = 1.0f;
	float Attack1ChargeTwistDeg = 6.0f;
	float Attack1ReleaseTwistDeg = 5.0f;
	float Attack1TwistReleaseRate = 0.55f;
	float Attack1StepStartRate = 0.0f;
	float Attack1StepPlantRate = 0.60f;
	float Attack1StepLead = 1.45f;
	float Attack1StepLift = 0.28f;
	float Attack1HipShift = 0.80f;
	float Attack1PelvisHeight = 0.30f;
	float Attack1LeftSupportEnd = 0.28f;
	// 0 keeps the previous lower-body profile for A/B; arms/torso are unaffected.
	float Attack1LowerBodyRevision = 1.0f;
	float Attack2Speed = 1.0f;
	float Attack3Speed = 1.0f;
	float DodgeSpeed = 1.0f;
	float BlendSec = 0.15f;
	// 0=Legacy Vertex、1=Local Pose、2=velocity-aware Local、3=upper-body dead blend、4=incoming motion offset。
	float CrossFadeMethod = 1.0f;
    float TransitionBlendMethod[7]={-1,-1,AnimationTransition::IncomingMotionOffset,-1,-1,-1,-1};
    float TimelineMinimumRecoverySec=.08f;
    float TimelineSpliceBlendSec[3]={.06f,.06f,.06f}; // Used only by enabled Original attack recovery edits.
    int ResolveBlendMethod(std::string_view from,std::string_view to)const{
        const int category=AnimationTransition::Category(from,to);
        const float selected=category>=0?TransitionBlendMethod[category]:-1.f;
        const float value=selected>=0?selected:CrossFadeMethod;
        return static_cast<int>(std::clamp(value,0.0f,static_cast<float>(AnimationTransition::IncomingMotionOffset)));
    }
	float LocomotionBlendSec = 0.12f;
	float ActionEnterBlendSec = 0.08f;
	float ActionExitBlendSec = 0.12f;
	float DodgeEnterBlendSec = 0.06f;
	float DodgeExitBlendSec = 0.10f;
	float JumpExitBlendSec = 0.10f;
	// Legacy INI names. The incoming blend follows its destination attack.
	float Attack1To2BlendSec = 0.08f;
	float Attack2To3BlendSec = 0.08f;
    // Optional visual duration for Attack03 -> Attack02. Travel uses the legacy value.
    float Attack3To2VisualBlendSec = -1.f;
    float GetAttack3To2VisualBlendSec() const
    {return Attack3To2VisualBlendSec>=0.f?Attack3To2VisualBlendSec:Attack1To2BlendSec;}
	float Attack2StartNormalizedTime = 0.03f;
	float Attack3StartNormalizedTime = 0.02f;

	AnimationPhaseTuning IdlePhase{ 0.33f, 0.66f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning WalkPhase{ 0.33f, 0.66f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning RunPhase{ 0.33f, 0.66f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning JumpPhase{ 0.18f, 0.82f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning Attack1Phase{ 0.28f, 0.46f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning Attack2Phase{ 0.23f, 0.43f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning Attack3Phase{ 0.24f, 0.43f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning EnemyAttackPhase{ 0.28f, 0.52f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning EnemyHitPhase{ 0.22f, 0.68f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning EnemyDeathPhase{ 0.18f, 0.78f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning StepPhase{ 0.20f, 0.75f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning DodgePhase{ 0.18f, 0.68f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning HitPhase{ 0.25f, 0.65f, 1.0f, 1.0f, 1.0f };
	AnimationPhaseTuning DeathPhase{ 0.20f, 0.70f, 1.0f, 1.0f, 1.0f };
};

// 実行中調整値の管理クラス。
// ゲーム本体はここから値を読み、DebugTuningOverlayはここを書き換える。
struct BodyContactTuning
{
    float PlayerRadius = 1.35f;
    float EnemyRadius = 1.35f;
    float Height = 4.2f;
    float DebugDraw = 0;
};

struct SceneTransitionTuning
{
    float Enabled = 1.0f;
    float FadeOutSeconds = 0.25f;
    float FadeInSeconds = 0.30f;
};

enum class ModelPbrTarget { PlayerArmor, EnemyArmor, Sword, Count };

struct ModelPbrTuning
{
	float Enabled = 1.0f;
	float RoughnessOffset = 0.0f;
	float MetallicOffset = 0.0f;
	float AmbientFactor = 1.0f;
	bool operator==(const ModelPbrTuning&) const = default;
};

class GameTuning
{
public:
	// 全調整値を初期値に戻す。
	static void InitDefaults();

	// キーボードショートカットによる簡易調整を行う。
	static void UpdateFromKeyboard();

	// Player用の調整値を返す。
	static PlayerTuning& Player();
	static ModelPbrTuning& ModelPbr(ModelPbrTarget target);

	// HP、スタミナ、攻撃、回避用の調整値を返す。
	static PlayerActionTuning& Action();
    // Only enemy members are consumed; normal retains legacy Action keys.
    static PlayerActionTuning& Enemy(bool boss = false);

	// ライト用の調整値を返す。
	static SceneLightTuning& Light();

	// Directional LightのShadow Map用調整値を返す。
	static ShadowTuning& Shadow();
	static TorchTuning& Torch();
	static DungeonTorchTuning& DungeonTorch();
	static Blood::Tuning& BloodImpact();

	// カメラ用の調整値を返す。
	static CameraTuning& Camera();

	// DualSense/XInput共通の調整値を返す。
	static ControllerTuning& Controller();

	// Title / Exploration / Resultで共通利用するBGM調整値を返す。
	static AudioTuning& Audio();
	static SceneTransitionTuning& Transition();
	static BodyContactTuning& BodyContact();

	// アニメーション用の調整値を返す。
	static AnimationTuning& Animation();
    static const AnimationTransition::Trim* FindTransitionTrim(std::string_view from,std::string_view to);
    static bool SetTransitionTrim(std::string_view from,std::string_view to,AnimationTransition::Trim trim);
    static bool RemoveTransitionTrim(std::string_view from,std::string_view to);
    struct TransitionTrimEntry{
        std::string From,To;AnimationTransition::Trim Value;
        bool operator==(const TransitionTrimEntry&) const = default;
    };
    static const std::vector<TransitionTrimEntry>& GetTransitionTrims();
    static void RestoreTransitionTrims(const std::vector<TransitionTrimEntry>& values);

	// 調整値をファイルへ保存する。
	static bool SaveToFile();
    static bool SaveToFile(const std::filesystem::path& path);

	// 調整値をファイルから読み込む。ファイルがない場合はfalseを返し、値は壊さない。
	static bool LoadFromFile();
    static bool LoadFromFile(const std::filesystem::path& path);
    static bool SaveLocomotionBlendSpaceChoice();
    static bool SaveLocomotionBlendSpaceChoice(const std::filesystem::path& path);
    static bool ReloadLocomotionBlendSpaceChoice();
	static bool SaveModelPbr();
	static bool SaveModelPbr(const std::filesystem::path& path);
	static bool LoadModelPbr();
	static bool LoadModelPbr(const std::filesystem::path& path);
	static const char* GetLastModelPbrFileMessage();
	static bool SavePbrTuning();
	static bool LoadPbrTuning();
	static const char* GetPbrTuningFilePath();

	// Save/Load/Resetの結果をDebug画面へ表示するための文字列を返す。
	static const char* GetLastFileMessage();

	// 調整値ファイルの保存先を返す。
	static const char* GetTuningFilePath();

	// デバッグツールを表示するかどうか。
	static bool IsOverlayVisible();
	static void ShowOverlay();

private:
	// 値を範囲内に収めながら加算する共通処理。
	static void AddFloat(float& value, float add, float minValue, float maxValue);
};

