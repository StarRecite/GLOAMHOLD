#include "BloodEffect.h"
#include "development/AttackResponseMetrics.h"
#include "DebugTuningOverlay.h"
#include "Application.h"
#include "Enemy.h"
#include "EnemyAnimationAssets.h"
#include "EnemyProfileFields.h"
#include "FlameTorch.h"
#if defined(_DEBUG)
#include "DungeonTorchSet.h"
#include "SceneLighting.h"
#include <dxgi1_4.h>
#include <psapi.h>
#endif
#include "Game.h"
#include "AnimationEditorScene.h"
#include "GameTuning.h"
#include "FieldGround.h"
#include "PlayerAnimationProfile.h"
#include "PlayerCombo.h"
#include "SwordImpactShake.h"
#include "development/GameVersionComparison.h"
#include "HunterPlayer.h"
#include "Input.h"
#include "RuntimeDebugTool.h"
#include "Renderer.h"
#include "CharacterTorchShadow.h"
#include "Stage1Scene.h"
#include "RandomDungeon.h"
#include "LoadingScene.h"
#include "TitleScene.h"
#include "TitleCinematic.h"
#include "PresentationTrial.h"
#include "Texture.h"
#include "development/DebugBridge.h"
#include "development/PerformanceProfiler.h"
#include "development/StageObjectEditor.h"
#include "development/EditorPersistence.h"
#include "development/PlannerTuning.h"
#include "development/PlannerSearch.h"
#include "development/PlannerTogglePanel.h"
#include "development/StageSurfacePanel.h"
#include <functional>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_dx11.h"
#include "imgui/imgui_impl_win32.h"
#if defined(_DEBUG)
#include "PbrTuning.h"
#include "PbrEnvironment.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <DirectXMath.h>
#include <filesystem>
#include <iterator>
#include <limits>
#include <string>
#include <set>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>
#if defined(_DEBUG)
#include "PbrTuningPanel.inl"
#include "../../Tools/Validation/WorkshopSwordFrameInput.h"
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
	Player* FindDebugPlayer();
#include "AttackResponsePanel.inl"
	bool IsAttackDebugState(PlayerActionState state);
	const char* CurrentActionPhaseText(const Player& player);
	void DrawSegmentedTimeline(
		const char* label,
		const char* const* phaseNames,
		const float* phaseDurations,
		int phaseCount,
		float normalizedTime,
		int activePhaseIndex);
#include "AttackAnimationEditor.inl"
	// ImGuiが初期化済みかどうか。二重初期化や未初期化描画を防ぐ。
	bool g_Initialized = false;
    bool g_GamepadUiNavigation = false;
    ImVec2 g_TuningPanelMin{}, g_TuningPanelMax{};
	ImFont* g_GameOverFont = nullptr;

	// HUD用画像。assets/textureから読み込み、HP/スタミナを素材画像で表示する。
	Texture g_HpGaugeTexture;
	Texture g_StaminaGaugeTexture;
	bool g_HpGaugeTextureLoaded = false;
	bool g_StaminaGaugeTextureLoaded = false;
	Texture g_HitBurstTexture;
	bool g_HitBurstTextureLoaded = false;
	Texture g_TitleWordmarkTexture;
	bool g_TitleWordmarkTextureLoaded = false;
	Texture g_TitleBackgroundTexture;
	bool g_TitleBackgroundTextureLoaded = false;
	bool g_TitleBackgroundTextureAttempted = false;
	Texture g_ControlsGuideTexture;
	bool g_ControlsGuideTextureLoaded = false;
	Texture g_LoadingBarFrameTexture;
	Texture g_LoadingBarBackgroundTexture;
	Texture g_LoadingBarFillTexture;
	bool g_LoadingBarTexturesLoaded = false;
	bool g_LegacyGameplayHud = false;
	bool g_ShowDungeonMinimap = true;
	bool g_DebugDrawEnabled = false;
	bool g_MovementDebugEnabled = true;
	bool g_AttackDebugEnabled = true;
	bool g_EnemySensorDebugEnabled = true;

	struct EnemyHpBarDebugState
	{
		float Distance = 0.0f;
		bool Alive = false;
		bool DistanceVisible = false;
		bool LineVisible = false;
		bool Occluded = false;
		bool InScreen = false;
		bool HpBarVisible = false;
		DirectX::SimpleMath::Vector3 RayStart = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Vector3 RayEnd = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Vector3 RayHit = DirectX::SimpleMath::Vector3::Zero;
		std::string RayHitName;
	};

	std::unordered_map<const Enemy*, EnemyHpBarDebugState> g_EnemyHpBarStates;

	void SubmitGamepadNavigationInput()
	{
		ImGuiIO& io = ImGui::GetIO();
		const bool connected = Input::IsControllerConnected() && DebugTuningOverlay::WantsGamepadCapture();
		if (connected) io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
		else io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
		io.AddKeyEvent(ImGuiKey_GamepadStart, connected && Input::GetButtonPress(XINPUT_START));
		io.AddKeyEvent(ImGuiKey_GamepadBack, connected && Input::GetButtonPress(XINPUT_BACK));
		io.AddKeyEvent(ImGuiKey_GamepadFaceDown, connected && Input::GetButtonPress(XINPUT_A));
		io.AddKeyEvent(ImGuiKey_GamepadFaceRight, connected && Input::GetButtonPress(XINPUT_B));
		io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, connected && Input::GetButtonPress(XINPUT_X));
		io.AddKeyEvent(ImGuiKey_GamepadFaceUp, connected && Input::GetButtonPress(XINPUT_Y));
		const bool debugShortcut = connected && GameTuning::IsOverlayVisible() && Input::GetLeftTrigger() > 0.5f;
		io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, connected && !debugShortcut && Input::GetButtonPress(XINPUT_LEFT));
		io.AddKeyEvent(ImGuiKey_GamepadDpadRight, connected && !debugShortcut && Input::GetButtonPress(XINPUT_RIGHT));
		io.AddKeyEvent(ImGuiKey_GamepadDpadUp, connected && !debugShortcut && Input::GetButtonPress(XINPUT_UP));
		io.AddKeyEvent(ImGuiKey_GamepadDpadDown, connected && !debugShortcut && Input::GetButtonPress(XINPUT_DOWN));
		io.AddKeyEvent(ImGuiKey_GamepadL1, connected && Input::GetButtonPress(XINPUT_LEFT_SHOULDER));
		io.AddKeyEvent(ImGuiKey_GamepadR1, connected && Input::GetButtonPress(XINPUT_RIGHT_SHOULDER));
		const DirectX::XMFLOAT2 left = connected ? Input::GetLeftAnalogStick() : DirectX::XMFLOAT2(0,0);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft, left.x < 0.0f, -left.x);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickRight, left.x > 0.0f, left.x);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp, left.y > 0.0f, left.y);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown, left.y < 0.0f, -left.y);
	}

	void UpdateControllerDebugShortcuts()
	{
		if (!DebugTuningOverlay::WantsGamepadCapture() || Input::GetLeftTrigger() <= 0.5f) return;
		if (Input::GetButtonTrigger(XINPUT_DOWN)) g_DebugDrawEnabled = !g_DebugDrawEnabled;
		if (Input::GetButtonTrigger(XINPUT_UP)) g_MovementDebugEnabled = !g_MovementDebugEnabled;
		if (Input::GetButtonTrigger(XINPUT_LEFT)) g_AttackDebugEnabled = !g_AttackDebugEnabled;
		if (Input::GetButtonTrigger(XINPUT_RIGHT)) g_EnemySensorDebugEnabled = !g_EnemySensorDebugEnabled;
	}

	bool IsAttackDebugState(PlayerActionState state)
	{
		// 攻撃のため/判定/硬直中かどうか。Debug描画の表示条件に使う。
		return state == PlayerActionState::Attack1Anticipation ||
			state == PlayerActionState::Attack1Active ||
			state == PlayerActionState::Attack1Recovery ||
			state == PlayerActionState::Attack2Anticipation ||
			state == PlayerActionState::Attack2Active ||
			state == PlayerActionState::Attack2Recovery ||
			state == PlayerActionState::Attack3Anticipation ||
			state == PlayerActionState::Attack3Active ||
			state == PlayerActionState::Attack3Recovery;
	}

	ImU32 ActionStateColor(const Player& player)
	{
		// 仮アニメーション状態を色で見分けるための色分け。
		// 本物のアニメーション追加後も、状態遷移の確認にそのまま使える。
		if (player.IsAttackActiveFrame()) return IM_COL32(255, 80, 80, 240);
		if (player.IsInvincibleFrame()) return IM_COL32(80, 180, 255, 240);
		if (IsAttackDebugState(player.GetActionState())) return IM_COL32(255, 190, 70, 235);
		if (player.IsDodging()) return IM_COL32(120, 170, 255, 235);
		return IM_COL32(210, 210, 210, 220);
	}

	const char* ActionStateText(PlayerActionState state)
	{
		switch (state)
		{
		case PlayerActionState::Attack1Anticipation:
			return "Attack1 Ready";
		case PlayerActionState::Attack1Active:
			return "Attack1 Active";
		case PlayerActionState::Attack1Recovery:
			return "Attack1 Recovery";
		case PlayerActionState::Attack2Anticipation:
			return "Attack2 Ready";
		case PlayerActionState::Attack2Active:
			return "攻撃2の振り";
		case PlayerActionState::Attack2Recovery:
			return "攻撃2の硬直";
		case PlayerActionState::Attack3Anticipation:
			return "Attack3 Ready";
		case PlayerActionState::Attack3Active:
			return "攻撃3の振り";
		case PlayerActionState::Attack3Recovery:
			return "攻撃3の硬直";
		case PlayerActionState::DodgeRecovery:
			return "Dodge";
		case PlayerActionState::HitReaction:
			return "Hit Reaction";
		case PlayerActionState::Dead:
			return "Dead";
		case PlayerActionState::Idle:
		default:
			return "Idle";
		}
	}

	void DrawGauge(
		ImDrawList* drawList,
		const ImVec2& pos,
		const ImVec2& size,
		float current,
		float maxValue,
		ImU32 fillColor,
		const char* label)
	{
		const float rate = maxValue > 0.0f ? std::clamp(current / maxValue, 0.0f, 1.0f) : 0.0f;
		const ImVec2 end(pos.x + size.x, pos.y + size.y);
		const ImVec2 fillEnd(pos.x + size.x * rate, pos.y + size.y);

		drawList->AddRectFilled(pos, end, IM_COL32(15, 15, 15, 210), 2.0f);
		if (rate > 0.0f)
		{
			drawList->AddRectFilled(ImVec2(pos.x + 3.0f, pos.y + 3.0f), ImVec2(fillEnd.x - 3.0f, fillEnd.y - 3.0f), fillColor, 1.0f);
		}
		drawList->AddRect(pos, end, IM_COL32(230, 230, 230, 230), 2.0f, 0, 1.5f);
		drawList->AddText(ImVec2(pos.x + 8.0f, pos.y + 5.0f), IM_COL32(255, 255, 255, 255), label);
	}

	void DrawTextureGauge(
		ImDrawList* drawList,
		const ImVec2& pos,
		const ImVec2& size,
		float current,
		float maxValue,
		Texture& texture,
		bool textureLoaded,
		ImU32 fallbackFillColor,
		const char* label)
	{
		// 素材が読み込めない時でもHUDが消えないよう、従来の矩形バーへ戻す。
		if (!textureLoaded || !texture.GetShaderResourceView())
		{
			DrawGauge(drawList, pos, size, current, maxValue, fallbackFillColor, label);
			return;
		}

		const float rate = maxValue > 0.0f ? std::clamp(current / maxValue, 0.0f, 1.0f) : 0.0f;
		const ImVec2 end(pos.x + size.x, pos.y + size.y);

		// 画像バーの外枠。スクリーンショットの黒い縁に近づけるため少し太めに描く。
		drawList->AddRectFilled(ImVec2(pos.x - 2.0f, pos.y - 2.0f), ImVec2(end.x + 2.0f, end.y + 2.0f), IM_COL32(0, 0, 0, 230), 0.0f);

		// 残量に合わせて画像の横幅とUVを同時に詰める。これでtexture素材を残量バーとして使える。
		if (rate > 0.0f)
		{
			const ImVec2 fillEnd(pos.x + size.x * rate, end.y);
			drawList->AddImage(
				reinterpret_cast<ImTextureID>(texture.GetShaderResourceView()),
				pos,
				fillEnd,
				ImVec2(0.0f, 0.0f),
				ImVec2(rate, 1.0f));
		}

		drawList->AddRect(pos, end, IM_COL32(10, 10, 10, 255), 0.0f, 0, 2.0f);
	}

	constexpr ImU32 HudPanelColor = IM_COL32(17, 15, 18, 244);
	constexpr ImU32 HudFrameColor = IM_COL32(151, 119, 76, 214);
	constexpr ImU32 HudTextColor = IM_COL32(237, 222, 200, 255);
	constexpr ImU32 HudHealthLight = IM_COL32(228, 121, 105, 255);
	constexpr ImU32 HudHealthShade = IM_COL32(183, 80, 73, 255);
	constexpr ImU32 HudStaminaLight = IM_COL32(183, 199, 124, 255);
	constexpr ImU32 HudStaminaShade = IM_COL32(111, 135, 76, 255);
	constexpr ImU32 HudLowStaminaLight = IM_COL32(255, 196, 104, 255);
	constexpr ImU32 HudLowStaminaShade = IM_COL32(194, 112, 55, 255);

	bool IsStaminaLow(const Player& player, const PlayerActionTuning& action)
	{
		return player.IsAlive() && player.GetStamina() <
			(std::max)(action.AttackStaminaCost, action.DodgeStaminaCost);
	}

	void DrawCompactGauge(ImDrawList* drawList, const ImVec2& pos, const ImVec2& size,
		float current, float maximum, ImU32 light, ImU32 shade)
	{
		const float rate = std::isfinite(current) && std::isfinite(maximum) && maximum > 0.0f
			? std::clamp(current / maximum, 0.0f, 1.0f) : 0.0f;
		const float inset = (std::min)(1.0f, size.y * 0.2f);
		const float fillWidth = (size.x - 2.0f * inset) * rate;
		const ImVec2 end(pos.x + size.x, pos.y + size.y);
		drawList->AddRectFilled(pos, end, IM_COL32(39, 33, 37, 255), inset);
		if (fillWidth > 0.0f)
		{
			const ImVec2 fillMin(pos.x + inset, pos.y + inset);
			const ImVec2 fillMax(fillMin.x + fillWidth, end.y - inset);
			drawList->AddRectFilledMultiColor(fillMin, fillMax, light, light, shade, shade);
		}
		drawList->AddRect(pos, end, HudFrameColor, inset);
	}

	ImVec2 DrawCompactPlayerHud(ImDrawList* drawList, const Player& player, const PlayerActionTuning& action)
	{
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		const float scale = 1.5f * (std::min)({ 1.0f, display.x / 640.0f, display.y / 420.0f });
		if (scale <= 0.0f) return ImVec2(0.0f, 0.0f);
		const ImVec2 panelMin(20.0f * scale, 16.0f * scale);
		const ImVec2 panelMax(270.0f * scale, 78.0f * scale);
		const float rounding = 4.0f * scale;
		const bool staminaLow = IsStaminaLow(player, action);
		drawList->AddRectFilled(panelMin, panelMax, HudPanelColor, rounding);
		drawList->AddRect(panelMin, panelMax, HudFrameColor, rounding);
		ImFont* font = ImGui::GetFont();
		drawList->AddText(font, 14.0f * scale, ImVec2(32.0f * scale, 25.0f * scale), HudTextColor, "HP");
		drawList->AddText(font, 14.0f * scale, ImVec2(32.0f * scale, 49.0f * scale),
			staminaLow ? HudLowStaminaLight : HudTextColor, "ST");
		DrawCompactGauge(drawList, ImVec2(62.0f * scale, 28.0f * scale), ImVec2(194.0f * scale, 13.0f * scale),
			player.GetHp(), action.MaxHp, HudHealthLight, HudHealthShade);
		DrawCompactGauge(drawList, ImVec2(62.0f * scale, 53.0f * scale), ImVec2(160.0f * scale, 10.0f * scale),
			player.GetStamina(), action.MaxStamina,
			staminaLow ? HudLowStaminaLight : HudStaminaLight,
			staminaLow ? HudLowStaminaShade : HudStaminaShade);
		if (staminaLow)
			drawList->AddText(font, 16.0f * scale, ImVec2(229.0f * scale, 48.0f * scale), HudLowStaminaLight, "低");
		return ImVec2(panelMin.x, panelMax.y);
	}

	bool TryWorldToScreen(
		const DirectX::SimpleMath::Vector3& worldPosition,
		const Camera& camera,
		ImVec2& outScreenPosition)
	{
		// 敵の頭上のような3D空間上の点を、ImGuiで描ける2D画面座標へ変換する。
		// 画面外やカメラの後ろにある時はfalseにして、HUDだけが変な位置に飛ばないようにする。
		const DirectX::SimpleMath::Matrix world = DirectX::SimpleMath::Matrix::Identity;
		const DirectX::XMVECTOR projected = DirectX::XMVector3Project(
			DirectX::XMLoadFloat3(&worldPosition),
			0.0f,
			0.0f,
			static_cast<float>(Application::GetWidth()),
			static_cast<float>(Application::GetHeight()),
			0.0f,
			1.0f,
			DirectX::XMLoadFloat4x4(&camera.GetProjectionMatrix()),
			DirectX::XMLoadFloat4x4(&camera.GetViewMatrix()),
			DirectX::XMLoadFloat4x4(&world));

		const float screenX = DirectX::XMVectorGetX(projected);
		const float screenY = DirectX::XMVectorGetY(projected);
		const float screenZ = DirectX::XMVectorGetZ(projected);
		if (screenZ < 0.0f || screenZ > 1.0f) return false;
		if (screenX < -200.0f || screenX > static_cast<float>(Application::GetWidth()) + 200.0f) return false;
		if (screenY < -200.0f || screenY > static_cast<float>(Application::GetHeight()) + 200.0f) return false;

		outScreenPosition = ImVec2(screenX, screenY);
		return true;
	}

	bool TryWorldToScreenStrict(
		const DirectX::SimpleMath::Vector3& worldPosition,
		const Camera& camera,
		ImVec2& outScreenPosition)
	{
		DirectX::SimpleMath::Vector3 cameraToWorld = worldPosition - camera.GetPosition();
		cameraToWorld.y = 0.0f;
		if (cameraToWorld.LengthSquared() > 0.0001f)
		{
			cameraToWorld.Normalize();
			if (camera.GetForwardXZ().Dot(cameraToWorld) <= 0.0f) return false;
		}
		if (!TryWorldToScreen(worldPosition, camera, outScreenPosition)) return false;
		return outScreenPosition.x >= 0.0f &&
			outScreenPosition.x <= static_cast<float>(Application::GetWidth()) &&
			outScreenPosition.y >= 0.0f &&
			outScreenPosition.y <= static_cast<float>(Application::GetHeight());
	}

	constexpr const char* GatekeeperHudLabel = "大剣の騎士";

	bool DrawGatekeeperHealth(ImDrawList* drawList, const Enemy& enemy)
	{
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		if (display.x < 800.0f || display.y < 360.0f) return false;
		const float width = std::clamp(display.x * .32f, 260.0f, 470.0f);
		const ImVec2 panel((display.x - width) * .5f, 18.0f);
		const ImVec2 end(panel.x + width, panel.y + 52.0f);
		drawList->AddRectFilled(panel, end, HudPanelColor, 5.0f);
		drawList->AddRect(panel, end, HudFrameColor, 5.0f);
		const float labelWidth = ImGui::CalcTextSize(GatekeeperHudLabel).x;
		drawList->AddText(ImVec2((display.x - labelWidth) * .5f, panel.y + 7.0f), HudTextColor, GatekeeperHudLabel);
		const ImVec2 bar(panel.x + 12.0f, panel.y + 33.0f);
		DrawCompactGauge(drawList, bar, ImVec2(width - 24.0f, 9.0f), enemy.GetHp(), enemy.GetMaxHp(),
			HudHealthLight, HudHealthShade);
		const float center = display.x * .5f;
		drawList->AddLine(ImVec2(center, bar.y - 2.0f), ImVec2(center, bar.y + 11.0f), HudFrameColor, 2.0f);
		return true;
	}

	bool DrawEnemyOverheadHp(ImDrawList* drawList, Enemy& enemy, Camera& camera, bool showGauge)
	{
		// 敵モデルの足元位置から、仮の頭上高さを足してHPバーの基準点にする。
		// 高さと大きさはImGuiからモデルに合わせて調整できる。
		const PlayerTuning& tuning = GameTuning::Player();
		const DirectX::SimpleMath::Vector3 hpWorldPosition =
			enemy.GetPosition() + DirectX::SimpleMath::Vector3(0.0f, tuning.EnemyHPBarHeight * enemy.GetModelSizeMultiplier(), 0.0f);

		ImVec2 screenPosition;
		if (!TryWorldToScreenStrict(hpWorldPosition, camera, screenPosition)) return false;

		const float scale = std::clamp(tuning.EnemyHPBarScale, 0.2f, 4.0f);
		const ImVec2 gaugeSize = g_LegacyGameplayHud
			? ImVec2(140.0f * scale, 12.0f * scale)
			: ImVec2(112.0f * scale, (std::max)(3.0f, 8.0f * scale));
		const ImVec2 gaugePosition(
			screenPosition.x - gaugeSize.x * 0.5f,
			screenPosition.y - gaugeSize.y * 0.5f);

		if (showGauge && g_LegacyGameplayHud)
		{
			DrawGauge(drawList, gaugePosition, gaugeSize, enemy.GetHp(), enemy.GetMaxHp(),
				IM_COL32(170, 25, 35, 255), "");
		}
		else if (showGauge)
		{
			DrawCompactGauge(drawList, gaugePosition, gaugeSize, enemy.GetHp(), enemy.GetMaxHp(),
				HudHealthLight, HudHealthShade);
		}
		if (showGauge && enemy.IsGatekeeper())
		{
			const ImVec2 size = ImGui::CalcTextSize(GatekeeperHudLabel);
			const ImVec2 pos(screenPosition.x - size.x * 0.5f, gaugePosition.y - size.y - 3.0f);
			drawList->AddRectFilled(ImVec2(pos.x - 5.0f, pos.y),
				ImVec2(pos.x + size.x + 5.0f, pos.y + size.y), HudPanelColor, 3.0f);
			drawList->AddText(pos, HudTextColor, GatekeeperHudLabel);
		}
		if (GameTuning::IsOverlayVisible())
		{
			const ImU32 stateColor = enemy.IsAttackDamageWindowActive() ?
				IM_COL32(255, 70, 55, 255) : IM_COL32(235, 235, 235, 230);
			drawList->AddText(
				ImVec2(gaugePosition.x, gaugePosition.y + (showGauge && enemy.IsGatekeeper() ? gaugeSize.y + 3.0f : -19.0f)),
				stateColor,
				enemy.GetStateName());
		}
		return true;
	}

	void DrawPlayerStateBillboard(ImDrawList* drawList, Player& player, Camera& camera)
	{
		// プレイヤー頭上に、現在の仮アニメーション状態を表示する。
		// 描画中のモーションとゲームプレイ上の状態を同時に確認できる。
		const DirectX::SimpleMath::Vector3 labelWorldPosition =
			player.GetPosition() + DirectX::SimpleMath::Vector3(0.0f, 7.0f, 0.0f);

		ImVec2 screenPosition;
		if (!TryWorldToScreen(labelWorldPosition, camera, screenPosition)) return;

		const char* actionName = player.GetActionName();
		const ImU32 stateColor = ActionStateColor(player);
		const ImVec2 textSize = ImGui::CalcTextSize(actionName);
		const ImVec2 padding(8.0f, 4.0f);
		const ImVec2 boxMin(screenPosition.x - textSize.x * 0.5f - padding.x, screenPosition.y - 28.0f);
		const ImVec2 boxMax(screenPosition.x + textSize.x * 0.5f + padding.x, screenPosition.y - 28.0f + textSize.y + padding.y * 2.0f);

		drawList->AddRectFilled(boxMin, boxMax, IM_COL32(0, 0, 0, 190), 4.0f);
		drawList->AddRect(boxMin, boxMax, stateColor, 4.0f, 0, 1.5f);
		drawList->AddText(ImVec2(boxMin.x + padding.x, boxMin.y + padding.y), stateColor, actionName);

		if (player.IsDodging())
		{
			const float rate = player.GetDodgeNormalizedTime();
			const ImVec2 barMin(boxMin.x, boxMax.y + 3.0f);
			const ImVec2 barMax(boxMax.x, boxMax.y + 7.0f);
			drawList->AddRectFilled(barMin, barMax, IM_COL32(0, 0, 0, 180), 2.0f);
			drawList->AddRectFilled(barMin, ImVec2(barMin.x + (barMax.x - barMin.x) * rate, barMax.y), stateColor, 2.0f);
		}
	}

	void DrawAttackCollisionDebug(ImDrawList* drawList, Player& player, Camera& camera)
	{
		// 現フレームの刃、前フレームの刃、先端のSweepを投影して実際の判定軌道を表示する。
		if (!IsAttackDebugState(player.GetActionState())) return;
		ImVec2 playerScreen;
		if (!TryWorldToScreen(player.GetPosition() + DirectX::SimpleMath::Vector3(0.0f, 3.0f, 0.0f), camera, playerScreen)) return;
		if (!player.IsAttackHitWindowActive())
		{
			drawList->AddText(ImVec2(playerScreen.x - 30.0f, playerScreen.y - 35.0f), IM_COL32(255, 210, 60, 230), "HIT WAIT");
			return;
		}

		ImVec2 root;
		ImVec2 tip;
		ImVec2 previousRoot;
		ImVec2 previousTip;
		if (!TryWorldToScreen(player.GetAttackBladeRoot(), camera, root) ||
			!TryWorldToScreen(player.GetAttackBladeTip(), camera, tip) ||
			!TryWorldToScreen(player.GetPreviousAttackBladeRoot(), camera, previousRoot) ||
			!TryWorldToScreen(player.GetPreviousAttackBladeTip(), camera, previousTip)) return;

		const ImU32 currentColor = IM_COL32(255, 55, 40, 255);
		const ImU32 previousColor = IM_COL32(255, 190, 45, 180);
		drawList->AddLine(previousRoot, previousTip, previousColor, 3.0f);
		drawList->AddLine(root, tip, currentColor, 5.0f);
		drawList->AddLine(previousTip, tip, IM_COL32(255, 120, 35, 220), 3.0f);
		drawList->AddCircle(tip, 7.0f + player.GetAttackDebugRadius() * 3.0f, currentColor, 16, 2.0f);
		drawList->AddText(ImVec2(tip.x + 10.0f, tip.y - 10.0f), currentColor, "WEAPON HIT ON");
	}

	void DrawCenteredText(ImDrawList* drawList, const char* text, float y, float fontSize, ImU32 color)
	{
		const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
		const float x = (ImGui::GetIO().DisplaySize.x - size.x) * 0.5f;
		drawList->AddText(ImGui::GetFont(), fontSize, ImVec2(x, y), color, text);
	}

	void DrawGameOverBanner(ImDrawList* drawList, const ImVec2& display, float elapsedSec, bool menuReady)
	{
		const float reveal = menuReady ? 1.0f : std::clamp((elapsedSec - 0.55f) / 0.45f, 0.0f, 1.0f);
		if (reveal <= 0.0f) return;
		const int shadeAlpha = static_cast<int>((menuReady ? 156.0f : 100.0f) * reveal);
		drawList->AddRectFilled(ImVec2(0.0f, 0.0f), display, IM_COL32(2, 2, 5, shadeAlpha));
		const float centerY = display.y * 0.47f;
		const float bandHalfHeight = (std::min)(105.0f, display.y * 0.15f);
		drawList->AddRectFilledMultiColor(
			ImVec2(0.0f, centerY - bandHalfHeight), ImVec2(display.x, centerY + bandHalfHeight),
			IM_COL32(4, 2, 3, 0), IM_COL32(4, 2, 3, 0),
			IM_COL32(4, 2, 3, static_cast<int>(125.0f * reveal)),
			IM_COL32(4, 2, 3, static_cast<int>(125.0f * reveal)));
		const float fontSize = (std::min)(82.0f, display.x * 0.095f);
		const char* label = "GAME OVER";
		ImFont* font = g_GameOverFont ? g_GameOverFont : ImGui::GetFont();
		const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
		const ImVec2 textPos((display.x - textSize.x) * 0.5f, centerY - textSize.y * 0.5f);
		const int textAlpha = static_cast<int>(245.0f * reveal);
		drawList->AddText(font, fontSize, ImVec2(textPos.x + 2.0f, textPos.y + 3.0f),
			IM_COL32(0, 0, 0, textAlpha), label);
		drawList->AddText(font, fontSize, textPos,
			IM_COL32(167, 42, 43, textAlpha), label);
		const float lineHalfWidth = (std::min)(display.x * 0.34f, 450.0f);
		const ImU32 lineColor = IM_COL32(116, 39, 40, static_cast<int>(165.0f * reveal));
		drawList->AddLine(ImVec2(display.x * 0.5f - lineHalfWidth, centerY - bandHalfHeight * 0.58f),
			ImVec2(display.x * 0.5f + lineHalfWidth, centerY - bandHalfHeight * 0.58f), lineColor);
		drawList->AddLine(ImVec2(display.x * 0.5f - lineHalfWidth, centerY + bandHalfHeight * 0.58f),
			ImVec2(display.x * 0.5f + lineHalfWidth, centerY + bandHalfHeight * 0.58f), lineColor);
	}

	const char* GameplayControlsText(bool gamepad)
	{
		return gamepad
			? "移動：左スティック（深く倒すと走る）\n"
			  "カメラ：右スティック\n"
			  "攻撃：R2 / RT（短押し・長押し・再入力）\n"
			  "回避：○ / B\n"
			  "ガード／パリィ：L2 / LB\n"
			  "ロックオン切替：R3 / 右スティック押し込み\n"
			  "ポーズ：Options / Menu\n"
			  "メニュー選択：方向キー / 左スティック\n"
			  "決定：× / A　　戻る：○ / B"
			: "移動：WASD（Shift＋WASDで走る）\n"
			  "カメラ：マウス移動\n"
			  "攻撃：右クリック（短押し・長押し・再入力）\n"
			  "回避：Space / ホイール\n"
			  "ガード／パリィ：F / 左クリック\n"
			  "ロックオン切替：E\n"
			  "　\n"
			  "メニュー選択：上下キー / W・S\n"
			  "決定：Enter / 左クリック　　戻る：Esc";
	}

	constexpr const char* TitleControlsText(bool gamepad)
	{
		return gamepad
			? "移動：左スティック（深く倒すと走る）　 カメラ：右スティック\n"
			  "攻撃：R2 / RT　 回避：○ / B　 ガード：L2 / LB　 ロックオン：R3\n"
			  "プレイ中の操作方法：Options / Menu → 操作方法を確認する"
			: "移動：WASD　 走る：Shift＋WASD　 カメラ：マウス移動\n"
			  "攻撃：右クリック　 回避：Space / ホイール　 ガード／パリィ：F / 左クリック　 ロックオン：E\n"
			  "プレイ中の操作方法：H または Esc → 操作方法を確認する";
	}

	constexpr const char* GameplayControlsNote =
		"攻撃は短押し。長押しして離すと溜め攻撃になり、最大まで溜めると自動で振ります。攻撃中にもう一度押すと最大3段までつながります。\n"
		"ガードは押し続けます。正面からの攻撃が当たる直前に押すとパリィします。\n"
		"パリィに成功すると弾いた後に2段目が自動で出て、HPダメージを与えず敵の姿勢を崩します。通常コンボは全段でHPを削ります。\n"
		"敵の溜め攻撃や薙ぎ払いは、鎧と剣が光り、頭上に合図が出ます。\n"
		"気づいていない敵の背後から攻撃すると、初撃のダメージが増えます。走ると足音で気づかれます。\n"
		"移動入力なしで回避すると後ろへ下がります。スタミナの「低」は、通常攻撃か回避に必要な量を下回った合図です。\n"
		"全画面切替：F11 / Alt＋Enter";
	constexpr const char* GameplayControlsBackHint = "Esc / H / Enter ／ Options / Menu / ○ / B / × / A";
	bool DrawControlsGuide(ImDrawList* drawList, const ImVec2& display, const char* backHint)
	{
		if (!g_ControlsGuideTextureLoaded || !g_ControlsGuideTexture.GetShaderResourceView()) return false;
		const float width = static_cast<float>(g_ControlsGuideTexture.GetWidth());
		const float height = static_cast<float>(g_ControlsGuideTexture.GetHeight());
		if (width <= 0.0f || height <= 0.0f) return false;
		const float scale = (std::min)(display.x / width, display.y / height);
		const ImVec2 size(width * scale, height * scale);
		const ImVec2 top((display.x - size.x) * .5f, (display.y - size.y) * .5f);
		drawList->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, 255));
		drawList->AddImage(reinterpret_cast<ImTextureID>(g_ControlsGuideTexture.GetShaderResourceView()),
			top, ImVec2(top.x + size.x, top.y + size.y));
		// The supplied guide predates the mouse-parry and FPS shortcut. Keep its
		// artwork intact and display the current mapping alongside it.
		drawList->AddRectFilled(ImVec2(0, display.y * .913f), ImVec2(display.x, display.y * .945f),
			IM_COL32(4, 5, 8, 225));
		DrawCenteredText(drawList, "マウス移動：視点　左クリック：パリィ　ポーズ中 F：FPS 表示切替",
			display.y * .919f, (std::min)(18.0f, display.y * .026f), IM_COL32(244, 224, 184, 255));
		DrawCenteredText(drawList, backHint, display.y * .955f, (std::min)(17.0f, display.y * .025f),
			IM_COL32(240, 220, 190, 255));
		return true;
	}
	constexpr const char* StageLoadingLabel = "ステージを準備中";
	constexpr const char* StageLoadingFailureLabel = "ステージを読み込めませんでした";
	constexpr const char* StageLoadingBackLabel = "Esc / ○ / B：タイトルへ";
#if defined(_DEBUG)
	constexpr const char* AuthoredStageStartLabel[] = {"Enter：固定ステージ", "× / A：固定ステージ"};
	constexpr const char* RandomDungeonStartLabel[] = {"R：ランダムダンジョン", "△ / Y：ランダムダンジョン"};
	constexpr const char* RandomDungeonStatusFormat = "シード %u   討伐 %zu / %zu   %s";
#else
	constexpr const char* AuthoredStageStartLabel[] = {"Enter / R：ランダムダンジョン", "× / A：ランダムダンジョン"};
	constexpr const char* RandomDungeonStartLabel[] = {"ランダム生成マップで開始", "△ / Y：ランダムダンジョン"};
	constexpr const char* RandomDungeonStatusFormat = "討伐 %zu / %zu   %s";
#endif
	constexpr const char* BossRoomClosedText = "ボス部屋：封鎖";
	constexpr const char* BossRoomOpenText = "ボス部屋：開放";
	constexpr const char* ApproachGuideText = "敵を五人倒そう";
	constexpr const char* CombatGuideText[] = {
		"Eでロックオン\nSpace / ホイールで回避し、隙を突く",
		"右スティック押し込みでロックオン\n敵の攻撃を○ / Bで回避し、隙を突く"
	};
	constexpr const char* LockedCombatGuideText[] = {
		"Space / ホイールで回避し、隙を突く",
		"敵の攻撃を○ / Bで回避し、隙を突く"
	};

#if defined(_DEBUG)
	void DrawDungeonTorchMemory()
	{
		struct MemorySample
		{
			double NextSampleTime = 0.0;
			PROCESS_MEMORY_COUNTERS_EX Process{};
			DXGI_QUERY_VIDEO_MEMORY_INFO Local{};
			DXGI_QUERY_VIDEO_MEMORY_INFO NonLocal{};
			bool HasProcess = false;
			bool HasVideo = false;
		};
		static MemorySample sample;
		if (ImGui::GetTime() >= sample.NextSampleTime)
		{
			sample.NextSampleTime = ImGui::GetTime() + 0.5;
			sample.Process.cb = sizeof(sample.Process);
			sample.HasProcess = K32GetProcessMemoryInfo(GetCurrentProcess(),
				reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&sample.Process), sizeof(sample.Process)) != FALSE;
			Microsoft::WRL::ComPtr<IDXGIDevice> device;
			Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
			Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
			auto* rendererDevice = Renderer::GetDevice();
			sample.HasVideo = rendererDevice && SUCCEEDED(rendererDevice->QueryInterface(IID_PPV_ARGS(device.GetAddressOf()))) &&
				SUCCEEDED(device->GetAdapter(adapter.GetAddressOf())) && SUCCEEDED(adapter.As(&adapter3)) &&
				SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &sample.Local)) &&
				SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &sample.NonLocal));
		}
		constexpr double bytesPerMiB = 1024.0 * 1024.0;
		if (sample.HasProcess)
			ImGui::Text("CPU専用メモリ %.1f MiB / 使用中 %.1f MiB",
				sample.Process.PrivateUsage / bytesPerMiB, sample.Process.WorkingSetSize / bytesPerMiB);
		if (sample.HasVideo)
			ImGui::Text("GPU専用メモリ %.1f MiB / 共有 %.1f MiB",
				sample.Local.CurrentUsage / bytesPerMiB, sample.NonLocal.CurrentUsage / bytesPerMiB);
	}

	void DrawRandomDungeonSection()
	{
		auto* game = Game::GetInstance();
		if (!game || !ImGui::CollapsingHeader("ランダムダンジョン生成", ImGuiTreeNodeFlags_DefaultOpen)) return;

		auto& settings = game->GetRandomDungeonSettings();
		ImGui::Checkbox("シードを固定", &settings.UseFixedSeed);
		ImGui::BeginDisabled(!settings.UseFixedSeed);
		ImGui::InputScalar("次回のシード", ImGuiDataType_U32, &settings.Seed);
		ImGui::EndDisabled();

		float minLength = settings.MinCorridorLength;
		if (ImGui::InputFloat("通路の最小長さ", &minLength, 1.0f, 5.0f, "%.1f") && std::isfinite(minLength))
			settings.MinCorridorLength = (std::max)(0.0f, minLength);
		float turnWait = settings.TurnWaitSec;
		if (ImGui::InputFloat("向き直るまでの待機（秒）", &turnWait, 0.25f, 1.0f, "%.2f") && std::isfinite(turnWait))
			settings.TurnWaitSec = (std::max)(0.0f, turnWait);
		ImGui::TextWrapped("変更はタイトルから次にランダムダンジョンを始めるときに反映します。");
		ImGui::TextWrapped("最小長さを大きくすると条件を満たせず、生成に失敗することがあります。");
		if (ImGui::TreeNode("壁付き松明"))
		{
			auto& tuning = GameTuning::DungeonTorch();
			ImGui::SliderFloat("壁に沿う位置", &tuning.MountOffset.x, -0.30f, 0.30f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			constexpr float lift = DungeonTorchTuning::MountHeightLift;
			constexpr float scale = DungeonTorchTuning::MountHeightScale;
			float height = (tuning.MountOffset.y + lift) * scale;
			if (ImGui::SliderFloat("床からの高さ", &height, (2.40f + lift) * scale,
				(3.60f + lift) * scale, "%.2f", ImGuiSliderFlags_AlwaysClamp))
				tuning.MountOffset.y = height / scale - lift;
			ImGui::SliderFloat("壁からの前後位置", &tuning.MountOffset.z, -0.05f, 0.10f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SliderFloat3("取り付け角度（度）", &tuning.MountRotationDeg.x, -10.0f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
			ImGui::ColorEdit3("光の色", &tuning.LightColor.x);
			ImGui::SliderFloat("光の強さ", &tuning.LightIntensity, 0.0f, 6.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SliderFloat("光の範囲", &tuning.LightRange, 4.0f, 24.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
			if (const auto* torches = game->GetFirstObject<DungeonTorchSet>())
			{
				ImGui::Text("配置 %zu / 点光源 %d/%d / 影 %d/%d", torches->GetEmitterPositions().size(),
					SceneLighting::GetPointLights().Count, SceneLighting::MaxDungeonTorchLights,
					Renderer::GetTorchShadowCount(), SceneLighting::MaxDungeonTorchShadowMaps);
				ImGui::Text("炎 %zu/%zu / 粒子 %zu（火の粉 %zu） / 共有メッシュ 壁 %zu・松明 %zu / 松明バッファ %zu",
					torches->GetActiveFlameCount(), DungeonTorchSet::MaxActiveFlames, torches->GetActiveParticleCount(), torches->GetActiveSparkCount(),
					FieldGround::GetSharedDungeonWallMeshCount(),
					DungeonTorchSet::GetSharedFixtureCount(), DungeonTorchSet::GetSharedBufferCount());
				DrawDungeonTorchMemory();
			}
			ImGui::TreePop();
		}
	}
#endif

	void DrawEncounterGuide(ImDrawList* drawList, const ImVec2& display, const Stage1Scene& stage, bool gamepad)
	{
		const auto guide = stage.GetEncounterGuide();
		if (guide == Stage1Scene::EncounterGuide::Hidden || display.x < 320.0f || display.y < 240.0f) return;

		const char* text = stage.GetRandomDungeonSeed() ? stage.GetDungeonObjectiveText() : ApproachGuideText;
		if (guide == Stage1Scene::EncounterGuide::Combat)
			text = stage.GetPlayer()->IsLockOnTargetVisible() ? LockedCombatGuideText[gamepad] : CombatGuideText[gamepad];
		const ImFont* font = ImGui::GetFont();
		constexpr float padding = 18.0f;
		constexpr float fontSize = 27.0f;
		const float wrap = (std::min)(display.x - 4.0f * padding, 810.0f);
		const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, wrap, text);
		const float bottom = display.y - 55.0f;
		const ImVec2 top(padding, bottom - textSize.y - 2.0f * padding);
		const ImVec2 end(top.x + textSize.x + 2.0f * padding, bottom);
		drawList->AddRectFilled(top, end, HudPanelColor, 4.0f);
		drawList->AddRect(top, end, HudFrameColor, 4.0f);
		drawList->AddText(font, fontSize, ImVec2(top.x + padding, top.y + padding),
			HudTextColor, text, nullptr, wrap);
	}

	void DrawPauseMenu(Game& game, ImDrawList* drawList, const ImVec2& display, bool gamepad)
	{
		if (display.x <= 0.0f || display.y <= 0.0f) return;
		constexpr const char* items[] = { "ゲームを続ける", "リトライ", "操作方法を確認する", "タイトルに戻る" };
		const float scale = (std::min)({1.0f, display.x / 560.0f, display.y / 390.0f});
		const ImVec2 size(460.0f * scale, 336.0f * scale);
		const ImVec2 top((display.x - size.x) * 0.5f, (display.y - size.y) * 0.5f);
		const ImVec2 bottom(top.x + size.x, top.y + size.y);
		drawList->AddRectFilled(ImVec2(0, 0), display, IM_COL32(0, 0, 0, 160));
		drawList->AddRectFilled(top, bottom, IM_COL32(12, 11, 14, 250), 10.0f * scale);
		drawList->AddRect(top, bottom, IM_COL32(174, 143, 90, 220), 10.0f * scale);
		DrawCenteredText(drawList, "ポーズ", top.y + 21.0f * scale, 32.0f * scale, IM_COL32(245, 228, 200, 255));
		ImGui::SetNextWindowPos(top);
		ImGui::SetNextWindowSize(size);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
		if (ImGui::Begin("##PauseMenuInput", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav))
		{
			for (int i = 0; i < static_cast<int>(std::size(items)); ++i)
			{
				const float rowTop = top.y + (76.0f + 48.0f * i) * scale;
				const ImVec2 rowMin(top.x + 26.0f * scale, rowTop);
				const ImVec2 rowMax(bottom.x - 26.0f * scale, rowTop + 42.0f * scale);
				ImGui::SetCursorScreenPos(rowMin);
				if (ImGui::InvisibleButton(items[i], ImVec2(rowMax.x - rowMin.x, rowMax.y - rowMin.y)))
					game.QueuePauseMenuClick(i);
				const bool selected = i == game.GetPauseMenuSelection();
				const bool hovered = ImGui::IsItemHovered();
				const ImU32 fill = selected ? IM_COL32(86, 65, 38, 255) :
					hovered ? IM_COL32(59, 47, 35, 255) : IM_COL32(29, 26, 30, 255);
				drawList->AddRectFilled(rowMin, rowMax, fill, 4.0f * scale);
				if (selected || hovered) drawList->AddRect(rowMin, rowMax, IM_COL32(226, 183, 104, 255), 4.0f * scale);
				DrawCenteredText(drawList, items[i], rowTop + 10.0f * scale, 22.0f * scale,
					selected ? IM_COL32(255, 231, 181, 255) : IM_COL32(226, 224, 220, 255));
			}
		}
		ImGui::End();
		ImGui::PopStyleVar();
		DrawCenteredText(drawList, gamepad ? "方向キー / 左スティックで選択   × / Aで決定" : "上下キー / W・Sで選択   Enterで決定",
			top.y + 287.0f * scale, 15.0f * scale, IM_COL32(218, 211, 204, 255));
		DrawCenteredText(drawList, gamepad ? "Options / Menuで再開   /   左クリックで決定" : "Escで再開   /   左クリックで決定",
			top.y + 309.0f * scale, 15.0f * scale, IM_COL32(180, 172, 165, 255));
	}

	void DrawDungeonMinimap(ImDrawList* drawList, const ImVec2& display, float top, const Stage1Scene& stage)
	{
		const auto* exploration = stage.GetDungeonExploration();
		const auto* player = stage.GetPlayer();
		if (!g_ShowDungeonMinimap || !exploration || !player) return;

		constexpr float margin = 16.0f;
		constexpr float inset = 8.0f;
		const float size = std::floor((std::min)({216.0f, display.x * .30f, display.y * .34f, display.y - top - 40.0f}));
		if (size < 64.0f) return;

		const ImVec2 panelMax(display.x - margin, top + size);
		const ImVec2 panelMin(panelMax.x - size, top);
		drawList->AddRectFilled(panelMin, panelMax, IM_COL32(11, 12, 15, 236), 5.0f);
		drawList->AddRect(panelMin, panelMax, HudFrameColor, 5.0f);

		constexpr int side = RandomDungeon::Side;
		const float cell = (size - inset * 2.0f) / side;
		const float left = panelMin.x + inset;
		const float bottom = panelMax.y - inset;
		// Keep world +Z at the top. Only recorded floor cells contribute to the shape.
		for (int z = 0; z < side; ++z)
		{
			for (int x = 0; x < side; ++x)
			{
				if (!exploration->IsVisited(x, z)) continue;
				int end = x + 1;
				while (end < side && exploration->IsVisited(end, z)) ++end;
				drawList->AddRectFilled(ImVec2(left + x * cell, bottom - (z + 1) * cell),
					ImVec2(left + end * cell, bottom - z * cell), IM_COL32(190, 167, 125, 225));
				x = end - 1;
			}
		}

		if (const auto* layout = stage.GetDungeonLayout(); layout && layout->hasBossRoom)
		{
			const float scale = cell / RandomDungeon::CellSize;
			const auto boss = layout->bossStart;
			const ImVec2 marker(left + (boss.x - RandomDungeon::CellBoundary(0)) * scale,
				bottom - (boss.z - RandomDungeon::CellBoundary(0)) * scale);
			const ImU32 color = stage.IsDungeonBossRoomOpen() ? IM_COL32(255, 95, 65, 255) : IM_COL32(175, 160, 140, 255);
			drawList->AddCircleFilled(marker, 4.0f, color);
			drawList->AddText(ImGui::GetFont(), 11.0f, ImVec2(marker.x + 5, marker.y - 6), color, "BOSS");
		}

		if (!player->IsAlive()) return;
		const auto position = player->GetPosition();
		const auto facing = player->GetForwardXZ();
		constexpr float start = RandomDungeon::CellBoundary(0);
		constexpr float end = RandomDungeon::CellBoundary(side);
		if (!(position.x >= start && position.x < end && position.z >= start && position.z < end)) return;
		const float scale = cell / RandomDungeon::CellSize;
		const ImVec2 marker(left + (position.x - start) * scale, bottom - (position.z - start) * scale);
		const float length = std::clamp(cell * 1.5f, 4.0f, 6.5f);
		const ImVec2 arrowTip(marker.x + facing.x * length, marker.y - facing.z * length);
		const ImVec2 arrowLeft(marker.x - (facing.x + facing.z) * length * .60f,
			marker.y + (facing.z - facing.x) * length * .60f);
		const ImVec2 arrowRight(marker.x - (facing.x - facing.z) * length * .60f,
			marker.y + (facing.z + facing.x) * length * .60f);
		drawList->AddTriangleFilled(arrowTip, arrowLeft, arrowRight, IM_COL32(255, 245, 188, 255));
		drawList->AddTriangle(arrowTip, arrowLeft, arrowRight, IM_COL32(28, 25, 20, 255), 1.0f);
	}

	void DrawGameFlowOverlay()
	{
		Game* game = Game::GetInstance();
		if (!game) return;
		ImDrawList* drawList = GameTuning::IsOverlayVisible() ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
		const ImVec2 display = ImGui::GetIO().DisplaySize;

		const bool gamepad = Input::GetLastInputDevice() == LastInputDevice::GamePad;
		if (game->GetCurrentSceneName() == TITLE)
		{
			if (GameTuning::IsOverlayVisible()) drawList = ImGui::GetBackgroundDrawList();
			if (auto* title = dynamic_cast<TitleScene*>(game->GetCurrentScene()); title && !title->IsTrial())
			{
				if (!g_TitleBackgroundTextureAttempted)
				{
					g_TitleBackgroundTextureAttempted = true;
					g_TitleBackgroundTextureLoaded = g_TitleBackgroundTexture.Load("assets/Generated/UI/Title/Title_Background.png");
				}
				if (g_TitleBackgroundTextureLoaded)
					drawList->AddImage(reinterpret_cast<ImTextureID>(g_TitleBackgroundTexture.GetShaderResourceView()),
						ImVec2(0.0f, 0.0f), display);
			}
			if (auto* title = dynamic_cast<TitleScene*>(game->GetCurrentScene()); title && title->ShowsControls() &&
				DrawControlsGuide(drawList, display, "Esc / Enter / クリック / ○ / B / × / A：戻る")) return;
			if (auto* title = dynamic_cast<TitleScene*>(game->GetCurrentScene()); title && title->IsTrial())
			{
				if (auto* cinematic=title->GetCinematic(); cinematic && PresentationTrial::Current().CinematicEnabled && !title->IsStarting())
				{
					const float resetFade=cinematic->GetResetFade();
					if(resetFade>.001f) drawList->AddRectFilled(ImVec2(0,0),display,
						IM_COL32(0,0,0,static_cast<int>(255.f*resetFade)));
				}
				const auto& trial=PresentationTrial::Current();
				const float fade=title->IsStarting() ? std::clamp(title->GetStartElapsed() /
					(std::max)(trial.FadeSec,.05f),0.f,1.f) : 0.f;
				const int alpha=static_cast<int>(255.f*(1.f-fade));
				const float width=(std::min)(display.x*.43f,650.f);
				const float height=width*static_cast<float>(g_TitleWordmarkTexture.GetHeight()) /
					static_cast<float>((std::max)(1,g_TitleWordmarkTexture.GetWidth()));
				const ImVec2 logo(display.x*.055f,display.y*.17f);
				if(g_TitleWordmarkTextureLoaded)drawList->AddImage(
					reinterpret_cast<ImTextureID>(g_TitleWordmarkTexture.GetShaderResourceView()),
					logo,ImVec2(logo.x+width,logo.y+height),ImVec2(0,0),ImVec2(1,1),IM_COL32(255,255,255,alpha));
				else drawList->AddText(ImGui::GetFont(),54.f,logo,IM_COL32(135,33,31,alpha),"GLOAMHOLD");
				if(title->ShowsControls())
				{
					const ImVec2 top(display.x*.055f,display.y*.38f);
					drawList->AddRectFilled(top,ImVec2(display.x*.57f,display.y*.87f),IM_COL32(3,5,8,230),8.f);
					drawList->AddText(ImGui::GetFont(),19.f,ImVec2(top.x+20,top.y+18),IM_COL32(235,222,198,255),
						TitleControlsText(gamepad),nullptr,display.x*.47f);
					drawList->AddText(ImVec2(top.x+20,display.y*.82f),IM_COL32(245,220,185,255),
						gamepad?"A / B：戻る":"Enter / Esc：戻る");
				}
				else for(int i=0;i<title->GetMenuCount();++i)
				{
					const ImVec2 pos(display.x*.075f,display.y*(.46f+.073f*i));
					const bool selected=i==title->GetSelected();
					if(selected)drawList->AddRectFilled(ImVec2(pos.x-15,pos.y-8),
						ImVec2(pos.x+width*.79f,pos.y+38),IM_COL32(91,27,20,120*alpha/255),4.f);
					drawList->AddText(ImGui::GetFont(),31.f,pos,
						selected?IM_COL32(255,221,169,alpha):IM_COL32(218,216,208,alpha),title->GetMenuLabel(i));
				}
				if(!title->ShowsControls())drawList->AddText(ImVec2(display.x*.075f,display.y*.9f),
					IM_COL32(225,220,211,alpha),gamepad?"左スティック / 十字キー：選択   A：決定":
					"W / S または ↑ / ↓：選択   Enter / 左クリック：決定");
				if(title->IsStarting())drawList->AddRectFilled(ImVec2(0,0),display,
					IM_COL32(0,0,0,static_cast<int>(205.f*fade)));
				return;
			}
			const float titleWidth = (std::min)(1000.0f, display.x * .70f);
			const float titleHeight = titleWidth *
				static_cast<float>(g_TitleWordmarkTexture.GetHeight()) /
				(static_cast<float>((std::max)(g_TitleWordmarkTexture.GetWidth(), 1)));
			const ImVec2 titleMin((display.x - titleWidth) * .5f, display.y * .20f - titleHeight * .5f);
			if (g_TitleWordmarkTextureLoaded)
				drawList->AddImage(reinterpret_cast<ImTextureID>(g_TitleWordmarkTexture.GetShaderResourceView()),
					titleMin, ImVec2(titleMin.x + titleWidth, titleMin.y + titleHeight));
			else
				DrawCenteredText(drawList, "GLOAMHOLD", display.y * .20f - 46.0f, 92.0f,
					IM_COL32(117, 18, 23, 255));
			const char* prompt = gamepad ? "AnyButton" : "AnyKey";
			const float promptSize = (std::min)(30.0f, display.x * .06f);
			const float pulse = .55f + .45f * std::sin(static_cast<float>(ImGui::GetTime()) * 2.7f);
			DrawCenteredText(drawList, prompt, display.y * .80f, promptSize,
				IM_COL32(255, 255, 255, static_cast<int>(255.0f * pulse)));
			return;
		}
		if (game->GetCurrentSceneName() == RESULT)
		{
			const auto* result = dynamic_cast<const ResultScene*>(game->GetCurrentScene());
			if (!result) return;
			const auto& trial = PresentationTrial::Current();
			const float elapsed = result->GetElapsedSec();
			const float fade = std::clamp(elapsed / (std::max)(trial.FadeSec, .05f), 0.0f, 1.0f);
			const float halfWidth = (std::min)(280.0f, display.x * .44f);
			const ImVec2 panelMin(display.x * 0.5f - halfWidth, display.y * 0.5f - 170.0f);
			const ImVec2 panelMax(display.x * 0.5f + halfWidth, display.y * 0.5f + 170.0f);
			drawList->AddRectFilled(panelMin, panelMax, IM_COL32(5, 7, 10, static_cast<int>(195.0f * fade)), 10.0f);
			drawList->AddRect(panelMin, panelMax, IM_COL32(180, 150, 95, static_cast<int>(230.0f * fade)), 10.0f, 0, 2.0f);
			if (elapsed >= trial.CompleteLabelSec)
				DrawCenteredText(drawList, "探索完了", panelMin.y + 23.0f, 46.0f, IM_COL32(245, 220, 155, 255));
			if (elapsed >= trial.StatsSec)
			{
				const auto& stats = result->GetStats();
				const int seconds = static_cast<int>((std::max)(stats.ClearTimeSec, 0.0f));
				char record[100]{};
				std::snprintf(record, sizeof(record), "パリィ成功回数  %u", stats.SuccessfulParries);
				DrawCenteredText(drawList, record, panelMin.y + 106.0f, 24.0f, IM_COL32(238, 232, 219, 255));
				std::snprintf(record, sizeof(record), "ダメージを受けた回数  %u", stats.DamageTakenCount);
				DrawCenteredText(drawList, record, panelMin.y + 153.0f, 24.0f, IM_COL32(238, 232, 219, 255));
				std::snprintf(record, sizeof(record), "クリア時間  %02d:%02d", seconds / 60, seconds % 60);
				DrawCenteredText(drawList, record, panelMin.y + 200.0f, 24.0f, IM_COL32(238, 232, 219, 255));
				DrawCenteredText(drawList,
					gamepad ? "× / Aボタン：タイトルへ" : "ENTER：タイトルへ",
					panelMin.y + 283.0f,
					24.0f,
					IM_COL32(235, 230, 215, 255));
			}
			return;
		}

		Stage1Scene* stage = dynamic_cast<Stage1Scene*>(game->GetCurrentScene());
		if (!stage) return;
		if (stage->GetGameState() == StageGameState::Playing && stage->GetPlayer() && !stage->GetPlayer()->IsAlive())
		{
			DrawGameOverBanner(drawList, display, stage->GetEndConditionElapsedSec(), false);
			return;
		}
		if (stage->GetGameState() == StageGameState::Playing)
		{
			if (game->IsPauseMenuVisible())
			{
				DrawPauseMenu(*game, drawList, display, gamepad);
				return;
			}
            if (game->IsControlsHelpVisible())
            {
				if (DrawControlsGuide(drawList, display, "Esc / H / Enter / ○ / B / × / A：戻る"))
				{
					// The image is presentation art; retain a mouse target on its return hint.
					ImGui::SetNextWindowPos(ImVec2(display.x * .5f, display.y * .95f),
						ImGuiCond_Always, ImVec2(.5f, .5f));
					ImGui::SetNextWindowSize(ImVec2((std::min)(620.f, display.x), 38.f));
					ImGui::Begin("##ControlsGuideClose", nullptr, ImGuiWindowFlags_NoTitleBar |
						ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
						ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
						ImGuiWindowFlags_NoNav);
					if (ImGui::InvisibleButton("##Close", ImGui::GetContentRegionAvail()))
						game->SetControlsHelpVisible(false);
					ImGui::End();
					return;
				}
                ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0,0),display,IM_COL32(0,0,0,165));
                const float width=(std::min)(790.f,(std::max)(display.x-40.f,200.f));
                const auto& style = ImGui::GetStyle();
                const float wrapWidth = width - style.WindowPadding.x * 2.0f;
                const bool sideBySide = wrapWidth >= 650.0f;
                const float columnWidth = sideBySide ? wrapWidth * 0.5f - 2.0f * style.CellPadding.x : wrapWidth;
                const char* keyboard = GameplayControlsText(false);
                const char* controller = GameplayControlsText(true);
                const float keyboardHeight = ImGui::CalcTextSize(keyboard, nullptr, false, columnWidth).y;
                const float controllerHeight = ImGui::CalcTextSize(controller, nullptr, false, columnWidth).y;
                const float deviceHeight = sideBySide ? (std::max)(keyboardHeight, controllerHeight) : keyboardHeight + controllerHeight + ImGui::GetTextLineHeightWithSpacing();
                const float contentHeight = deviceHeight + ImGui::CalcTextSize(GameplayControlsNote, nullptr, false, wrapWidth).y +
                    3.0f * ImGui::GetFrameHeight() + 2.0f * style.WindowPadding.y + 8.0f * style.ItemSpacing.y + 36.0f;
                const float height = (std::min)(contentHeight, (std::max)(display.y - 24.0f, 1.0f));
                ImGui::SetNextWindowPos(ImVec2(display.x*.5f,display.y*.5f),ImGuiCond_Always,ImVec2(.5f,.5f));
                ImGui::SetNextWindowSize(ImVec2(width,height));
                ImGui::Begin("操作方法",nullptr,ImGuiWindowFlags_NoCollapse|
                    ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoNav);
                if (sideBySide)
                {
                    if (ImGui::BeginTable("ControlsByDevice",2,ImGuiTableFlags_SizingStretchSame|ImGuiTableFlags_BordersInnerV))
                    {
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted("キーボード・マウス");
                        ImGui::TextWrapped("%s",keyboard);
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted("コントローラー（PlayStation / Xbox）");
                        ImGui::TextWrapped("%s",controller);
                        ImGui::EndTable();
                    }
                }
                else
                {
                    ImGui::SeparatorText("キーボード・マウス");
                    ImGui::TextWrapped("%s",keyboard);
                    ImGui::SeparatorText("コントローラー（PlayStation / Xbox）");
                    ImGui::TextWrapped("%s",controller);
                }
                ImGui::Separator();
                ImGui::TextWrapped("%s",GameplayControlsNote);
                ImGui::TextWrapped("戻る：%s",GameplayControlsBackHint);
                const char* close = game->IsPauseControlsVisible() ? "ポーズ画面に戻る" : "ゲームを続ける";
                if (ImGui::Button(close,ImVec2(-1,32)))game->SetControlsHelpVisible(false);
                ImGui::End();
                return;
            }

			if (!game->GetTransition().Active() && !game->IsWorldPaused())
				DrawEncounterGuide(drawList, display, *stage, gamepad);
			if (const auto seed = stage->GetRandomDungeonSeed())
			{
				char progress[96]{};
#if defined(_DEBUG)
				std::snprintf(progress, sizeof(progress), RandomDungeonStatusFormat,
					static_cast<unsigned>(*seed), stage->GetDungeonDefeatedEnemyCount(), RandomDungeon::EnemyCount,
					stage->IsDungeonBossRoomOpen() ? BossRoomOpenText : BossRoomClosedText);
#else
				std::snprintf(progress, sizeof(progress), RandomDungeonStatusFormat,
					stage->GetDungeonDefeatedEnemyCount(), RandomDungeon::EnemyCount,
					stage->IsDungeonBossRoomOpen() ? BossRoomOpenText : BossRoomClosedText);
#endif
				ImFont* font = ImGui::GetFont();
				constexpr float fontSize = 15.0f;
				const ImVec2 size = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, progress);
				const ImVec2 progressMax(display.x - 16.0f, 16.0f + size.y + 12.0f);
				const ImVec2 progressMin(progressMax.x - size.x - 20.0f, 16.0f);
				float mapTop = 16.0f;
				if (progressMin.x >= 16.0f && progressMax.y <= display.y)
				{
					drawList->AddRectFilled(progressMin, progressMax, HudPanelColor, 4.0f);
					drawList->AddRect(progressMin, progressMax, HudFrameColor, 4.0f);
					drawList->AddText(font, fontSize, ImVec2(progressMin.x + 10.0f, progressMin.y + 6.0f), HudTextColor, progress);
					mapTop = progressMax.y + 8.0f;
				}
				DrawDungeonMinimap(drawList, display, mapTop, *stage);
			}
			const char* controls = gamepad ? "Options / Menu：ポーズ" : "Esc：ポーズ   H：操作方法";
			if (!g_LegacyGameplayHud)
			{
				if (display.x <= 56.0f || display.y < 40.0f) return;
				ImFont* font = ImGui::GetFont();
				constexpr float fontSize = 15.0f;
				const float wrapWidth = display.x - 52.0f;
				const ImVec2 size = font->CalcTextSizeA(fontSize, FLT_MAX, wrapWidth, controls);
				const ImVec2 panelMax(display.x - 16.0f, display.y - 14.0f);
				const ImVec2 panelMin(panelMax.x - size.x - 20.0f, panelMax.y - size.y - 12.0f);
				drawList->AddRectFilled(panelMin, panelMax, HudPanelColor, 4.0f);
				drawList->AddRect(panelMin, panelMax, HudFrameColor, 4.0f);
				drawList->AddText(font, fontSize, ImVec2(panelMin.x + 10.0f, panelMin.y + 6.0f),
					HudTextColor, controls, nullptr, wrapWidth);
				return;
			}
			const float controlsWidth = (std::min)(740.0f, (std::max)(display.x - 40.0f, 1.0f));
			const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(16.0f, FLT_MAX, controlsWidth, controls);
			const ImVec2 panelMin(display.x - controlsWidth - 30.0f, display.y - size.y - 28.0f);
			drawList->AddRectFilled(panelMin, ImVec2(display.x - 10.0f, display.y - 10.0f),
				IM_COL32(0, 0, 0, 130), 5.0f);
			drawList->AddText(ImGui::GetFont(), 16.0f, ImVec2(panelMin.x + 10.0f, panelMin.y + 9.0f),
				IM_COL32(235, 235, 235, 225), controls, nullptr, controlsWidth);
			return;
		}

		if (stage->GetGameState() == StageGameState::Clear)
		{
			// Leave the fight visible until the actual scene fade. Clear advances automatically.
			const float titleY = display.y * 0.25f;
			DrawCenteredText(drawList, "クリア", titleY + 2.0f, 56.0f, IM_COL32(5, 7, 10, 240));
			DrawCenteredText(drawList, "クリア", titleY, 56.0f, IM_COL32(255, 220, 90, 255));
			return;
		}

		DrawGameOverBanner(drawList, display, stage->GetEndConditionElapsedSec(), true);
		DrawCenteredText(drawList, gamepad ? "× / Aボタン：リトライ" : "ENTER / R：リトライ", display.y * 0.66f, 25.0f, IM_COL32(245, 245, 245, 255));
		DrawCenteredText(drawList, gamepad ? "○ / B または Options / Menu：タイトルへ" : "ESC：タイトルへ", display.y * 0.71f, 21.0f, IM_COL32(205, 205, 205, 245));
	}

	void DrawEnemyHitEffect(ImDrawList* drawList, Enemy& enemy, Camera& camera)
	{
		// Existing fallback spark is not layered over the 3D enemy blood effect.
        // There is no material-specific weapon/world impact path to replace.
        if (GameTuning::BloodImpact().Enabled >= .5f && Game::GetInstance()->GetFirstObject<BloodEffect>()) return;
        if (!enemy.IsHitEffectActive()) return;
		ImVec2 center;
		if (!TryWorldToScreen(enemy.GetLastHitEffectPosition(), camera, center)) return;

		const float rate = enemy.GetHitEffectNormalizedTime();
		const float fade = 1.0f - rate;
		const float baseSize = (std::max)(GameTuning::Action().EnemyHitEffectSizePx, 4.0f) * enemy.GetHitEffectScale();
		const float radius = baseSize * (0.35f + rate * 0.85f);
		const int alpha = static_cast<int>(255.0f * fade);
		const ImU32 hotColor = IM_COL32(255, 245, 175, alpha);
		const ImU32 edgeColor = IM_COL32(255, 105, 25, alpha);
		if (g_HitBurstTextureLoaded && g_HitBurstTexture.GetShaderResourceView())
		{
			// KenneyのCC0スプライトを既存の軽量なスクリーンスペース被弾演出へ重ねる。
			// 1枚描画だけなので、独立したパーティクルシステムや大量DrawCallは増やさない。
			const float halfSize = baseSize * (0.55f + rate * 0.80f);
			drawList->AddImage(
				reinterpret_cast<ImTextureID>(g_HitBurstTexture.GetShaderResourceView()),
				ImVec2(center.x - halfSize, center.y - halfSize),
				ImVec2(center.x + halfSize, center.y + halfSize),
				ImVec2(0.0f, 0.0f),
				ImVec2(1.0f, 1.0f),
				IM_COL32(255, 145, 65, alpha));
		}
		const ImVec2 slashStart(center.x-radius,center.y+radius*0.42f);
        const ImVec2 slashEnd(center.x+radius,center.y-radius*0.42f);
        drawList->AddLine(slashStart,slashEnd,edgeColor,5.0f*fade+1.0f);
        drawList->AddLine(slashStart,slashEnd,hotColor,1.8f*fade+0.5f);
		drawList->AddCircleFilled(center, (std::max)(2.0f, 8.0f * fade), hotColor, 16);
		for (int i = 0; i < 8; ++i)
		{
			const float angle = 2.399963f * static_cast<float>(i) + rate * 0.35f;
			const ImVec2 inner(center.x + std::cos(angle) * radius * 0.35f, center.y + std::sin(angle) * radius * 0.35f);
			const ImVec2 outer(center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius);
			drawList->AddLine(inner, outer, i % 2 == 0 ? hotColor : edgeColor, 2.0f);
		}
	}

	void DrawPlayerFullChargeEffect(ImDrawList* drawList, const Player& player, Camera& camera)
	{
		if (!player.IsFullChargeEffectActive()) return;
		ImVec2 center;
		const DirectX::SimpleMath::Vector3 effectWorldPosition =
			player.GetPosition() + DirectX::SimpleMath::Vector3(0.0f, 2.5f, 0.0f);
		if (!TryWorldToScreen(effectWorldPosition, camera, center)) return;

		const float rate = player.GetFullChargeEffectNormalizedTime();
		const float fade = 1.0f - rate;
		const float scale = (std::max)(GameTuning::Action().FullChargeEffectScale, 8.0f);
		const float pulse = 0.72f + rate * 0.55f;
		const float radius = scale * pulse;
		const int alpha = static_cast<int>(235.0f * fade);
		const ImU32 orange = IM_COL32(255, 112, 12, alpha);
		const ImU32 hotOrange = IM_COL32(255, 205, 70, alpha);
		const ImU32 orangeGlow = IM_COL32(255, 72, 4, static_cast<int>(110.0f * fade));

		if (g_HitBurstTextureLoaded && g_HitBurstTexture.GetShaderResourceView())
		{
			const float halfSize = scale * (0.78f + rate * 0.42f);
			drawList->AddImage(
				reinterpret_cast<ImTextureID>(g_HitBurstTexture.GetShaderResourceView()),
				ImVec2(center.x - halfSize, center.y - halfSize),
				ImVec2(center.x + halfSize, center.y + halfSize),
				ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
				IM_COL32(255, 118, 20, static_cast<int>(190.0f * fade)));
		}
		drawList->AddCircleFilled(center, radius * 0.42f, orangeGlow, 40);
		drawList->AddCircle(center, radius, orange, 40, 4.0f * fade + 1.0f);
		drawList->AddCircle(center, radius * 0.68f, hotOrange, 32, 2.5f * fade + 1.0f);
		for (int i = 0; i < 10; ++i)
		{
			const float angle = DirectX::XM_2PI * static_cast<float>(i) / 10.0f + rate * 0.55f;
			const float innerRadius = radius * 0.48f;
			const ImVec2 inner(
				center.x + std::cos(angle) * innerRadius,
				center.y + std::sin(angle) * innerRadius);
			const ImVec2 outer(
				center.x + std::cos(angle) * radius,
				center.y + std::sin(angle) * radius);
			drawList->AddLine(inner, outer, i % 2 == 0 ? hotOrange : orange, 2.2f);
		}
	}

	void DrawWorldDirectionLine(
		ImDrawList* drawList,
		Camera& camera,
		const DirectX::SimpleMath::Vector3& origin,
		const DirectX::SimpleMath::Vector3& direction,
		float length,
		ImU32 color,
		const char* label)
	{
		// Player位置から方向ベクトルを画面上へ投影する。
		// Camera基準方向とPlayer方向が混ざっていないかを、数値だけでなく線でも確認するための表示。
		if (direction.LengthSquared() <= 0.0001f) return;

		DirectX::SimpleMath::Vector3 normalizedDirection = direction;
		normalizedDirection.y = 0.0f;
		if (normalizedDirection.LengthSquared() <= 0.0001f) return;
		normalizedDirection.Normalize();

		ImVec2 startScreen;
		ImVec2 endScreen;
		const DirectX::SimpleMath::Vector3 start = origin + DirectX::SimpleMath::Vector3(0.0f, 0.35f, 0.0f);
		const DirectX::SimpleMath::Vector3 end = start + normalizedDirection * length;
		if (!TryWorldToScreen(start, camera, startScreen)) return;
		if (!TryWorldToScreen(end, camera, endScreen)) return;

		drawList->AddLine(startScreen, endScreen, color, 2.0f);
		drawList->AddCircleFilled(endScreen, 4.0f, color, 12);
		drawList->AddText(ImVec2(endScreen.x + 5.0f, endScreen.y - 8.0f), color, label);
	}

	void DrawTpsDirectionDebug(ImDrawList* drawList, Player& player, Camera& camera)
	{
		// 通常TPS時の方向関係をまとめて表示する。
		// カメラ回転だけではPlayer Forwardが変わらないことを確認しやすくする。
		const DirectX::SimpleMath::Vector3 origin = player.GetPosition();
		DrawWorldDirectionLine(drawList, camera, origin, camera.GetForwardXZ(), 4.0f, IM_COL32(40, 240, 80, 240), "Camera F");
		DrawWorldDirectionLine(drawList, camera, origin, camera.GetRightXZ(), 3.2f, IM_COL32(80, 160, 255, 240), "Camera R");
		DrawWorldDirectionLine(drawList, camera, origin, player.GetForwardXZ(), 4.6f, IM_COL32(245, 245, 245, 245), "Player F");
		DrawWorldDirectionLine(drawList, camera, origin, player.GetInputDirection(), 3.8f, IM_COL32(255, 220, 60, 245), "Input Target");
		DrawWorldDirectionLine(drawList, camera, origin, player.GetMoveDirection(), 4.3f, IM_COL32(60, 240, 240, 245), "Travel Direction");
		DrawWorldDirectionLine(drawList, camera, origin, player.GetTargetDirection(), 3.2f, IM_COL32(220, 100, 255, 235), "Facing Target");
	}

	void DrawProjectedLine(
		ImDrawList* drawList,
		Camera& camera,
		const DirectX::SimpleMath::Vector3& start,
		const DirectX::SimpleMath::Vector3& end,
		ImU32 color,
		float thickness)
	{
		ImVec2 startScreen;
		ImVec2 endScreen;
		if (!TryWorldToScreen(start, camera, startScreen) || !TryWorldToScreen(end, camera, endScreen)) return;
		drawList->AddLine(startScreen, endScreen, color, thickness);
		drawList->AddCircleFilled(endScreen, 3.5f, color, 10);
	}

	void DrawWorldRadiusCircle(
		ImDrawList* drawList,
		Camera& camera,
		const DirectX::SimpleMath::Vector3& center,
		float radius,
		ImU32 color,
		float thickness)
	{
		if (radius <= 0.0f) return;
		constexpr int segmentCount = 48;
		for (int i = 0; i < segmentCount; ++i)
		{
			const float a0 = DirectX::XM_2PI * static_cast<float>(i) / segmentCount;
			const float a1 = DirectX::XM_2PI * static_cast<float>(i + 1) / segmentCount;
			const DirectX::SimpleMath::Vector3 p0 = center +
				DirectX::SimpleMath::Vector3(std::cos(a0) * radius, 0.08f, std::sin(a0) * radius);
			const DirectX::SimpleMath::Vector3 p1 = center +
				DirectX::SimpleMath::Vector3(std::cos(a1) * radius, 0.08f, std::sin(a1) * radius);
			ImVec2 s0;
			ImVec2 s1;
			if (TryWorldToScreen(p0, camera, s0) && TryWorldToScreen(p1, camera, s1))
				drawList->AddLine(s0, s1, color, thickness);
		}
	}

	void DrawEnemySensorDebug(ImDrawList* drawList, Enemy& enemy, Camera& camera)
	{
		const PlayerActionTuning& action = GameTuning::Action();
		const ImU32 visionColor = enemy.CanSeePlayer() ? IM_COL32(45, 255, 95, 245) : IM_COL32(255, 75, 65, 245);
		DrawProjectedLine(drawList, camera, enemy.GetVisionRayStart(), enemy.GetVisionHitPosition(), visionColor, 2.5f);
		if (enemy.IsVisionOccluded())
			DrawProjectedLine(drawList, camera, enemy.GetVisionHitPosition(), enemy.GetVisionRayEnd(), IM_COL32(255, 75, 65, 100), 1.0f);

		const DirectX::SimpleMath::Vector3 eye = enemy.GetVisionRayStart();
		const DirectX::SimpleMath::Vector3 forward = enemy.GetForwardXZ();
		const float halfAngle = DirectX::XMConvertToRadians(action.EnemyVisionAngleDeg * 0.5f);
		const float cosine = std::cos(halfAngle);
		const float sine = std::sin(halfAngle);
		const DirectX::SimpleMath::Vector3 left(
			forward.x * cosine - forward.z * sine, 0.0f, forward.x * sine + forward.z * cosine);
		const DirectX::SimpleMath::Vector3 right(
			forward.x * cosine + forward.z * sine, 0.0f, -forward.x * sine + forward.z * cosine);
		const float coneLength = (std::max)(action.EnemyVisionDistance, 0.1f);
		DrawProjectedLine(drawList, camera, eye, eye + left * coneLength, IM_COL32(255, 205, 55, 150), 1.2f);
		DrawProjectedLine(drawList, camera, eye, eye + right * coneLength, IM_COL32(255, 205, 55, 150), 1.2f);
		DrawWorldRadiusCircle(drawList, camera, enemy.GetPosition(), action.EnemyVisionDistance,
			IM_COL32(255, 205, 55, 145), 1.3f);
		DrawWorldRadiusCircle(drawList, camera, enemy.GetPosition(),
			(std::max)(action.EnemyForgetPlayerDistance, action.EnemyVisionDistance + 0.5f),
			IM_COL32(205, 105, 255, 170), 1.7f);

		DrawProjectedLine(drawList, camera, enemy.GetGroundRayStart(), enemy.GetGroundRayEnd(),
			enemy.DidGroundRayHit() ? IM_COL32(65, 190, 255, 220) : IM_COL32(255, 80, 80, 220), 2.0f);
	}

	void DrawLastNoiseRadius(ImDrawList* drawList, Camera& camera)
	{
		if (!Game::GetInstance() || !Game::GetInstance()->HasLastNoiseEvent()) return;
		const EnemyNoiseEvent& noise = Game::GetInstance()->GetLastNoiseEvent();
		const float radius = (std::max)(noise.Radius * (std::max)(noise.Loudness, 0.0f), 0.0f);
		if (radius <= 0.0f) return;
		constexpr int segmentCount = 40;
		for (int i = 0; i < segmentCount; ++i)
		{
			const float a0 = DirectX::XM_2PI * static_cast<float>(i) / segmentCount;
			const float a1 = DirectX::XM_2PI * static_cast<float>(i + 1) / segmentCount;
			const DirectX::SimpleMath::Vector3 p0 = noise.Position +
				DirectX::SimpleMath::Vector3(std::cos(a0) * radius, 0.08f, std::sin(a0) * radius);
			const DirectX::SimpleMath::Vector3 p1 = noise.Position +
				DirectX::SimpleMath::Vector3(std::cos(a1) * radius, 0.08f, std::sin(a1) * radius);
			DrawProjectedLine(drawList, camera, p0, p1, IM_COL32(90, 210, 255, 170), 1.5f);
		}
	}

	void DrawLockOnDebug(ImDrawList* drawList, const Player& player, Camera& camera)
	{
		if (!player.IsTargetLocked()) return;
		const ImU32 visibleColor = IM_COL32(60, 255, 130, 235);
		const ImU32 blockedColor = IM_COL32(255, 75, 65, 235);
		if (player.IsLockOnTargetVisible())
		{
			DrawProjectedLine(drawList, camera, player.GetLockOnRayStart(), player.GetLockOnRayEnd(), visibleColor, 2.5f);
			return;
		}
		DrawProjectedLine(drawList, camera, player.GetLockOnRayStart(), player.GetLockOnRayHit(), blockedColor, 2.5f);
		DrawProjectedLine(drawList, camera, player.GetLockOnRayHit(), player.GetLockOnRayEnd(), IM_COL32(255, 75, 65, 80), 1.0f);
	}

	void DrawGameplayHud()
	{
		if (auto* game=Game::GetInstance())
			if (auto* stage=dynamic_cast<Stage1Scene*>(game->GetCurrentScene());
				stage)
			{
				if (stage->GetPlayer() && !stage->GetPlayer()->IsAlive()) return;
				if (stage->IsResultTrial() && stage->GetGameState()==StageGameState::Clear &&
					stage->GetEndConditionElapsedSec()>=PresentationTrial::Current().FadeSec) return;
			}
		Player* player = nullptr;
		Enemy* lockOnEnemy = nullptr;
		Enemy* overheadEnemy = nullptr;
		std::vector<Enemy*> enemies;
		if (Game::GetInstance())
		{
			const std::vector<Player*> players = Game::GetInstance()->GetObjects<Player>();
			if (!players.empty())
			{
				player = players.front();
			}

			enemies = Game::GetInstance()->GetObjects<Enemy>();
		}

		if (!player) return;
		lockOnEnemy = player->GetLockOnTarget();

		const PlayerActionTuning& action = GameTuning::Action();
		const PlayerTuning& playerTuning = GameTuning::Player();
		ImDrawList* drawList = GameTuning::IsOverlayVisible() ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
		Camera* camera = Game::GetInstance() ? Game::GetInstance()->GetCamera() : nullptr;

		// Scene切り替えで破棄されたEnemyの表示履歴を残さない。
		for (auto it = g_EnemyHpBarStates.begin(); it != g_EnemyHpBarStates.end();)
		{
			if (std::find(enemies.begin(), enemies.end(), it->first) == enemies.end())
				it = g_EnemyHpBarStates.erase(it);
			else
				++it;
		}

		float nearestVisibleEnemyDistance = (std::numeric_limits<float>::max)();
		for (Enemy* enemy : enemies)
		{
			if (!enemy) continue;
			EnemyHpBarDebugState& state = g_EnemyHpBarStates[enemy];
			state.Alive = enemy->IsAlive();
			DirectX::SimpleMath::Vector3 toEnemy = enemy->GetPosition() - player->GetPosition();
			toEnemy.y = 0.0f;
			state.Distance = toEnemy.Length();
			state.LineVisible = false;
			state.Occluded = false;
			state.InScreen = false;
			state.HpBarVisible = false;
			state.RayStart = player->GetPosition() + DirectX::SimpleMath::Vector3(
				0.0f, (std::max)(playerTuning.LockOnRayOriginHeight, 0.0f), 0.0f);
			state.RayEnd = enemy->GetPosition() + DirectX::SimpleMath::Vector3(
				0.0f, (std::max)(playerTuning.LockOnRayTargetHeight, 0.0f), 0.0f);
			state.RayHit = state.RayEnd;
			state.RayHitName.clear();

			if (!state.Alive)
			{
				state.DistanceVisible = false;
				continue;
			}

			const float showDistance = (std::max)(playerTuning.EnemyHPDisplayDistance, 0.0f);
			const float hideDistance = (std::max)(playerTuning.EnemyHPHideDistance, showDistance);
			state.DistanceVisible = state.Distance <=
				(state.DistanceVisible ? hideDistance : showDistance);
			if (state.DistanceVisible)
			{
				state.LineVisible = player->IsEnemyVisibleForHud(
					*enemy, &state.RayHit, &state.RayHitName);
				state.Occluded = !state.LineVisible;
			}

			if (camera)
			{
				ImVec2 unusedScreenPosition;
				const DirectX::SimpleMath::Vector3 hpWorldPosition = enemy->GetPosition() +
					DirectX::SimpleMath::Vector3(0.0f, playerTuning.EnemyHPBarHeight * enemy->GetModelSizeMultiplier(), 0.0f);
				state.InScreen = TryWorldToScreenStrict(hpWorldPosition, *camera, unusedScreenPosition);
			}
			state.HpBarVisible = state.DistanceVisible && state.LineVisible && state.InScreen;
			if (state.HpBarVisible && state.Distance < nearestVisibleEnemyDistance)
			{
				nearestVisibleEnemyDistance = state.Distance;
				overheadEnemy = enemy;
			}
		}
		if (lockOnEnemy && lockOnEnemy->IsAlive()) overheadEnemy = lockOnEnemy;

		ImVec2 hudBottom;
		if (g_LegacyGameplayHud)
		{
			DrawTextureGauge(drawList, ImVec2(24.0f, 18.0f), ImVec2(540.0f, 37.5f),
				player->GetHp(), action.MaxHp, g_HpGaugeTexture, g_HpGaugeTextureLoaded,
				IM_COL32(255, 0, 0, 255), "HP");
			DrawTextureGauge(drawList, ImVec2(24.0f, 69.0f), ImVec2(300.0f, 34.5f),
				player->GetStamina(), action.MaxStamina, g_StaminaGaugeTexture, g_StaminaGaugeTextureLoaded,
				IM_COL32(74, 163, 48, 255), "STAMINA");
			if (IsStaminaLow(*player, action))
				drawList->AddText(ImVec2(337.5f, 72.0f), HudLowStaminaLight, "低");
			hudBottom = ImVec2(24.0f, 103.5f);
		}
		else
		{
			hudBottom = DrawCompactPlayerHud(drawList, *player, action);
		}

        const auto& notice=player->GetActionNotice();
        if(player->IsAlive() && notice.Remaining()>0){
            const int alpha=static_cast<int>(255.f*notice.Opacity());
            const ImVec2 point(hudBottom.x, hudBottom.y + (GameTuning::IsOverlayVisible() ? 35.0f : 10.0f));
            const float size=ImGui::GetFontSize();
            drawList->AddText(ImGui::GetFont(),size,ImVec2(point.x+1,point.y+1),IM_COL32(0,0,0,alpha),notice.Text());
            drawList->AddText(ImGui::GetFont(),size,point,IM_COL32(255,199,118,alpha),notice.Text());
        }

        if (GameTuning::IsOverlayVisible() && GameTuning::BodyContact().DebugDraw>=.5f && camera) {
            auto drawBody=[&](const auto& position,float radius,ImU32 color) {
                const float height=GameTuning::BodyContact().Height;
                DrawWorldRadiusCircle(drawList,*camera,position,radius,color,1);
                DrawWorldRadiusCircle(drawList,*camera,position+DirectX::SimpleMath::Vector3(0,height,0),radius,color,1);
                for(int i=0;i<4;++i) {
                    const float a=i*DirectX::XM_PIDIV2;
                    const auto p=position+DirectX::SimpleMath::Vector3(std::cos(a)*radius,0,std::sin(a)*radius);
                    DrawProjectedLine(drawList,*camera,p,p+DirectX::SimpleMath::Vector3(0,height,0),color,1);
                }
            };
            drawBody(player->GetPosition(),GameTuning::BodyContact().PlayerRadius,IM_COL32(70,220,255,230));
            for(auto* enemy:enemies) if(enemy->IsAlive())
                drawBody(enemy->GetPosition(),GameTuning::BodyContact().EnemyRadius,IM_COL32(255,150,50,230));
        }
        // Idle / Attack / Dodgeなどの内部State文字列はF1でDebug画面を開いた時だけ表示する。
		if (GameTuning::IsOverlayVisible())
		{
			drawList->AddText(
				ImVec2(hudBottom.x, hudBottom.y + 7.0f),
				IM_COL32(235, 235, 235, 230),
				ActionStateText(player->GetActionState()));
		}

		if (camera && GameTuning::IsOverlayVisible() && g_AttackAnimationEditor.ShowLegSupport)
		{
			const auto leg=player->GetAttack1LegDebug();
			if(leg.Valid) for(int side=0;side<2;++side)
			{
				const ImU32 color=side==0?IM_COL32(80,220,255,255):IM_COL32(255,150,65,255);
				DrawProjectedLine(drawList,*camera,leg.Hip[side],leg.Knee[side],color,3);
				DrawProjectedLine(drawList,*camera,leg.Knee[side],leg.Ankle[side],color,3);
				DrawProjectedLine(drawList,*camera,leg.Pelvis,leg.Hip[side],IM_COL32(255,240,100,255),2);
				for(auto point:{leg.Hip[side],leg.Knee[side],leg.Ankle[side]})
				{ ImVec2 screen;if(TryWorldToScreen(point,*camera,screen))drawList->AddCircleFilled(screen,4,color); }
			}
		}
		if (GameTuning::IsOverlayVisible() && g_DebugDrawEnabled && camera)
		{
			if (g_MovementDebugEnabled)
			{
				DrawTpsDirectionDebug(drawList, *player, *camera);
				DrawPlayerStateBillboard(drawList, *player, *camera);
			}
			if (g_AttackDebugEnabled) DrawAttackCollisionDebug(drawList, *player, *camera);
			if (g_EnemySensorDebugEnabled && overheadEnemy)
			{
				DrawEnemySensorDebug(drawList, *overheadEnemy, *camera);
				DrawLastNoiseRadius(drawList, *camera);
			}
			if (g_EnemySensorDebugEnabled) DrawLockOnDebug(drawList, *player, *camera);
			if (g_EnemySensorDebugEnabled)
			{
				for (Enemy* enemy : enemies)
				{
					const auto found = g_EnemyHpBarStates.find(enemy);
					if (found == g_EnemyHpBarStates.end() || !found->second.Alive ||
						!found->second.DistanceVisible) continue;
					const EnemyHpBarDebugState& state = found->second;
					const ImU32 rayColor = state.LineVisible ?
						IM_COL32(65, 255, 120, 210) : IM_COL32(255, 75, 65, 220);
					DrawProjectedLine(drawList, *camera, state.RayStart, state.RayHit, rayColor, 1.8f);
					if (state.Occluded)
						DrawProjectedLine(drawList, *camera, state.RayHit, state.RayEnd,
							IM_COL32(255, 75, 65, 80), 1.0f);
				}
			}
		}

		if (camera)
		{
			for (Enemy* enemy : enemies)
			{
				const auto found = g_EnemyHpBarStates.find(enemy);
				if (!enemy || found == g_EnemyHpBarStates.end()) continue;
				const auto& visibility = found->second;
				const bool gatekeeperHealth = player->IsAlive() && enemy->IsGatekeeper() && visibility.Alive && visibility.LineVisible &&
					(enemy->HasAggro() || (enemy == lockOnEnemy && player->IsLockOnTargetVisible())) && DrawGatekeeperHealth(drawList, *enemy);
				if (visibility.HpBarVisible && (!gatekeeperHealth || GameTuning::IsOverlayVisible()))
					DrawEnemyOverheadHp(drawList, *enemy, *camera, !gatekeeperHealth);
			}
		}
		if (camera)
		{
			// 複数敵のどれに命中しても、同じ被弾演出を表示する。
			for (Enemy* enemy : enemies)
			{
				if (enemy) DrawEnemyHitEffect(drawList, *enemy, *camera);
			}
			DrawPlayerFullChargeEffect(drawList, *player, *camera);
		}

        if (lockOnEnemy && camera && lockOnEnemy->IsAlive() && player->IsLockOnTargetVisible())
        {
            auto target = lockOnEnemy->GetPosition() + DirectX::SimpleMath::Vector3(
                0, GameTuning::Camera().LockOnTargetHeight, 0);
            // 胴体の描画姿勢に追従させ、骨を取得できない場合は従来の高さを使う。
            static const std::string chestBone = "mixamorig:Spine2";
            DirectX::SimpleMath::Matrix chest;
            if (const CpuSkinnedMesh* mesh = lockOnEnemy->GetBloodMesh();
                mesh && mesh->GetRenderedBoneModelTransform(chestBone, chest))
            {
                const auto chestWorld = DirectX::SimpleMath::Vector3::Transform(
                    chest.Translation(), lockOnEnemy->GetRenderWorld());
                if (std::isfinite(chestWorld.x) && std::isfinite(chestWorld.y) &&
                    std::isfinite(chestWorld.z))
                {
                    target = chestWorld;
                }
            }
            const auto clip = DirectX::SimpleMath::Vector4::Transform(
                DirectX::SimpleMath::Vector4(target.x,target.y,target.z,1),
                camera->GetViewMatrix() * camera->GetProjectionMatrix());
            if (std::isfinite(clip.x) && std::isfinite(clip.y) && std::isfinite(clip.z) &&
                std::isfinite(clip.w) && clip.w > 0.0001f && clip.z >= 0 && clip.z <= clip.w &&
                std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w)
            {
                const ImVec2 size = ImGui::GetIO().DisplaySize;
                const ImVec2 point((clip.x/clip.w*.5f+.5f)*size.x, (.5f-clip.y/clip.w*.5f)*size.y);
                drawList->AddCircleFilled(point, 4.0f*size.y/1080.0f, IM_COL32(235,35,35,255), 16);
            }
        }
	}

	void ResetLine(const char* id, float& value, float defaultValue)
	{
		// 直前の入力欄と同じ行にResetボタンを置き、項目ごとに初期値へ戻せるようにする。
		ImGui::SameLine();
		if (ImGui::SmallButton(id))
		{
			value = defaultValue;
		}
	}

	// float値1つを編集する共通UI。
	// Dragで調整し、Ctrl+クリックで数値入力し、項目単位で初期値に戻す。
	// 今後ツールを増やす時はこの形を使うと、全項目の操作感をそろえられる。
	void DrawFloatTool(
		const char* label,
		float& value,
		float defaultValue,
		float speed,
		float minValue,
		float maxValue,
		const char* format = "%.3f",
		float labelWidth = 180.0f)
	{
		ImGui::PushID(label);
		if(ImGui::BeginTable("ValueRow",3,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("Name",ImGuiTableColumnFlags_WidthStretch,1.5f);
            ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupColumn("Reset",ImGuiTableColumnFlags_WidthFixed,46.f);
            ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextWrapped("%s",label);
            ImGui::TableSetColumnIndex(1);ImGui::SetNextItemWidth(-FLT_MIN);
            float candidate=value;
            if(ImGui::DragFloat("##Value", &candidate, speed, minValue, maxValue, format,ImGuiSliderFlags_AlwaysClamp) && std::isfinite(candidate))value=std::clamp(candidate,minValue,maxValue);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Ctrl+クリックで数値入力 / 初期値 %.4f",defaultValue);
            ImGui::TableSetColumnIndex(2);if(ImGui::SmallButton("戻す"))value=defaultValue;
            ImGui::EndTable();
        }
		ImGui::PopID();
	}

#if defined(_DEBUG)
#include "QuickTuningPanel.inl"
#endif

	void DrawColorTool(const char* label, DirectX::SimpleMath::Color& value, const DirectX::SimpleMath::Color& defaultValue)
	{
		// 色調整用UI。RGBAを直接触れるので、ライトや背景色の雰囲気をその場で詰められる。
		ImGui::PushID(label);
		ImGui::TextUnformatted(label);
		ImGui::SameLine(180.0f);
		float color[4] = { value.x, value.y, value.z, value.w };
		ImGui::SetNextItemWidth(260.0f);
		if (ImGui::ColorEdit4("RGBA", color, ImGuiColorEditFlags_Float))
		{
			value = DirectX::SimpleMath::Color(color[0], color[1], color[2], color[3]);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("初期化"))
		{
			value = defaultValue;
		}
		ImGui::PopID();
	}

	void DrawDirectionTool(DirectX::SimpleMath::Vector4& value, const DirectX::SimpleMath::Vector4& defaultValue)
	{
		// 平行光源の向きをXYZで調整するUI。wは方向ライトなので0固定にする。
		ImGui::PushID("LightDirection");
		ImGui::TextUnformatted("光の方向");
		ImGui::SameLine(180.0f);
		float dir[3] = { value.x, value.y, value.z };
		ImGui::SetNextItemWidth(260.0f);
		if (ImGui::DragFloat3("XYZ", dir, 0.01f, -1.0f, 1.0f, "%.3f"))
		{
			value = DirectX::SimpleMath::Vector4(dir[0], dir[1], dir[2], 0.0f);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("初期化"))
		{
			value = defaultValue;
		}
		ImGui::PopID();
	}

	void DrawDisplaySection()
	{
		if (!ImGui::CollapsingHeader("画面表示", ImGuiTreeNodeFlags_DefaultOpen)) return;
		bool fullscreen = Application::IsFullscreen();
		if (ImGui::Checkbox("フルスクリーン (F11 / Alt+Enter)", &fullscreen))
		{
			Application::SetFullscreen(fullscreen);
		}
		ImGui::Checkbox("従来のHUDで表示（比較用）", &g_LegacyGameplayHud);
#if defined(_DEBUG)
		ImGui::Checkbox("ランダムダンジョンのミニマップを表示", &g_ShowDungeonMinimap);
#endif
		ImGui::Text("表示サイズ: %u x %u", Application::GetWidth(), Application::GetHeight());
		ImGui::TextUnformatted("F11 または Alt+Enter でも切り替えられます。");
	}

	void DrawFileSection()
	{
		static std::string combinedFileMessage;
		// Debugで調整した値を外部ファイルへ保存/読み込みするための操作欄。
		// ここに処理を集め、PlayerやCameraがファイル保存を直接知らないようにする。
		if (!ImGui::CollapsingHeader("調整値の保存・読込", ImGuiTreeNodeFlags_DefaultOpen)) return;

		ImGui::Text("保存先: %s", GameTuning::GetTuningFilePath());
		ImGui::TextWrapped("配置の保存先: %s", StageObjectEditor::GetSaveFilePath().c_str());
		ImGui::TextWrapped("保存・読込は調整値とステージ配置の両方が対象です（追加した松明・天井の高さを含む）。");
		if (ImGui::Button("調整値を保存##SaveTuning"))
		{
			const auto result = EditorPersistence::SaveAll();
			if(result.Tuning)PlannerTuning::MarkSaved();
			combinedFileMessage = result.Succeeded() ? "保存完了：調整値とステージ配置" :
				std::string("保存が完了していません：調整値=") + (result.Tuning ? "成功" : "失敗") +
				" / ステージ配置=" + (result.Layout ? "成功" : "失敗");
		}
		ImGui::SameLine();
		if (ImGui::Button("保存値を読込##LoadTuning"))
		{
			const auto result = EditorPersistence::LoadAll();
			if(result.Tuning)PlannerTuning::MarkSaved();
			combinedFileMessage = result.Succeeded() ? "読込完了：調整値とステージ配置" :
				std::string("読込結果：調整値=") + (result.Tuning ? "成功" : "未読込") +
				" / ステージ配置=" + (result.Layout ? "成功" : "未読込（詳細は下記）");
		}
		ImGui::SameLine();
		if (ImGui::Button("調整値を初期値へ##ResetAllTuning"))
		{
			GameTuning::InitDefaults();
			combinedFileMessage = "調整値を初期化しました。ステージ配置は変更していません。";
		}
		if (!combinedFileMessage.empty()) ImGui::TextWrapped("%s", combinedFileMessage.c_str());
		ImGui::TextWrapped("%s", GameTuning::GetLastFileMessage());
		ImGui::TextWrapped("配置: %s", StageObjectEditor::GetLastFileMessage());
	}

	void DrawAudioSection()
	{
		if (!ImGui::CollapsingHeader("オーディオ", ImGuiTreeNodeFlags_DefaultOpen)) return;
		AudioTuning& tuning = GameTuning::Audio();
		const AudioTuning defaults{};
		DrawFloatTool("BGM音量", tuning.BgmVolume, defaults.BgmVolume, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("プレイヤー攻撃SE音量", tuning.PlayerAttackSeVolume, defaults.PlayerAttackSeVolume, 0.01f, 0.0f, 1.5f, "%.2f");
		DrawFloatTool("敵攻撃SE音量", tuning.EnemyAttackSeVolume, defaults.EnemyAttackSeVolume, 0.01f, 0.0f, 1.5f, "%.2f");
		DrawFloatTool("攻撃SEピッチ", tuning.AttackSePitch, defaults.AttackSePitch, 0.01f, 0.5f, 2.0f, "%.2f");
		DrawFloatTool("回避SE音量", tuning.DodgeSeVolume, defaults.DodgeSeVolume, 0.01f, 0.0f, 1.5f, "%.2f");
		DrawFloatTool("回避SEピッチ", tuning.DodgeSePitch, defaults.DodgeSePitch, 0.01f, 0.5f, 2.0f, "%.2f");
		DrawFloatTool("回避SEタイミング", tuning.DodgeSeNormalizedTime, defaults.DodgeSeNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		ImGui::TextUnformatted("回避SEは入力時ではなく、回避FBXの設定位置を跨いだ瞬間に1回だけ再生します。");
	}

	void DrawControllerSection()
	{
		ControllerTuning& tuning = GameTuning::Controller();
		const ControllerTuning defaults{};
		const DirectX::XMFLOAT2 rawLeft = Input::GetRawLeftAnalogStick();
		const DirectX::XMFLOAT2 rawRight = Input::GetRawRightAnalogStick();
		const DirectX::XMFLOAT2 left = Input::GetLeftAnalogStick();
		const DirectX::XMFLOAT2 right = Input::GetRightAnalogStick();
		Camera* camera = Game::GetInstance() ? Game::GetInstance()->GetCamera() : nullptr;
		const float rawLeftMagnitude = std::clamp(std::sqrt(rawLeft.x * rawLeft.x + rawLeft.y * rawLeft.y), 0.0f, 1.0f);
		const float rawRightMagnitude = std::clamp(std::sqrt(rawRight.x * rawRight.x + rawRight.y * rawRight.y), 0.0f, 1.0f);

		ImGui::Text("接続             : %s", Input::IsControllerConnected() ? "あり" : "なし");
		ImGui::Text("デバイス         : %s", Input::GetControllerDeviceName());
		ImGui::Text("入力API          : %s", Input::GetControllerBackendName());
		ImGui::Text("最終入力         : %s", Input::GetLastInputDeviceName());
		ImGui::SeparatorText("操作方法（PlayStation / Xbox）");
		ImGui::TextWrapped("%s", GameplayControlsText(true));
		ImGui::Text("走り開始：左スティック %.0f%%以上 / 歩きへ戻る：%.0f%%未満",
			tuning.RunEnterThreshold * 100.0f, tuning.RunExitThreshold * 100.0f);
		ImGui::TextWrapped("左スティックの倒し具合は方向と歩き・走りの選択に使います。移動速度とモーションの速さはキーボードと同じ二段階です。");
		ImGui::TextWrapped("決定：× / A、戻る：○ / B。調整画面：Create / View（キーボードはF1）。ゲーム中はOptions / Menuでポーズ画面を開きます。");
		if (ImGui::TreeNode("キーボード・マウスの操作方法"))
		{
			ImGui::TextWrapped("%s", GameplayControlsText(false));
			ImGui::TextWrapped("決定：Enter / 調整画面：F1 / フルスクリーン切替：F11またはAlt＋Enter。");
			ImGui::TreePop();
		}
		ImGui::SeparatorText("スティック・トリガーの現在値");
		ImGui::Text("左スティック生値: X %+0.3f  Y %+0.3f  入力量 %.3f", rawLeft.x, rawLeft.y, rawLeftMagnitude);
		ImGui::Text("左スティック補正後: X %+0.3f  Y %+0.3f  入力量 %.3f", left.x, left.y, Input::GetLeftStickMagnitude());
		ImGui::Text("左スティック無反応域: %.3f", tuning.LeftStickDeadZone);
		ImGui::Text("右スティック生値: X %+0.3f  Y %+0.3f  入力量 %.3f", rawRight.x, rawRight.y, rawRightMagnitude);
		ImGui::Text("右スティック補正後: X %+0.3f  Y %+0.3f  入力量 %.3f", right.x, right.y, Input::GetRightStickMagnitude());
		ImGui::Text("右スティック無反応域: %.3f", tuning.RightStickDeadZone);
		ImGui::Text("L2 / R2         : %.3f / %.3f", Input::GetLeftTrigger(), Input::GetRightTrigger());

		ImGui::SeparatorText("押されているボタン");
		ImGui::Text("×:%d ○:%d □:%d △:%d  L1:%d R1:%d",
			Input::GetButtonPress(XINPUT_A), Input::GetButtonPress(XINPUT_B),
			Input::GetButtonPress(XINPUT_X), Input::GetButtonPress(XINPUT_Y),
			Input::GetButtonPress(XINPUT_LEFT_SHOULDER), Input::GetButtonPress(XINPUT_RIGHT_SHOULDER));
		ImGui::Text("方向キー 上:%d 下:%d 左:%d 右:%d  L3:%d R3:%d 作成:%d オプション:%d",
			Input::GetButtonPress(XINPUT_UP), Input::GetButtonPress(XINPUT_DOWN),
			Input::GetButtonPress(XINPUT_LEFT), Input::GetButtonPress(XINPUT_RIGHT),
			Input::GetButtonPress(XINPUT_LEFT_THUMB), Input::GetButtonPress(XINPUT_RIGHT_THUMB),
			Input::GetButtonPress(XINPUT_BACK), Input::GetButtonPress(XINPUT_START));

		ImGui::SeparatorText("ゲームへ渡される最終入力");
		ImGui::Text("移動入力（カメラ基準）: X %+0.3f  Z %+0.3f", left.x, left.y);
		ImGui::Text("カメラの横回転入力: %+0.3f", right.x);
		ImGui::Text("カメラの縦回転入力: %+0.3f", right.y);
		ImGui::Text("現在のカメラ角度（横/縦）: %.2f / %.2f 度",
			camera ? DirectX::XMConvertToDegrees(camera->GetYaw()) : 0.0f,
			camera ? DirectX::XMConvertToDegrees(camera->GetPitch()) : 0.0f);
		ImGui::Text("攻撃:%d 回避:%d ジャンプ:%d ロック:%d 決定:%d 戻る:%d",
			Input::IsAttackPressed(), Input::IsDodgePressed(), Input::IsJumpPressed(),
			Input::IsLockOnPressed(), Input::IsConfirmPressed(), Input::IsCancelPressed());
		ImGui::TextWrapped("調整画面の操作中はゲームパッドの戦闘入力を止め、ImGui操作へ渡します。ゲーム本体の更新は停止しません。");
		ImGui::SeparatorText("デバッグ描画ショートカット");
		ImGui::TextWrapped("L2＋方向キー：下=全体、上=移動・速度・状態、左=攻撃判定、右=敵の視界・接地Ray");
		ImGui::Checkbox("デバッグ描画 全体", &g_DebugDrawEnabled);
		ImGui::Checkbox("移動・速度・状態", &g_MovementDebugEnabled);
		ImGui::Checkbox("攻撃判定", &g_AttackDebugEnabled);
		ImGui::Checkbox("敵の視界・接地Ray", &g_EnemySensorDebugEnabled);

		ImGui::SeparatorText("コントローラー調整");
		DrawFloatTool("左スティック デッドゾーン", tuning.LeftStickDeadZone, defaults.LeftStickDeadZone, 0.01f, 0.0f, 0.30f, "%.2f");
		DrawFloatTool("右スティック デッドゾーン", tuning.RightStickDeadZone, defaults.RightStickDeadZone, 0.01f, 0.0f, 0.30f, "%.2f");
		DrawFloatTool("走り開始しきい値", tuning.RunEnterThreshold, defaults.RunEnterThreshold, 0.01f, 0.10f, 1.0f, "%.2f");
		DrawFloatTool("走り終了しきい値", tuning.RunExitThreshold, defaults.RunExitThreshold, 0.01f, 0.0f, 0.99f, "%.2f");
		tuning.RunExitThreshold = (std::min)(tuning.RunExitThreshold, tuning.RunEnterThreshold - 0.01f);
		bool invertCameraY = tuning.InvertCameraY >= 0.5f;
		if (ImGui::Checkbox("カメラ上下反転", &invertCameraY))
		{
			tuning.InvertCameraY = invertCameraY ? 1.0f : 0.0f;
		}
		DrawFloatTool("振動の強さ", tuning.RumblePower, defaults.RumblePower, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("振動の長さ [フレーム]", tuning.RumbleFrames, defaults.RumbleFrames, 1.0f, 0.0f, 60.0f, "%.0f");
		if (ImGui::Button("振動テスト##TestRumble"))
		{
			Input::SetVibration(static_cast<int>(tuning.RumbleFrames), tuning.RumblePower);
		}
		ImGui::SameLine();
		if (ImGui::Button("コントローラーを初期値へ##ResetController"))
		{
			tuning = defaults;
		}
	}

	Player* FindDebugPlayer()
	{
		// Debug UI内で同じPlayer検索を書き散らさないための共通取得。
		if (!Game::GetInstance()) return nullptr;

		const std::vector<Player*> players = Game::GetInstance()->GetObjects<Player>();
		return players.empty() ? nullptr : players.front();
	}

	AnimationPhaseTuning* FindAnimationPhaseTuning(AnimationTuning& tuning, const std::string& clipName)
	{
		if (clipName == "Idle") return &tuning.IdlePhase;
		if (clipName == "Walk") return &tuning.WalkPhase;
		if (clipName == "Run") return &tuning.RunPhase;
		if (clipName == "Jump") return &tuning.JumpPhase;
		if (clipName == "Attack01") return &tuning.Attack1Phase;
		if (clipName == "Attack02") return &tuning.Attack2Phase;
		if (clipName == "Attack03") return &tuning.Attack3Phase;
		if (clipName == "Step") return &tuning.StepPhase;
		if (clipName.rfind("Dodge", 0) == 0) return &tuning.DodgePhase;
		if (clipName == "Hit" || clipName == "HitReaction") return &tuning.HitPhase;
		if (clipName == "Death") return &tuning.DeathPhase;
		return nullptr;
	}

	const AnimationPhaseTuning* FindAnimationPhaseTuning(const AnimationTuning& tuning, const std::string& clipName)
	{
		return FindAnimationPhaseTuning(const_cast<AnimationTuning&>(tuning), clipName);
	}

	void DrawVector3Line(const char* label, const DirectX::SimpleMath::Vector3& value)
	{
		// 移動方向や速度を同じ書式で表示するための小さな共通表示。
		ImGui::Text("%-24s %.3f, %.3f, %.3f", label, value.x, value.y, value.z);
	}

	const char* CurrentActionPhaseText(const Player& player)
	{
		// 現在Stateから、Timelineで見せるフェーズ名へ変換する。
		switch (player.GetActionState())
		{
		case PlayerActionState::Attack1Anticipation:
			return player.GetChargeAttackPhase() == ChargeAttackPhase::None
				? "Raise"
				: player.GetChargeAttackPhaseName();
		case PlayerActionState::Attack2Anticipation:
		case PlayerActionState::Attack3Anticipation:
			return "予備動作";
		case PlayerActionState::Attack1Active:
		case PlayerActionState::Attack2Active:
		case PlayerActionState::Attack3Active:
			return "振り";
		case PlayerActionState::Attack1Recovery:
		case PlayerActionState::Attack2Recovery:
		case PlayerActionState::Attack3Recovery:
			return "FollowThrough / Recovery";
		case PlayerActionState::DodgeRecovery:
			return player.IsInvincibleFrame() ? "無敵中の移動" : "硬直";
		case PlayerActionState::HitReaction:
			return "Hit Reaction";
		case PlayerActionState::Idle:
		default:
			if (player.GetJumpState() != PlayerJumpState::Grounded) return player.GetJumpPhaseName();
			return player.GetCurrentSpeed() > 0.05f ? "Move" : "Idle";
		}
	}

	void DrawSegmentedTimeline(
		const char* label,
		const char* const* phaseNames,
		const float* phaseDurations,
		int phaseCount,
		float normalizedTime,
		int activePhaseIndex)
	{
		// フェーズごとの長さが一目で分かる横長Timeline。
		// 色だけに頼らず、各区間へ名前も重ねて表示する。
		ImGui::TextUnformatted(label);

		const ImVec2 start = ImGui::GetCursorScreenPos();
		const float width = (std::max)(320.0f, ImGui::GetContentRegionAvail().x);
		const float height = 28.0f;
		float totalDuration = 0.0f;
		for (int i = 0; i < phaseCount; ++i)
		{
			totalDuration += (std::max)(phaseDurations[i], 0.001f);
		}

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		float x = start.x;
		for (int i = 0; i < phaseCount; ++i)
		{
			const float segmentWidth = width * ((std::max)(phaseDurations[i], 0.001f) / totalDuration);
			const ImVec2 minPos(x, start.y);
			const ImVec2 maxPos(x + segmentWidth, start.y + height);
			const bool active = i == activePhaseIndex;
			const ImU32 fillColor = active ? IM_COL32(210, 90, 50, 235) : IM_COL32(60, 70, 85, 220);
			const ImU32 borderColor = active ? IM_COL32(255, 230, 140, 255) : IM_COL32(130, 140, 155, 180);
			drawList->AddRectFilled(minPos, maxPos, fillColor, 3.0f);
			drawList->AddRect(minPos, maxPos, borderColor, 3.0f);
			drawList->AddText(ImVec2(minPos.x + 5.0f, minPos.y + 6.0f), IM_COL32(245, 245, 245, 255), phaseNames[i]);
			x += segmentWidth;
		}

		const float markerX = start.x + width * std::clamp(normalizedTime, 0.0f, 1.0f);
		drawList->AddLine(ImVec2(markerX, start.y - 5.0f), ImVec2(markerX, start.y + height + 8.0f), IM_COL32(255, 255, 255, 255), 2.0f);
		drawList->AddText(ImVec2(markerX + 4.0f, start.y + height + 2.0f), IM_COL32(255, 255, 255, 255), "NOW");
		ImGui::Dummy(ImVec2(width, height + 22.0f));
	}

	void DrawCurrentAnimationPhaseTimeline(const Player& player)
	{
		const std::string clipName = player.GetCurrentAnimationClipName();
		const AnimationPhaseTuning* phase = FindAnimationPhaseTuning(GameTuning::Animation(), clipName);
		if (!phase) return;

		const float aEnd = std::clamp(phase->AEnd, 0.01f, 0.97f);
		const float bEnd = std::clamp(phase->BEnd, aEnd + 0.01f, 0.99f);
		const float normalized = player.GetAnimationNormalizedTime();
		const float ranges[] = { aEnd, bEnd - aEnd, 1.0f - bEnd };
		const char* genericNames[] = { "Phase A", "Phase B", "Phase C" };
		const char* attackNames[] = { "予備動作", "振り", "硬直" };
		const char* jumpNames[] = { "Preparation", "Airborne", "Landing" };
		const char* dodgeNames[] = { "開始", "移動", "硬直" };
		const char* const* names = genericNames;
		if (clipName.rfind("Attack", 0) == 0) names = attackNames;
		else if (clipName == "Jump") names = jumpNames;
		else if (clipName.rfind("Dodge", 0) == 0 || clipName == "Step") names = dodgeNames;
		const int activePhase = normalized < aEnd ? 0 : normalized < bEnd ? 1 : 2;
		DrawSegmentedTimeline("Current Animation Phase", names, ranges, 3, normalized, activePhase);
		if (clipName.rfind("Attack", 0) == 0)
		{
			ImGui::TextUnformatted("攻撃姿勢は本編の時間軸から直接取得します。再生時間のずれは蓄積しません。");
			return;
		}

		const float phaseSpeeds[] =
		{
			std::clamp(phase->ASpeed, 0.10f, 4.0f),
			std::clamp(phase->BSpeed, 0.10f, 4.0f),
			std::clamp(phase->CSpeed, 0.10f, 4.0f)
		};
		const float normalizer = ranges[0] / phaseSpeeds[0] + ranges[1] / phaseSpeeds[1] + ranges[2] / phaseSpeeds[2];
		const float phaseMultiplier = (std::max)(player.GetAnimationPhaseSpeedMultiplier(), 0.001f);
		const float baseRate = player.GetAnimationPlaybackRate() / phaseMultiplier;
		float phaseSeconds[3]{};
		if (baseRate > 0.001f)
		{
			for (int i = 0; i < 3; ++i)
			{
				phaseSeconds[i] = player.GetAnimationDurationSeconds() * ranges[i] /
				(baseRate * phaseSpeeds[i] * normalizer);
			}
		}
		ImGui::Text("A %.3f-%.3f  speed %.2f  duration %.3f sec", 0.0f, aEnd, phaseSpeeds[0], phaseSeconds[0]);
		ImGui::Text("B %.3f-%.3f  speed %.2f  duration %.3f sec", aEnd, bEnd, phaseSpeeds[1], phaseSeconds[1]);
		ImGui::Text("C %.3f-%.3f  speed %.2f  duration %.3f sec", bEnd, 1.0f, phaseSpeeds[2], phaseSeconds[2]);
	}

	void DrawTimelineSection()
	{
		// 攻撃・回避・ジャンプの現在段階を見えるようにするTimeline。
		// アニメーション本実装後は、この表示にアニメーションイベントを追加していく。
		if (!ImGui::CollapsingHeader("プレイヤー攻撃タイムライン", ImGuiTreeNodeFlags_DefaultOpen)) return;

		Player* player = FindDebugPlayer();

		if (!player)
		{
			ImGui::TextUnformatted("プレイヤーがこのシーンにいません。");
			return;
		}

		const int currentFrame = player->GetActionFrame();
		const int totalFrames = player->GetActionTotalFrames();
		float normalized = player->GetActionNormalizedTime();
		ImGui::Text("現在の行動: %s", player->GetActionName());
		ImGui::Text("現在の区間: %s", CurrentActionPhaseText(*player));
		ImGui::Text("フレーム: %d / %d", currentFrame, totalFrames);
		ImGui::Text("時刻: %.3f / %.3f 秒", currentFrame / 60.0f, totalFrames / 60.0f);
		ImGui::Text("進行率: %.3f", normalized);
		DrawCurrentAnimationPhaseTimeline(*player);

		const PlayerActionTuning& action = GameTuning::Action();
		const int attackStep = player->GetAttackStep();
		const float attackAnticipation = attackStep == 2 ? action.Attack2AnticipationSec :
			attackStep == 3 ? action.Attack3AnticipationSec :
			(std::max)(action.Attack1RaiseSec, action.Attack1ChargeSec);
		const float attackActive = attackStep == 2 ? action.Attack2ActiveSec :
			attackStep == 3 ? action.Attack3ActiveSec : action.AttackActiveSec;
		const float attackRecovery = player->GetEffectiveAttackRecoverySeconds(attackStep);
		if (attackStep == 1)
		{
			ImGui::Text("溜め時間: %.3f / %.3f 秒",
				player->GetCurrentChargeTimeSec(), action.Attack1ChargeSec);
			ImGui::Text("溜め区間: %s", player->GetChargeAttackPhaseName());
			ImGui::Text("溜め率: %.1f%% / 威力 %.3f / ダメージ倍率 %.3f",
				player->GetAttackChargeRatio() * 100.0f,
				player->GetAttackChargePowerRatio(),
				player->GetCurrentAttackDamageMultiplier());
			ImGui::Text("最大溜め / 演出: %s / %s",
				player->IsCurrentAttackFullCharged() ? "YES" : "NO",
				player->IsFullChargeEffectActive() ? "ACTIVE" : "OFF");
			ImGui::ProgressBar(player->GetAttackChargeRatio(), ImVec2(-1.0f, 0.0f), "右クリックで溜め");
			const char* attack1Phases[] = { "構え", "溜め", "振り下ろし", "硬直" };
			const float attack1Durations[] =
			{
				action.Attack1RaiseSec,
				(std::max)(action.Attack1ChargeSec - action.Attack1RaiseSec, 0.001f),
				action.AttackActiveSec,
				attackRecovery
			};
			int attack1ActiveIndex = -1;
			if (player->GetActionState() == PlayerActionState::Attack1Anticipation)
			{
				attack1ActiveIndex = player->GetChargeAttackPhase() == ChargeAttackPhase::ChargeHold ? 1 : 0;
			}
			else if (player->GetActionState() == PlayerActionState::Attack1Active)
				attack1ActiveIndex = 2;
			else if (player->GetActionState() == PlayerActionState::Attack1Recovery)
				attack1ActiveIndex = 3;
			DrawSegmentedTimeline("Attack1", attack1Phases, attack1Durations, 4, normalized, attack1ActiveIndex);
		}
		else
		{
			const char* attackPhases[] = { "予備動作", "振り", "硬直" };
			const float attackDurations[] = { attackAnticipation, attackActive, attackRecovery };
			int attackActiveIndex = -1;
			if (player->GetActionState() == PlayerActionState::Attack2Anticipation ||
				player->GetActionState() == PlayerActionState::Attack3Anticipation)
				attackActiveIndex = 0;
			else if (player->IsAttackActiveFrame())
				attackActiveIndex = 1;
			else if (player->GetActionState() == PlayerActionState::Attack2Recovery ||
				player->GetActionState() == PlayerActionState::Attack3Recovery)
				attackActiveIndex = 2;
			DrawSegmentedTimeline("Attack", attackPhases, attackDurations, 3, normalized, attackActiveIndex);
		}

		const char* dodgePhases[] = { "開始", "加速", "移動", "減速", "硬直" };
		const float dodgeDurations[] =
		{
			0.04f,
			action.DodgeDurationSec * 0.25f,
			action.DodgeDurationSec * 0.50f,
			action.DodgeDurationSec * 0.25f,
			action.DodgeRecoverySec
		};
		const int dodgeActiveIndex = player->IsDodging()
			? (player->GetDodgeNormalizedTime() < 0.25f ? 1 :
				player->GetDodgeNormalizedTime() < 0.75f ? 2 :
				player->GetDodgeNormalizedTime() < 1.0f ? 3 : 4)
			: -1;
		DrawSegmentedTimeline("Dodge", dodgePhases, dodgeDurations, 5, player->IsDodging() ? player->GetDodgeNormalizedTime() : 0.0f, dodgeActiveIndex);

		const AnimationTuning& animation = GameTuning::Animation();
		const PlayerTuning& playerTuning = GameTuning::Player();
		const float halfAirSec = (std::max)(playerTuning.JumpPower, 0.1f) /
			(std::max)(playerTuning.Gravity, 0.1f);
		const char* jumpPhases[] = { "Prepare", "Ascending", "Apex", "Falling", "Landing" };
		const float jumpDurations[] =
		{
			animation.JumpPrepareSec,
			halfAirSec * 0.90f,
			halfAirSec * 0.20f,
			halfAirSec * 0.90f,
			animation.JumpLandingSec
		};
		int jumpActiveIndex = -1;
		if (player->GetJumpState() == PlayerJumpState::Prepare)
		{
			jumpActiveIndex = 0;
		}
		else if (player->GetJumpState() == PlayerJumpState::Airborne)
		{
			const float verticalVelocity = player->GetVerticalVelocity();
			jumpActiveIndex = verticalVelocity > 0.08f ? 1 : verticalVelocity > -0.08f ? 2 : 3;
		}
		else if (player->GetJumpState() == PlayerJumpState::Landing)
		{
			jumpActiveIndex = 4;
		}
		DrawSegmentedTimeline("Jump", jumpPhases, jumpDurations, 5, player->GetJumpNormalizedTime(), jumpActiveIndex);

		ImGui::Separator();
		ImGui::Text("剣の掃引判定: %s", player->IsAttackHitWindowActive() ? "ON" : "OFF");
		ImGui::Text("攻撃移動の曲線値: %.3f", player->GetAttackMoveValue());
		ImGui::Text("攻撃移動の速度: %.3f",
			player->GetCurrentAttackMoveTargetDistance() * player->GetAttackMoveValue());
		ImGui::Text("攻撃移動の合計: %.3f / %.3f",
			player->GetCurrentAttackMoveDistance(), player->GetCurrentAttackMoveTargetDistance());
		ImGui::Text("回避の無敵: %s", player->IsInvincibleFrame() ? "YES" : "NO");
		ImGui::Text("回避の進行率: %.3f", player->GetDodgeNormalizedTime());
		ImGui::Text("段差の時間軸: 未接続");
		ImGui::Text("被弾リアクション: %s", player->GetActionState() == PlayerActionState::HitReaction ? "再生中" : "待機中");
		if (ImGui::Button("被弾から待機を試す") && player->GetActionState() == PlayerActionState::Idle)
		{
			player->TriggerDebugHitReaction();
		}
		ImGui::Text("コンボ入力の予約: %s", player->IsComboInputBuffered() ? "あり" : "なし");
		ImGui::Text("コンボ受付 / 実行: %.2f - %.2f / 硬直の終わり",
			player->GetCurrentComboAcceptStartRate(),
			player->GetCurrentComboAcceptEndRate());
		ImGui::Text("回避の無敵時間: %.2f - %.2f 秒", action.DodgeInvincibleStartSec, action.DodgeInvincibleEndSec);
	}

	void DrawModelPbrTarget(const char* label, ModelPbrTarget target)
	{
		if (!ImGui::BeginTabItem(label)) return;
		auto& tuning = GameTuning::ModelPbr(target);
		constexpr ModelPbrTuning defaults{};
		bool enabled = tuning.Enabled >= 0.5f;
		if (ImGui::Checkbox("PBRを有効にする", &enabled))
			tuning.Enabled = enabled ? 1.0f : 0.0f;

		ImGui::BeginDisabled(!enabled);
		DrawFloatTool("粗さの補正", tuning.RoughnessOffset, defaults.RoughnessOffset,
			0.01f, -1.0f, 1.0f, "%+.2f");
		DrawFloatTool("金属度の補正", tuning.MetallicOffset, defaults.MetallicOffset,
			0.01f, -1.0f, 1.0f, "%+.2f");
		DrawFloatTool("PBR環境光の倍率", tuning.AmbientFactor, defaults.AmbientFactor,
			0.01f, 0.0f, 1.0f, "%.2f");
		ImGui::EndDisabled();
		if (ImGui::Button("この対象を初期値に戻す"))
			tuning = defaults;
		ImGui::EndTabItem();
	}

	void DrawModelPbrSection()
	{
		if (ImGui::Button("PBR設定を保存")) GameTuning::SaveModelPbr();
		ImGui::SameLine();
		if (ImGui::Button("PBR設定を再読込")) GameTuning::LoadModelPbr();
		const char* message = GameTuning::GetLastModelPbrFileMessage();
		if (*message) ImGui::TextWrapped("%s", message);

		if (ImGui::BeginTabBar("ModelPbrTargets"))
		{
			DrawModelPbrTarget("プレイヤーの鎧", ModelPbrTarget::PlayerArmor);
			DrawModelPbrTarget("敵の鎧", ModelPbrTarget::EnemyArmor);
			DrawModelPbrTarget("剣", ModelPbrTarget::Sword);
			ImGui::EndTabBar();
		}
		ImGui::TextWrapped("粗さと金属度の補正は元の材質値に加算します。剣の設定はプレイヤーと敵で共通です。");
	}

	void DrawPlayerSection()
	{
		// Playerの動きと見た目に関わる値をまとめたセクション。
		PlayerTuning& playerTuning = GameTuning::Player();
		const PlayerTuning defaults{};

		if (!ImGui::CollapsingHeader("プレイヤー", ImGuiTreeNodeFlags_DefaultOpen)) return;

		Player* playerObject = nullptr;
		if (Game::GetInstance())
		{
			const std::vector<Player*> players = Game::GetInstance()->GetObjects<Player>();
			if (!players.empty()) playerObject = players.front();
		}

		if (playerObject)
		{
			// 現在の移動状態を数値で見える化する。
			// 見た目の重さと実際の速度変化を照らし合わせながら調整するための表示。
			const DirectX::SimpleMath::Vector3 velocity = playerObject->GetMoveVelocity();
			const DirectX::SimpleMath::Vector3 acceleration = playerObject->GetMoveAcceleration();
			const DirectX::SimpleMath::Vector3 currentDirection = playerObject->GetForwardXZ();
			const DirectX::SimpleMath::Vector3 inputDirection = playerObject->GetInputDirection();
			const DirectX::SimpleMath::Vector3 targetDirection = playerObject->GetTargetDirection();
			const DirectX::SimpleMath::Vector3 targetVelocity = playerObject->GetTargetVelocity();
			const DirectX::SimpleMath::Vector3 playerPosition = playerObject->GetPosition();
			const DirectX::SimpleMath::Vector3 modelPosition = playerObject->GetModelPosition();
			const DirectX::SimpleMath::Vector3 rootBonePosition = playerObject->GetRootBonePosition();
			const AnimationPhaseTuning* currentPhase = FindAnimationPhaseTuning(
				GameTuning::Animation(), playerObject->GetCurrentAnimationClipName());

			Stage1Scene* stage = Game::GetInstance()
				? dynamic_cast<Stage1Scene*>(Game::GetInstance()->GetCurrentScene())
				: nullptr;
			ImGui::Text("ゲーム状態: %s", stage ? stage->GetGameStateName() : "ステージ外");
			ImGui::Text("座標 X/Z/Y: %.0f / %.0f / %.1f",
				playerPosition.x, playerPosition.z, playerPosition.y);
			if (stage)
			{
				ImGui::Text("生存中の敵: %zu / %zu",
					stage->GetAliveEnemyCount(), stage->GetEnemyCount());
				ImGui::Text("確定した剣命中の通知: %u", stage->GetObservedSwordHits());
			}
			ImGui::Text("プレイヤーの状態: %s", ActionStateText(playerObject->GetActionState()));
			ImGui::Text("対象ロック [E]: %s", playerObject->IsTargetLocked() ? "LOCKED" : "OFF");
			ImGui::Text("対象との距離・角度: %.2f / %.1f 度",
				playerObject->GetTargetLockDistance(), playerObject->GetTargetLockViewAngleDegrees());
			ImGui::Text("対象との高低差: %.2f", playerObject->GetTargetLockHeightDifference());
			ImGui::Text("ロック開始・解除距離: %.2f / %.2f",
				playerTuning.TargetAcquireDistance, playerTuning.TargetBreakDistance);
			ImGui::Text("許容する高低差: %.2f", playerTuning.LockOnMaxHeightDifference);
			ImGui::Text("ロックオン状態: %s", playerObject->GetLockOnStateName());
			ImGui::Text("対象の参照先: %p", static_cast<void*>(playerObject->GetLockOnTarget()));
			ImGui::TextUnformatted("対象選択: E / R3 による手動のみ");
			ImGui::Text("プレイヤーから見える: %s", playerObject->IsLockOnTargetVisible() ? "YES" : "NO");
			ImGui::Text("対象が画面内にいる: %s", playerObject->IsLockOnTargetInCamera() ? "YES" : "NO");
			ImGui::Text("対象がカメラの前にいる: %s", playerObject->IsLockOnTargetInFrontOfCamera() ? "YES" : "NO");
			ImGui::Text("遮蔽されている: %s", playerObject->IsLockOnTargetOccluded() ? "YES" : "NO");
			ImGui::Text("遮蔽経過時間: %.3f / %.3f 秒",
				playerObject->GetLockOnOcclusionElapsedSeconds(),
				playerTuning.LockOnOcclusionGraceTime);
			ImGui::Text("ロックオン評価値: %.3f（小さいほど優先）", playerObject->GetLockOnScore());
			ImGui::Text("移動速度: %.3f → %.3f / 歩き %.3f / 走り %.3f",
				playerObject->GetCurrentSpeed(), playerObject->GetTargetVelocity().Length(),
				playerTuning.WalkSpeed, playerTuning.RunSpeed);
			ImGui::Text("移動加速度: 歩き %.3f / 走り %.3f / ロック中は通常速度",
				playerTuning.WalkAcceleration, playerTuning.RunAcceleration);
			bool targetHpBarVisible = false;
			const auto targetHpState = g_EnemyHpBarStates.find(playerObject->GetLockOnTarget());
			if (targetHpState != g_EnemyHpBarStates.end())
				targetHpBarVisible = targetHpState->second.HpBarVisible;
			ImGui::Text("対象のHPバー: %s", targetHpBarVisible ? "表示" : "非表示");
			ImGui::Text("ロック判定が当たった対象: %s",
				playerObject->GetLockOnRayHitName().empty() ? "None" : playerObject->GetLockOnRayHitName().c_str());
			ImGui::Text("現在のモーション: %s", playerObject->GetCurrentAnimationClipName());
			ImGui::Text("前のモーション: %s", playerObject->GetPreviousAnimationClipName());
			ImGui::Text("アニメーションメッシュ: %s", playerObject->IsAnimationMeshEnabled() ? "CPUスキニング" : "静的モデルで代替");
			ImGui::Text("モーション時刻: %.2f / %.2f 秒",
				playerObject->GetAnimationTimeSeconds(),
				playerObject->GetAnimationDurationSeconds());
			ImGui::Text("再生倍率: %.3f", playerObject->GetAnimationPlaybackRate());
			ImGui::Text("モーション進行率・区間: %.3f / %s",
				playerObject->GetAnimationNormalizedTime(),
				playerObject->GetAnimationPhaseName());
			ImGui::Text("区間速度倍率: %.3f", playerObject->GetAnimationPhaseSpeedMultiplier());
			if (currentPhase)
			{
				const float aEnd = std::clamp(currentPhase->AEnd, 0.01f, 0.97f);
				const float bEnd = std::clamp(currentPhase->BEnd, aEnd + 0.01f, 0.99f);
				ImGui::Text("区間A: 0.000 - %.3f", aEnd);
				ImGui::Text("区間B: %.3f - %.3f", aEnd, bEnd);
				ImGui::Text("区間C: %.3f - 1.000", bEnd);
			}
			ImGui::Text("行動の進行率: %.3f", playerObject->GetActionNormalizedTime());
			ImGui::Text("攻撃の移動量: %.3f / %.3f",
				playerObject->GetCurrentAttackMoveDistance(),
				playerObject->GetCurrentAttackMoveTargetDistance());
			ImGui::Text("コンボ段数・攻撃番号: %d / %d", playerObject->GetComboStage(), playerObject->GetAttackStep());
			const bool hasNextComboAttack = playerObject->GetNextComboAttack() != 0;
			if (hasNextComboAttack)
				ImGui::Text("コンボ受付・実行: %.2f - %.2f / %.2f",
					playerObject->GetCurrentComboAcceptStartRate(),
					playerObject->GetCurrentComboAcceptEndRate(),
					playerObject->GetCurrentComboTransitionRate());
			const bool comboWindowOpen = hasNextComboAttack &&
				playerObject->GetActionNormalizedTime() >= playerObject->GetCurrentComboAcceptStartRate() &&
				playerObject->GetActionNormalizedTime() <= playerObject->GetCurrentComboAcceptEndRate();
			ImGui::Text("コンボ受付中: %s", comboWindowOpen ? "YES" : "NO");
			ImGui::Text("次の攻撃を予約中: %s", playerObject->IsComboInputBuffered() ? "YES" : "NO");
			ImGui::Text("攻撃区間・移動量: %s / %.3f", CurrentActionPhaseText(*playerObject), playerObject->GetAttackMoveValue());
			ImGui::Text("モーション補間: %.2f / %.3f 秒",
				playerObject->GetAnimationBlendRate(),
				playerObject->GetAnimationBlendDurationSeconds());
			ImGui::Text("クロスフェード方式: %s", playerObject->GetAnimationCrossFadeMethodName());
			ImGui::Text("スキニング方式: %d", playerObject->GetAnimationSkinningMatrixMode());
			ImGui::Text("骨・チャンネル: 骨%zu本 / 対応%zu / %zu",
				playerObject->GetAnimationBoneCount(),
				playerObject->GetAnimationClipMatchedChannelCount(),
				playerObject->GetAnimationClipChannelCount());
			ImGui::Text("モデル・形状: %s / 頂点%zu / 添字%zu",
				playerObject->GetAnimationModelKindName(),
				playerObject->GetAnimationVertexCount(),
				playerObject->GetAnimationIndexCount());
			ImGui::Text("部品・材質・テクスチャ: %zu / %zu / %zu",
				playerObject->GetAnimationSubsetCount(),
				playerObject->GetAnimationMaterialCount(),
				playerObject->GetAnimationTextureCount());
			ImGui::Text("姿勢を描画可能: %s", playerObject->IsAnimationPoseDrawable() ? "YES" : "NO");
			ImGui::Text("基本姿勢に代替: %s", playerObject->DidAnimationUseBasePoseFallback() ? "YES" : "NO");
			ImGui::Text("姿勢の範囲: 基本 %.2f / 変形後 %.2f / 中心移動 %.2f",
				playerObject->GetAnimationBaseDiagonal(),
				playerObject->GetAnimationSkinnedDiagonal(),
				playerObject->GetAnimationCenterMove());
			ImGui::Text("速度: %.3f", playerObject->GetCurrentSpeed());
			ImGui::Text("速度XYZ: %.3f, %.3f, %.3f", velocity.x, velocity.y, velocity.z);
			const DirectX::SimpleMath::Vector3 velocityDirection = playerObject->GetVelocityDirection();
			ImGui::Text("進行方向: %.3f, %.3f, %.3f",
				velocityDirection.x, velocityDirection.y, velocityDirection.z);
			ImGui::Text("目標速度XYZ: %.3f, %.3f, %.3f", targetVelocity.x, targetVelocity.y, targetVelocity.z);
			ImGui::Text("加速度XYZ: %.3f, %.3f, %.3f", acceleration.x, acceleration.y, acceleration.z);
			ImGui::Text("入力と速度の角度差: %.1f 度", playerObject->GetInputVelocityAngleDegrees());
			ImGui::Text("身体の向きと入力の角度差: %.1f 度", playerObject->GetFacingInputAngleDegrees());
			ImGui::Text("現在の旋回速度: %.2f rad/s（%.1f 度/秒）",
				playerObject->GetCurrentTurnSpeed(),
				DirectX::XMConvertToDegrees(playerObject->GetCurrentTurnSpeed()));
			ImGui::Text("後ろへの振り向き: %s", playerObject->IsReverseTurn() ? "動作中" : "停止中");
			ImGui::Text("加速・減速: %.2f / %.2f",
				playerObject->GetCurrentAccelerationRate(), playerObject->GetCurrentDecelerationRate());
			ImGui::Text("移動入力量: %.3f", playerObject->GetMoveInputMagnitude());
			ImGui::Text("移動開始・停止: %s / %s",
				playerObject->IsMovementStarting() ? "ACTIVE" : "OFF",
				playerObject->IsMovementStopping() ? "ACTIVE" : "OFF");
			ImGui::Text("前回の開始: 目標 %.2f / 50%% %.3f / 90%% %.3f 秒",
				playerObject->GetStartTargetSpeed(),
				playerObject->GetStartHalfSpeedSeconds(),
				playerObject->GetStartNinetySpeedSeconds());
			ImGui::Text("前回の停止: 開始 %.2f / 50%% %.3f / 完了 %.3f 秒",
				playerObject->GetStopStartSpeed(),
				playerObject->GetStopHalfSpeedSeconds(),
				playerObject->GetStopCompleteSeconds());
			ImGui::Text("前回の逆方向転換: 開始速度 %.2f / 最低速度 %.2f",
				playerObject->GetReverseTurnStartSpeed(), playerObject->GetReverseTurnMinimumSpeed());
			ImGui::Text("前回の逆方向転換: 経過 %.3f / 向き変更 %.3f / 再加速 %.3f 秒",
				playerObject->GetReverseTurnElapsedSeconds(),
				playerObject->GetReverseTurnFacingCompleteSeconds(),
				playerObject->GetReverseTurnReacceleratedSeconds());
			ImGui::Text("接地中: %s", playerObject->IsGrounded() ? "YES" : "NO");
			ImGui::Text("垂直速度: %.3f", playerObject->GetVerticalVelocity());
			ImGui::Text("ジャンプ区間: %s", playerObject->GetJumpPhaseName());
			ImGui::Text("ジャンプ進行率: %.3f", playerObject->GetJumpNormalizedTime());
			ImGui::Text("ジャンプ離地位置: %.3f", GameTuning::Animation().JumpPhase.AEnd);
			ImGui::Text("ジャンプモーション時刻: %.3f 秒", playerObject->GetAnimationTimeSeconds());
			ImGui::Text("着地速度: %.3f", playerObject->GetLastLandingSpeed());
			ImGui::Text("プレイヤー座標: %.3f, %.3f, %.3f", playerPosition.x, playerPosition.y, playerPosition.z);
			ImGui::Text("モデル座標: %.3f, %.3f, %.3f", modelPosition.x, modelPosition.y, modelPosition.z);
			ImGui::Text("ルート骨（%s）: %.3f, %.3f, %.3f", playerObject->GetRootBoneName(), rootBonePosition.x, rootBonePosition.y, rootBonePosition.z);
			const DirectX::SimpleMath::Vector3 rootLocal = playerObject->GetRootBoneModelLocalPosition();
			ImGui::Text("ルート骨のローカル座標: %.3f, %.3f, %.3f", rootLocal.x, rootLocal.y, rootLocal.z);
			ImGui::Text("モデルと本体の位置差: %.4f", (modelPosition - playerPosition).Length());
			ImGui::Text("ルート骨の水平位置差: %.4f", DirectX::SimpleMath::Vector2(rootBonePosition.x - playerPosition.x, rootBonePosition.z - playerPosition.z).Length());
			ImGui::Text("現在の向き: %.3f, %.3f, %.3f", currentDirection.x, currentDirection.y, currentDirection.z);
			ImGui::Text("入力方向: %.3f, %.3f, %.3f", inputDirection.x, inputDirection.y, inputDirection.z);
			ImGui::Text("目標方向: %.3f, %.3f, %.3f", targetDirection.x, targetDirection.y, targetDirection.z);
			const DirectX::SimpleMath::Vector3 cameraForward = playerObject->GetDebugCameraForward();
			ImGui::Text("カメラの前方: %.3f, %.3f, %.3f", cameraForward.x, cameraForward.y, cameraForward.z);
			ImGui::Text("プレイヤーの前方: %.3f, %.3f, %.3f", currentDirection.x, currentDirection.y, currentDirection.z);
			ImGui::Text("旋回角度: %.1f 度", playerObject->GetTurnAngleDegrees());
			ImGui::Text("走行入力: %s", playerObject->IsRunInput() ? "YES" : "NO");
			ImGui::Text("ステップ・回避: %s", playerObject->IsDodging() ? "回避中" : "なし");
			const DirectX::SimpleMath::Vector3 hitAway = playerObject->GetLastHitAwayDirection();
			ImGui::Text("被弾時に離れる方向: %.3f, %.3f, %.3f", hitAway.x, hitAway.y, hitAway.z);
			ImGui::Separator();
		}

		ImGui::SeparatorText("移動調整");
		DrawFloatTool("歩行速度", playerTuning.WalkSpeed, defaults.WalkSpeed, 0.1f, 0.1f, 80.0f);
		DrawFloatTool("走行速度", playerTuning.RunSpeed, defaults.RunSpeed, 0.1f, 0.1f, 120.0f);
		ImGui::TextWrapped("移動速度は入力量に即応し、進行方向は目標入力へ短時間で追従します。体の旋回は独立して調整できます。");
		DrawFloatTool("進行方向の追従率 [1/s]",playerTuning.MoveDirectionFollowRate,defaults.MoveDirectionFollowRate,.1f,0.1f,60.f,"%.1f");
		DrawFloatTool("通常移動中の体の旋回 [rad/s]",playerTuning.MoveFacingTurnSpeed,defaults.MoveFacingTurnSpeed,.1f,.1f,60.f,"%.1f");
		ImGui::TextDisabled("攻撃予備動作中は向きを固定し、振り始めに最後の入力方向へ向きます。");
		DrawFloatTool("歩行中の向き直り [rad/s]",playerTuning.TurnSpeedWalk,defaults.TurnSpeedWalk,.05f,.1f,30.f);
		DrawFloatTool("走行中の向き直り [rad/s]",playerTuning.TurnSpeedRun,defaults.TurnSpeedRun,.05f,.1f,30.f);
		DrawFloatTool("待機時の向き直り [rad/s]",playerTuning.TurnSpeedIdle,defaults.TurnSpeedIdle,.05f,.1f,30.f);
		ImGui::TextDisabled("体の向きだけを調整します。移動速度や停止距離への慣性はありません。");
		ImGui::SeparatorText("接地追従");
		DrawFloatTool("接地Ray開始高さ", playerTuning.GroundRayStartHeight, defaults.GroundRayStartHeight, 0.05f, 0.01f, 20.0f, "%.2f");
		DrawFloatTool("接地Ray長さ", playerTuning.GroundRayLength, defaults.GroundRayLength, 0.05f, 0.01f, 50.0f, "%.2f");
		DrawFloatTool("地面追従速度 (0=即時)", playerTuning.GroundFollowSpeed, defaults.GroundFollowSpeed, 0.1f, 0.0f, 100.0f, "%.2f");
		if (ImGui::Button("移動・接地だけ初期値へ##ResetMovement"))
		{
			playerTuning.WalkSpeed = defaults.WalkSpeed;
			playerTuning.RunSpeed = defaults.RunSpeed;
			playerTuning.WalkAcceleration = defaults.WalkAcceleration;
			playerTuning.RunAcceleration = defaults.RunAcceleration;
			playerTuning.WalkDeceleration = defaults.WalkDeceleration;
			playerTuning.RunDeceleration = defaults.RunDeceleration;
			playerTuning.StartInitialAccelerationScale = defaults.StartInitialAccelerationScale;
			playerTuning.StartHighSpeedAccelerationScale = defaults.StartHighSpeedAccelerationScale;
			playerTuning.StopHighSpeedDecelerationScale = defaults.StopHighSpeedDecelerationScale;
			playerTuning.StopLowSpeedDecelerationScale = defaults.StopLowSpeedDecelerationScale;
			playerTuning.RunAnimationEnterSpeedRatio = defaults.RunAnimationEnterSpeedRatio;
			playerTuning.RunAnimationExitSpeedRatio = defaults.RunAnimationExitSpeedRatio;
			playerTuning.StopSpeedThreshold = defaults.StopSpeedThreshold;
			playerTuning.TurnSpeedIdle = defaults.TurnSpeedIdle;
			playerTuning.TurnSpeedWalk = defaults.TurnSpeedWalk;
			playerTuning.TurnSpeedRun = defaults.TurnSpeedRun;
			playerTuning.MoveDirectionFollowRate = defaults.MoveDirectionFollowRate;
			playerTuning.MoveFacingTurnSpeed = defaults.MoveFacingTurnSpeed;
			playerTuning.AttackFacingTurnSpeed = defaults.AttackFacingTurnSpeed;
			playerTuning.DirectionChangeInertia = defaults.DirectionChangeInertia;
			playerTuning.DirectionChangeDecelerationScale = defaults.DirectionChangeDecelerationScale;
			playerTuning.RunCurveTurnResponsiveness = defaults.RunCurveTurnResponsiveness;
			playerTuning.ReverseTurnEnterAngleDeg = defaults.ReverseTurnEnterAngleDeg;
			playerTuning.ReverseTurnExitAngleDeg = defaults.ReverseTurnExitAngleDeg;
			playerTuning.ReverseTurnDecelerationScale = defaults.ReverseTurnDecelerationScale;
			playerTuning.ReverseTurnReleaseSpeedRatio = defaults.ReverseTurnReleaseSpeedRatio;
			playerTuning.ReverseTurnSpeedScale = defaults.ReverseTurnSpeedScale;
			playerTuning.GroundRayStartHeight = defaults.GroundRayStartHeight;
			playerTuning.GroundRayLength = defaults.GroundRayLength;
			playerTuning.GroundFollowSpeed = defaults.GroundFollowSpeed;
		}
		int playerModel = std::clamp(static_cast<int>(playerTuning.UseTemporaryPlayerModel), 0, 2);
		if (ImGui::Combo("プレイヤーモデル", &playerModel, "以前のモデル（メイン）\0旧仮Hunter（67ボーン）\0新規Hunter v02（専用アニメーション）\0"))
			playerTuning.UseTemporaryPlayerModel = static_cast<float>(playerModel);
		ImGui::TextUnformatted("選択すると即座に切り替わります。保存すると次回起動時にも反映されます。");
		bool showSword = playerTuning.ShowSwordModel >= 0.5f;
        if(playerModel==0)
        {
              int source=playerTuning.AnimationSourceMode>=.5f?1:0;
              if(ImGui::Combo("アニメーション素材の版",&source,"現在のアニメーション\0 10月10日のアニメーション（保存版）\0"))playerTuning.AnimationSourceMode=static_cast<float>(source);
              ImGui::TextDisabled("10/10は保存版のまま固定。攻撃1・2の新しい調整は「現在のアニメーション」に反映します。");
              ImGui::TextWrapped("攻撃・回避など既存動作の素材だけを切り替えます。追加したガード・反撃・後退は両方に残り、移動処理・カメラ・明るさは変わりません。");
              ImGui::TextDisabled("攻撃・回避・ガードの終了後に反映します。設定の保存で次回も同じ版になります。");
              if(!PlayerAnimationProfile::HistoricalReady())ImGui::TextColored(ImVec4(1,.5f,.2f,1),"10/10の保存素材が不足しています。現在版を維持します。");
              if(auto* player=Game::GetInstance()->GetFirstObject<Player>())ImGui::Text("実読込の版: %s",player->GetLoadedAnimationSourceMode()?"10/10保存素材":"現在版");
            bool motions=playerTuning.UseMainMotionSet>=.5f;
            if(ImGui::Checkbox("メイン用制作モーション（再開時に反映）",&motions))playerTuning.UseMainMotionSet=motions?1.f:0.f;
            bool turns=playerTuning.UseMainTurnMotions>=.5f;
            if(ImGui::Checkbox("停止ロック旋回の試作（再開時に読込）",&turns))playerTuning.UseMainTurnMotions=turns?1.f:0.f;
            ImGui::TextDisabled("停止中の約90/180度だけ。操作入力で即中断。初期値は無効です。");
            if(auto* player=Game::GetInstance()->GetFirstObject<Player>())
            {
                ImGui::Text("実読込モーション: %s",player->UsesMainMotionSet()?"制作版":"従来版");
                ImGui::TextWrapped("FBX: %s",player->GetAnimationSourcePath().c_str());
            }
            ImGui::TextDisabled("オフで元のFBXへ戻ります。ガード素材と防御判定は別です。");
            auto& defense=PlayerDefense::Settings();
            ImGui::Checkbox("防御試作を有効（メイン骨格・F / L1）",&defense.Enabled);
            ImGui::SliderFloat("ジャスト受付 [秒]",&defense.JustWindow,.03f,.25f,"%.3f");
            ImGui::SliderFloat("ガード再受付間隔 [秒]",&defense.RearmSec,.15f,.60f,"%.3f");
            ImGui::SliderFloat("通常防御スタミナ消費",&defense.BlockCost,0,30);
            ImGui::SliderFloat("弾き成功スタミナ消費",&defense.JustCost,0,15);
            ImGui::SliderFloat("パリィ成功姿勢の表示時間 [秒]", &PlayerDefense::ParryCueSec(), .04f, .25f, "%.3f");
            ImGui::SliderFloat("パリィから自動2段目への補間 [秒]", &PlayerDefense::ParryBlendSec(), .02f, .20f, "%.3f");
            ImGui::SliderFloat("パリィ後の専用攻撃①の追加猶予 [秒]", &PlayerDefense::ParryRiseDelaySec(), 0.f, 3.f, "%.2f");
            ImGui::TextWrapped("敵が起き上がるまでの追加時間です。増やすと専用攻撃①を狙える時間が長くなります。通常敵は現在の膝つきに、ボスは次のパリィから反映します。");
            ImGui::TextWrapped("自動攻撃②が終わった後、パリィした敵の3.5以内で新しく攻撃を押すと専用攻撃①になります。押しっぱなしでは発動しません。");
            if(auto* player=Game::GetInstance()->GetFirstObject<Player>()){
                const char* riposteState=player->IsParryRipostePlaying()?"専用攻撃①を再生中":
                    player->IsParryFollowUpPlaying()?"自動攻撃②を再生中":
                    player->IsParryRiposteReady()?"専用攻撃①を受付中":
                    player->GetAttackStep()==1?"通常攻撃①を再生中（専用ではない）":"専用攻撃①は受付外";
                ImGui::Text("パリィ後の攻撃状態: %s",riposteState);
            }
            ImGui::TextWrapped("パリィ成功後は2段目が自動で出ます。当たるとHPを減らさず、相手の姿勢を崩します。");
            if(playerTuning.ShowSwordModel<.5f)ImGui::TextDisabled("剣の表示はOFFです。防御の見た目を確認する場合は下の剣表示をONにしてください。");
            ImGui::SliderFloat("ガード時の被ダメージ比率",&defense.ChipRatio,0,1);
            ImGui::SliderFloat("防御可能な正面範囲 [cos角度]",&defense.FrontDot,0,1,"%.2f");
            ImGui::TextDisabled("調整値は上部の全体保存・再読込に含まれます。元の移動モーションのまま防御できます。");
            if (ImGui::Button("防御試作値を初期化"))
            {
                defense = PlayerDefense::Tuning{};
                PlayerDefense::ParryCueSec() = PlayerDefense::DefaultParryCueSec;
                PlayerDefense::ParryBlendSec() = PlayerDefense::DefaultParryBlendSec;
                PlayerDefense::ParryRiseDelaySec() = PlayerDefense::DefaultParryRiseDelaySec;
            }
            if(ImGui::TreeNode("剣の接触・ガード反応（試作）")){
                auto& contact=WeaponContact::Settings();
                ImGui::Checkbox("壁で剣を弾く",&contact.WallsEnabled);
                ImGui::Checkbox("接触点の火花",&contact.SparksEnabled);
                ImGui::Checkbox("腕の衝撃IK",&contact.ArmIKEnabled);
                ImGui::SliderFloat("剣の接触半径 [ゲーム距離]",&contact.Radius,0,.12f,"%.3f");
                ImGui::SliderFloat("弾かれ硬直 [秒]",&contact.RecoilSec,.16f,.65f,"%.3f");
                ImGui::Checkbox("接触直前の攻撃を高速で逆再生",&contact.ReverseEnabled);
                ImGui::SliderFloat("逆再生にかける時間 [秒]",&contact.ReverseSec,.04f,.25f,"%.3f");
                ImGui::SliderFloat("巻き戻す動作の長さ [秒]",&contact.ReverseLookbackSec,.04f,.25f,"%.3f");
                ImGui::TextDisabled("初期値: 直前0.16秒を約0.10秒で戻し減速。足腰は接触姿勢を保持。硬直時間の75%%以内で再生します。");
                ImGui::SliderFloat("火花の広がり",&contact.SparkScale,0,2,"%.2f");
                ImGui::SliderFloat("火花の量",&contact.SparkAmount,0,4,"%.1f 倍");
                ImGui::SeparatorText("火花の発火タイミング");
                ImGui::TextDisabled("0秒は接触と同時。判定・ダメージ・パリィ受付は変わりません。");
                ImGui::SliderFloat("壁接触から火花まで [秒]",&contact.WallSparkDelaySec,0,.5f,"%.3f");
                ImGui::SliderFloat("通常ガードから火花まで [秒]",&contact.GuardSparkDelaySec,0,.5f,"%.3f");
                ImGui::SliderFloat("パリィ成功から火花まで [秒]",&contact.ParrySparkDelaySec,0,.5f,"%.3f");
                ImGui::SliderFloat("パリィ追撃から火花まで [秒]",&contact.FollowUpSparkDelaySec,0,.5f,"%.3f");
                ImGui::SliderFloat("火花の表示時間倍率",&contact.SparkLifeScale,.1f,3.f,"%.2f");
                ImGui::SliderFloat("腕の押し戻し [ゲーム距離]",&contact.ArmPush,0,.2f,"%.3f");
                if(ImGui::Button("接触試作値を初期化"))contact=WeaponContact::Tuning{};
                ImGui::TextWrapped("現行メインの剣だけ対応。床・天井は弾かれ対象外。OFFで新しい壁反応を止めます。既に開始した反応は終了します。上部の全体保存・再読込で調整値を保存できます。");
                ImGui::TreePop();
            }
            ImGui::TextDisabled("制作版の歩行周期は移動速度に同期します。工房の倍率は確認用です。");
        }
		if (ImGui::Checkbox("剣のモデルを表示", &showSword))
			playerTuning.ShowSwordModel = showSword ? 1.0f : 0.0f;
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("剣の見た目だけを切り替えます。握り姿勢と攻撃判定は維持します。\n調整値を保存すると、次回起動時もこの状態になります。");
		ImGui::SameLine();
		if (ImGui::SmallButton("表示に戻す##SwordVisibility"))
			playerTuning.ShowSwordModel = defaults.ShowSwordModel;
		if (playerModel == 2)
			ImGui::TextUnformatted("Hunter v02: 専用Scale 3.2 / 移動周期は実速度同期 / 攻撃区間 0.34-0.66");
		DrawFloatTool("モデルの拡大率", playerTuning.ModelScale, defaults.ModelScale, 0.05f, 0.1f, 30.0f);
		DrawFloatTool("アニメーションモデルの拡大率", playerTuning.AnimatedModelScale, defaults.AnimatedModelScale, 0.001f, 0.001f, 3.0f, "%.3f");
		DrawFloatTool("アニメーションモデルを使用", playerTuning.UseAnimatedModel, defaults.UseAnimatedModel, 1.0f, 0.0f, 1.0f, "%.0f");
		DrawFloatTool("スキニング行列の方式", playerTuning.SkinningMatrixMode, defaults.SkinningMatrixMode, 1.0f, 0.0f, 11.0f, "%.0f");
		DrawFloatTool("ジャンプ力", playerTuning.JumpPower, defaults.JumpPower, 0.1f, 1.0f, 40.0f, "%.2f");
		DrawFloatTool("重力", playerTuning.Gravity, defaults.Gravity, 0.1f, 1.0f, 100.0f, "%.2f");
		DrawFloatTool("モデルの上下角補正", playerTuning.ModelPitchOffsetDeg, defaults.ModelPitchOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		DrawFloatTool("モデルの左右角補正", playerTuning.ModelYawOffsetDeg, defaults.ModelYawOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		DrawFloatTool("モデルの傾き補正", playerTuning.ModelRollOffsetDeg, defaults.ModelRollOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		DrawFloatTool("アニメーションの上下角補正", playerTuning.AnimatedModelPitchOffsetDeg, defaults.AnimatedModelPitchOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		DrawFloatTool("アニメーションの左右角補正", playerTuning.AnimatedModelYawOffsetDeg, defaults.AnimatedModelYawOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		DrawFloatTool("アニメーションの傾き補正", playerTuning.AnimatedModelRollOffsetDeg, defaults.AnimatedModelRollOffsetDeg, 0.5f, -180.0f, 180.0f, "%.1f");
		ImGui::SeparatorText("ロックオン [E / R3]");
		ImGui::TextUnformatted("自動ロックオン：無効（E / R3を押した時だけ対象を検索）");
		DrawFloatTool("ロック開始距離", playerTuning.TargetAcquireDistance, defaults.TargetAcquireDistance, 0.1f, 1.0f, 100.0f, "%.1f");
		DrawFloatTool("ロック解除距離", playerTuning.TargetBreakDistance, defaults.TargetBreakDistance, 0.1f, 1.0f, 150.0f, "%.1f");
		DrawFloatTool("同距離候補のCamera優先角度", playerTuning.TargetAcquireAngleDeg, defaults.TargetAcquireAngleDeg, 0.5f, 1.0f, 179.0f, "%.1f");
		DrawFloatTool("敵方向への旋回速度", playerTuning.TargetFacingSpeed, defaults.TargetFacingSpeed, 0.1f, 0.1f, 40.0f, "%.1f");
		ImGui::TextUnformatted("ロック中の移動速度倍率：1.00固定（通常時と同じ）");
		DrawFloatTool("ロック開始時の最大高さ差", playerTuning.LockOnMaxHeightDifference, defaults.LockOnMaxHeightDifference, 0.1f, 0.0f, 50.0f, "%.1f");
		DrawFloatTool("Player側LockOn Ray高さ", playerTuning.LockOnRayOriginHeight, defaults.LockOnRayOriginHeight, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("壁越し保持時間", playerTuning.LockOnOcclusionGraceTime, defaults.LockOnOcclusionGraceTime, 0.05f, 0.0f, 5.0f, "%.2f 秒");
		DrawFloatTool("ロックRay対象高さ", playerTuning.LockOnRayTargetHeight, defaults.LockOnRayTargetHeight, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("敵HPバー表示距離", playerTuning.EnemyHPDisplayDistance, defaults.EnemyHPDisplayDistance, 0.1f, 0.0f, 150.0f, "%.1f");
		DrawFloatTool("敵HPバー非表示距離", playerTuning.EnemyHPHideDistance, defaults.EnemyHPHideDistance, 0.1f, 0.0f, 160.0f, "%.1f");
		playerTuning.EnemyHPHideDistance = (std::max)(
			playerTuning.EnemyHPHideDistance, playerTuning.EnemyHPDisplayDistance + 0.1f);
		DrawFloatTool("敵HPバー高さ", playerTuning.EnemyHPBarHeight, defaults.EnemyHPBarHeight, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("敵HPバーサイズ", playerTuning.EnemyHPBarScale, defaults.EnemyHPBarScale, 0.01f, 0.2f, 4.0f, "%.2f");
		if (ImGui::Button("ロックオンだけ初期値へ##ResetLockOnPlayer"))
		{
			playerTuning.TargetAcquireDistance = defaults.TargetAcquireDistance;
			playerTuning.TargetBreakDistance = defaults.TargetBreakDistance;
			playerTuning.TargetAcquireAngleDeg = defaults.TargetAcquireAngleDeg;
			playerTuning.TargetFacingSpeed = defaults.TargetFacingSpeed;
			playerTuning.LockOnMaxHeightDifference = defaults.LockOnMaxHeightDifference;
			playerTuning.LockOnRayOriginHeight = defaults.LockOnRayOriginHeight;
			playerTuning.LockOnOcclusionGraceTime = defaults.LockOnOcclusionGraceTime;
			playerTuning.LockOnRayTargetHeight = defaults.LockOnRayTargetHeight;
			playerTuning.EnemyHPDisplayDistance = defaults.EnemyHPDisplayDistance;
			playerTuning.EnemyHPHideDistance = defaults.EnemyHPHideDistance;
			playerTuning.EnemyHPBarHeight = defaults.EnemyHPBarHeight;
			playerTuning.EnemyHPBarScale = defaults.EnemyHPBarScale;
		}

		// セクション全体を初期値へ戻したい時の大きなReset。
		if (ImGui::Button("プレイヤーを初期値へ##ResetPlayer"))
		{
			playerTuning = defaults;
		}
	}

    void DrawQuickMovementSection()
    {
        if(!ImGui::CollapsingHeader("移動・方向転換のクイック調整",ImGuiTreeNodeFlags_DefaultOpen))return;
        ImGui::PushID("QuickMovement");
        auto& tuning=GameTuning::Player();const PlayerTuning defaults{};
        DrawFloatTool("向き直る速さ・歩行 [rad/s]",tuning.TurnSpeedWalk,defaults.TurnSpeedWalk,.05f,.1f,30.f,"%.2f",210.f);
        DrawFloatTool("向き直る速さ・走行 [rad/s]",tuning.TurnSpeedRun,defaults.TurnSpeedRun,.05f,.1f,30.f,"%.2f",210.f);
        ImGui::TextWrapped("移動慣性なし。移動速度は入力へ即座に一致し、入力を離すとそのフレームで停止します。上の設定は体の向きだけに反映します。");
        ImGui::PopID();
    }
	void DrawCameraRelativeMovementSection()
	{
		// カメラ基準移動の入力、計算結果、実速度を並べて確認するセクション。
		// カメラを回しただけではプレイヤーが回らないこともここで確認できる。
		if (!ImGui::CollapsingHeader("カメラ基準移動の確認", ImGuiTreeNodeFlags_DefaultOpen)) return;

		Player* player = FindDebugPlayer();
		Camera* camera = Game::GetInstance() ? Game::GetInstance()->GetCamera() : nullptr;
		if (!player)
		{
			ImGui::TextUnformatted("プレイヤーがこのシーンにいません。");
			return;
		}

		DrawVector3Line("Camera Forward", player->GetDebugCameraForward());
		DrawVector3Line("Camera Right", player->GetDebugCameraRight());
		if (camera)
		{
			DrawVector3Line("Camera Position", camera->GetPosition());
			DrawVector3Line("Camera Target", camera->GetTarget());
		}
		DrawVector3Line("Player Position", player->GetPosition());
		DrawVector3Line("Model Position", player->GetModelPosition());
		DrawVector3Line("Root Bone World", player->GetRootBonePosition());
		DrawVector3Line("Root Bone Local", player->GetRootBoneModelLocalPosition());
		DrawVector3Line("Player Forward", player->GetForwardXZ());
		ImGui::Text("補正前の入力X: %.1f", player->GetRawMoveInputX());
		ImGui::Text("補正前の入力Z: %.1f", player->GetRawMoveInputZ());
		DrawVector3Line("Calculated Move Dir", player->GetInputDirection());
		DrawVector3Line("Current Player Forward", player->GetForwardXZ());
		DrawVector3Line("Target Player Forward", player->GetTargetDirection());
		DrawVector3Line("Current Velocity", player->GetMoveVelocity());
		DrawVector3Line("Velocity Direction", player->GetVelocityDirection());
		DrawVector3Line("Target Velocity", player->GetTargetVelocity());
		ImGui::Text("旋回角度: %.1f 度", player->GetTurnAngleDegrees());
		ImGui::Text("入力と速度の角度差: %.1f 度", player->GetInputVelocityAngleDegrees());
		ImGui::Text("身体の向きと入力の角度差: %.1f 度", player->GetFacingInputAngleDegrees());
		ImGui::Text("現在の旋回速度: %.2f rad/s", player->GetCurrentTurnSpeed());
		ImGui::Text("逆方向への旋回: %s", player->IsReverseTurn() ? "動作中" : "停止中");
		ImGui::Text("加速・減速: %.2f / %.2f",
			player->GetCurrentAccelerationRate(), player->GetCurrentDecelerationRate());
		ImGui::Text("カメラの横角度: %.1f 度", camera ? DirectX::XMConvertToDegrees(camera->GetYaw()) : 0.0f);
		ImGui::Text("カメラの縦角度: %.1f 度", camera ? DirectX::XMConvertToDegrees(camera->GetPitch()) : 0.0f);
		ImGui::TextWrapped("カメラの回転は移動入力の基準軸を変えます。カメラの向きだけでは身体は回転しません。");
	}

	void DrawAttackHitboxTuning(
		const char* label,
		AttackHitboxTuning& hitbox,
		const AttackHitboxTuning& defaults)
	{
		if (!ImGui::TreeNode(label)) return;
		ImGui::TextWrapped("Hit Window: 旧/仮モデルは振り区間内のFBX進行率。再生カーブと短押し時の接続に追従します。Hunterは従来のActive時間率です。");
		DrawFloatTool("命中受付の開始位置", hitbox.WindowStart, defaults.WindowStart, 0.01f, 0.0f, 0.98f, "%.2f");
		DrawFloatTool("命中受付の終了位置", hitbox.WindowEnd, defaults.WindowEnd, 0.01f, 0.01f, 1.0f, "%.2f");
		hitbox.WindowEnd = (std::max)(hitbox.WindowEnd, hitbox.WindowStart + 0.01f);
		DrawFloatTool("剣の届く距離", hitbox.Reach, defaults.Reach, 0.05f, 0.1f, 10.0f, "%.2f");
		DrawFloatTool("剣の判定半径", hitbox.Radius, defaults.Radius, 0.02f, 0.02f, 3.0f, "%.2f");
		DrawFloatTool("振り始めの角度", hitbox.ArcStartDeg, defaults.ArcStartDeg, 1.0f, -180.0f, 180.0f, "%.1f 度");
		DrawFloatTool("振り終わりの角度", hitbox.ArcEndDeg, defaults.ArcEndDeg, 1.0f, -180.0f, 180.0f, "%.1f 度");
		DrawFloatTool("剣先の開始高さ", hitbox.HeightStart, defaults.HeightStart, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("剣先の終了高さ", hitbox.HeightEnd, defaults.HeightEnd, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("剣の根元の前方補正", hitbox.RootForward, defaults.RootForward, 0.05f, -2.0f, 5.0f, "%.2f");
		DrawFloatTool("剣の根元の高さ補正", hitbox.RootHeight, defaults.RootHeight, 0.05f, 0.0f, 8.0f, "%.2f");
		ImGui::TreePop();
	}

	void DrawActionSection()
	{
		// HP、スタミナ、攻撃、回避の調整値をまとめたセクション。
		// アニメーション追加後も、この値を使ってモーションのため/発生/硬直を詰める。
		PlayerActionTuning& action = GameTuning::Action();
		const PlayerActionTuning defaults{};

		if (!ImGui::CollapsingHeader("プレイヤー戦闘・スタミナ", ImGuiTreeNodeFlags_DefaultOpen)) return;

		DrawFloatTool("最大HP", action.MaxHp, defaults.MaxHp, 1.0f, 1.0f, 999.0f, "%.1f");
		DrawFloatTool("最大スタミナ", action.MaxStamina, defaults.MaxStamina, 1.0f, 1.0f, 999.0f, "%.1f");
		DrawFloatTool("通常攻撃スタミナ消費", action.AttackStaminaCost, defaults.AttackStaminaCost, 0.5f, 0.0f, 999.0f, "%.1f");
		DrawFloatTool("最大溜め攻撃スタミナ消費", action.ChargedAttackStaminaCost, defaults.ChargedAttackStaminaCost, 0.5f, 0.0f, 999.0f, "%.1f");
		DrawFloatTool("回避スタミナ消費", action.DodgeStaminaCost, defaults.DodgeStaminaCost, 0.5f, 0.0f, 999.0f, "%.1f");
		DrawFloatTool("回避距離", action.DodgeDistance, defaults.DodgeDistance, 0.05f, 0.0f, 20.0f, "%.2f");
		ImGui::SeparatorText("プレイヤーの踏み込み");
		ImGui::TextWrapped("攻撃ごとの前進距離です。増やすと攻撃中に遠くまで踏み込みます。最大溜めの倍率は攻撃1の距離に掛かります。");
		DrawFloatTool("攻撃1の踏み込み距離", action.AttackMoveDistance, defaults.AttackMoveDistance, 0.05f, 0.0f, 10.0f, "%.2f m");
		DrawFloatTool("攻撃2の踏み込み距離", action.Attack2MoveDistance, defaults.Attack2MoveDistance, 0.05f, 0.0f, 10.0f, "%.2f m");
		DrawFloatTool("攻撃3の踏み込み距離", action.Attack3MoveDistance, defaults.Attack3MoveDistance, 0.05f, 0.0f, 10.0f, "%.2f m");
		DrawFloatTool("最大溜めの踏み込み倍率", action.ChargedMoveMultiplier, defaults.ChargedMoveMultiplier, 0.05f, 0.0f, 5.0f, "%.2f 倍");
		DrawFloatTool("スタミナ回復までの待ち時間 [秒]", action.StaminaRegenDelaySec, defaults.StaminaRegenDelaySec, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("スタミナを全回復する時間 [秒]", action.StaminaRegenFullSec, defaults.StaminaRegenFullSec, 0.05f, 0.1f, 10.0f, "%.2f");
		ImGui::SeparatorText("攻撃タイミング");
		DrawFloatTool("攻撃1 振り上げ", action.Attack1RaiseSec, defaults.Attack1RaiseSec, 0.01f, 0.01f, 3.0f, "%.2f");
		DrawFloatTool("攻撃1 最大溜め時間", action.Attack1ChargeSec, defaults.Attack1ChargeSec, 0.01f, 0.01f, 3.0f, "%.2f");
		DrawFloatTool("攻撃1 溜め判定開始", action.Attack1ChargeThresholdSec, defaults.Attack1ChargeThresholdSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃1 振り下ろし", action.AttackActiveSec, defaults.AttackActiveSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃1 硬直", action.AttackRecoverySec, defaults.AttackRecoverySec, 0.01f, 0.0f, 3.0f, "%.2f");
		action.Attack1ChargeSec = (std::max)(action.Attack1ChargeSec, action.Attack1RaiseSec + 0.001f);
		action.Attack1ChargeThresholdSec = (std::min)(
			action.Attack1ChargeThresholdSec, (std::max)(action.Attack1ChargeSec - 0.001f, 0.0f));
		DrawFloatTool("最大溜め ダメージ倍率", action.ChargedDamageMultiplier, defaults.ChargedDamageMultiplier, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("最大溜め ノックバック倍率", action.ChargedKnockbackMultiplier, defaults.ChargedKnockbackMultiplier, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("最大溜め ヒットストップ倍率", action.ChargedHitStopMultiplier, defaults.ChargedHitStopMultiplier, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("最大溜め オレンジ演出時間", action.FullChargeEffectDurationSec, defaults.FullChargeEffectDurationSec, 0.01f, 0.05f, 1.0f, "%.2f 秒");
		DrawFloatTool("最大溜め成立から演出まで [秒]", action.FullChargeEffectDelaySec, defaults.FullChargeEffectDelaySec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("最大溜め オレンジ演出サイズ", action.FullChargeEffectScale, defaults.FullChargeEffectScale, 1.0f, 8.0f, 240.0f, "%.0f px");
		DrawFloatTool("最大溜め 待機モーション幅", action.Attack1FullChargeLoopRangeNormalized, defaults.Attack1FullChargeLoopRangeNormalized, 0.001f, 0.0f, 0.05f, "%.3f");
		DrawFloatTool("最大溜め 待機モーションHz", action.Attack1FullChargeLoopHz, defaults.Attack1FullChargeLoopHz, 0.05f, 0.01f, 5.0f, "%.2f");
		Player* chargePlayer = nullptr;
		if (Game::GetInstance())
		{
			const std::vector<Player*> players = Game::GetInstance()->GetObjects<Player>();
			if (!players.empty()) chargePlayer = players.front();
		}
		if (chargePlayer)
		{
			ImGui::Text("現在Phase: %s", chargePlayer->GetChargeAttackPhaseName());
			ImGui::Text("現在の溜め: %.3f / %.3f sec (%.1f%%)  威力率 %.3f  Damage x%.3f",
				chargePlayer->GetCurrentChargeTimeSec(), action.Attack1ChargeSec,
				chargePlayer->GetAttackChargeRatio() * 100.0f,
				chargePlayer->GetAttackChargePowerRatio(),
				chargePlayer->GetCurrentAttackDamageMultiplier());
			ImGui::Text("最大溜め: %s  オレンジ演出: %s",
				chargePlayer->IsCurrentAttackFullCharged() ? "YES" : "NO",
				chargePlayer->IsFullChargeEffectActive() ? "ACTIVE" : "OFF");
			ImGui::ProgressBar(chargePlayer->GetAttackChargeRatio(), ImVec2(-1.0f, 0.0f), "R2 / RT・右クリック溜め");
		}
		ImGui::TextWrapped("R2 / RTまたは右クリックを長押しし、離すと振り下ろします。最大溜め時間に到達すると、押し続けていても1回だけ自動で振り下ろします。攻撃判定は振り下ろし区間だけです。");
		DrawFloatTool("攻撃2の予備動作 [秒]", action.Attack2AnticipationSec, defaults.Attack2AnticipationSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃2の振り [秒]", action.Attack2ActiveSec, defaults.Attack2ActiveSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃2の硬直 [秒]", action.Attack2RecoverySec, defaults.Attack2RecoverySec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃3の予備動作 [秒]", action.Attack3AnticipationSec, defaults.Attack3AnticipationSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃3の振り [秒]", action.Attack3ActiveSec, defaults.Attack3ActiveSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃3の硬直 [秒]", action.Attack3RecoverySec, defaults.Attack3RecoverySec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("攻撃1・3のコンボ受付開始", action.ComboInputStartRate, defaults.ComboInputStartRate, 0.01f, 0.0f, 0.98f, "%.2f");
		DrawFloatTool("攻撃1・3のコンボ受付終了", action.ComboInputEndRate, defaults.ComboInputEndRate, 0.01f, 0.01f, 1.0f, "%.2f");
		ImGui::TextDisabled("攻撃1・3で受付範囲を共有します。攻撃2は最終段です。");
		ImGui::TextWrapped("コンボ入力は受付区間で予約され、設定した硬直位置に達すると次の攻撃を始めます。");
		DrawFloatTool("攻撃ダメージ", action.AttackDamage, defaults.AttackDamage, 1.0f, 0.0f, 999.0f, "%.1f");
		ImGui::SeparatorText("武器軌道・攻撃判定");
		DrawAttackHitboxTuning("Attack1 Hitbox", action.Attack1Hitbox, defaults.Attack1Hitbox);
		DrawFloatTool("攻撃1の逆向きの振り", action.Attack1ReverseArcDirection, defaults.Attack1ReverseArcDirection, 1.0f, 0.0f, 1.0f, "%.0f");
		DrawAttackHitboxTuning("Attack2 Hitbox", action.Attack2Hitbox, defaults.Attack2Hitbox);
		DrawAttackHitboxTuning("Attack3 Hitbox", action.Attack3Hitbox, defaults.Attack3Hitbox);
		DrawFloatTool("敵の被弾半径", action.EnemyHitSphereRadius, defaults.EnemyHitSphereRadius, 0.02f, 0.1f, 5.0f, "%.2f");
		DrawFloatTool("敵の被弾高さ", action.EnemyHitSphereHeight, defaults.EnemyHitSphereHeight, 0.05f, 0.0f, 10.0f, "%.2f");
		ImGui::SeparatorText("回避・無敵");
		DrawFloatTool("回避時間", action.DodgeDurationSec, defaults.DodgeDurationSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("無敵開始", action.DodgeInvincibleStartSec, defaults.DodgeInvincibleStartSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("無敵終了", action.DodgeInvincibleEndSec, defaults.DodgeInvincibleEndSec, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("回避後の硬直", action.DodgeRecoverySec, defaults.DodgeRecoverySec, 0.01f, 0.0f, 3.0f, "%.2f");
		ImGui::Text("回避移動速度（距離÷時間）: %.2f", action.DodgeDistance / (std::max)(action.DodgeDurationSec, 0.001f));
		ImGui::TextUnformatted("WASD方向ステップと無入力バックステップは同じ回避パラメーターを使用します。");
		if (ImGui::Button("回避だけ初期値へ##ResetDodge"))
		{
			action.DodgeStaminaCost = defaults.DodgeStaminaCost;
			action.DodgeDistance = defaults.DodgeDistance;
			action.DodgeDurationSec = defaults.DodgeDurationSec;
			action.DodgeInvincibleStartSec = defaults.DodgeInvincibleStartSec;
			action.DodgeInvincibleEndSec = defaults.DodgeInvincibleEndSec;
			action.DodgeRecoverySec = defaults.DodgeRecoverySec;
		}
		ImGui::SeparatorText("ライティング・命中演出");
		ImGui::SeparatorText("松明・炎");
		TorchTuning& torch = GameTuning::Torch();
		ImGui::SliderFloat("松明の高さ補正", &torch.TorchHeightOffset, -0.5f, 8.0f);
		ImGui::SliderFloat("炎のばね係数", &torch.SpringCoefficient, 1.0f, 100.0f);
		ImGui::SliderFloat("炎の減衰", &torch.Damping, 0.1f, 25.0f);
		ImGui::SliderFloat("上昇する力", &torch.UpwardForce, 0.0f, 20.0f);
		ImGui::SliderFloat("自然な揺らぎ", &torch.NaturalNoiseStrength, 0.0f, 6.0f);
		ImGui::SliderFloat("揺らぎの周波数", &torch.NoiseFrequency, 0.1f, 12.0f);
		ImGui::SliderFloat("プレイヤーの風圧", &torch.PlayerWindPower, 0.0f, 3.0f);
		ImGui::SliderFloat("歩行時の風圧倍率", &torch.WalkWindMultiplier, 0.5f, 2.0f);
		ImGui::SliderFloat("走行時の風圧倍率", &torch.RunWindMultiplier, 0.5f, 2.5f);
		ImGui::SliderFloat("回避時の風圧倍率", &torch.DodgeWindMultiplier, 0.5f, 3.0f);
		ImGui::SliderFloat("影響半径", &torch.InfluenceRadius, 1.0f, 20.0f);
		ImGui::SliderFloat("炎の幅", &torch.FlameWidth, 0.2f, 3.0f);
		ImGui::SliderFloat("炎の高さ", &torch.FlameHeight, 0.5f, 8.0f);
		ImGui::SliderFloat("発光の強さ", &torch.EmissiveIntensity, 1.0f, 8.0f);
		ImGui::SliderFloat("Bloom 有効", &torch.BloomEnabled, 0.0f, 1.0f);
		ImGui::SliderFloat("Bloom しきい値", &torch.BloomThreshold, 0.1f, 5.0f);
		ImGui::SliderFloat("Bloom 強度", &torch.BloomIntensity, 0.0f, 3.0f);
		ImGui::SliderFloat("Bloom ぼかし幅", &torch.BlurRadius, 0.25f, 4.0f);
		ImGui::SliderFloat("松明ライト強度", &torch.LightIntensity, 0.0f, 6.0f);
		ImGui::SliderFloat("松明ライト範囲", &torch.LightRadius, 1.0f, 24.0f);
		ImGui::SliderFloat("松明の明滅の強さ", &torch.FlickerStrength, 0.0f, 0.15f);
		ImGui::SliderFloat("松明の明滅速度", &torch.FlickerSpeed, 0.1f, 4.0f);
		ImGui::SliderFloat("火の粉の数", &torch.ParticleAmount, 0.0f, 12.0f);
		bool flameDebug = torch.DebugDraw >= 0.5f;
		if (ImGui::Checkbox("炎の確認用形状を表示", &flameDebug)) torch.DebugDraw = flameDebug ? 1.0f : 0.0f;
		ImGui::SeparatorText("2D流体の試験表示");
		ImGui::TextWrapped("タイトルの1本目で確認します。本編は既定で従来の炎です。2D流体は炎の模様・輪郭だけを変え、ばね・風・照明・火の粉は維持します。");
		bool fluidEnabled = torch.FluidEnabled >= .5f;
		if (ImGui::Checkbox("タイトルの1本目に2D流体を使用", &fluidEnabled)) torch.FluidEnabled = fluidEnabled ? 1.f : 0.f;
		ImGui::BeginDisabled(!fluidEnabled);
		int fluidResolution = static_cast<int>(torch.FluidResolution);
		const char* fluidSizes[] = { "32×32", "64×64", "128×128" };
		int sizeIndex = fluidResolution == 32 ? 0 : fluidResolution == 128 ? 2 : 1;
		if (ImGui::Combo("流体の解像度", &sizeIndex, fluidSizes, 3)) torch.FluidResolution = static_cast<float>(32 << sizeIndex);
		ImGui::TextDisabled("上げると細かな渦が出ます。変更時だけGPU資源を作り直します。");
		ImGui::SliderFloat("流体の更新回数 [Hz]", &torch.FluidHz, 10.f, 60.f, "%.0f Hz");
		ImGui::TextDisabled("描画FPSと独立。上げると動きが細かくなります。");
		ImGui::SliderFloat("圧力計算の反復回数", &torch.FluidPressureIterations, 4.f, 40.f, "%.0f 回");
		ImGui::TextDisabled("上げると速度場の発散が減りますが、GPU負荷が増えます。");
		ImGui::SliderFloat("根元から入れる密度 [毎秒]", &torch.FluidDensitySource, 0.f, 20.f);
		ImGui::SliderFloat("根元から入れる温度 [毎秒]", &torch.FluidTemperatureSource, 0.f, 20.f);
		ImGui::SliderFloat("浮力 [距離/秒²]", &torch.FluidBuoyancy, 0.f, 8.f);
		ImGui::SliderFloat("初期上昇速度 [距離/秒]", &torch.FluidUpwardSpeed, 0.f, 4.f);
		ImGui::SliderFloat("渦の強さ", &torch.FluidVorticity, 0.f, 4.f);
		ImGui::SliderFloat("密度の減衰 [毎秒]", &torch.FluidDensityDecay, 0.f, 8.f);
		ImGui::SliderFloat("温度の減衰 [毎秒]", &torch.FluidTemperatureDecay, 0.f, 8.f);
		ImGui::SliderFloat("従来の模様との混合率", &torch.FluidMix, 0.f, 1.f);
		ImGui::TextDisabled("0＝従来、1＝流体。発光の明るさと周囲のライトは別設定です。");
		if (ImGui::Button("流体の状態を初期化")) torch.FluidResetSerial += 1.f;
		ImGui::Text("GPU資源: %s / 約%u KiB / 更新時Dispatch: %d",
			FlameTorch::IsSharedFluidReady() ? "準備完了" : "未作成・作成失敗",
			FlameTorch::GetSharedFluidBytes() / 1024, FlameTorch::GetSharedFluidDispatches());
		ImGui::Text("CPUのGPU命令発行: %.3f ms（GPU実行時間ではありません）",
			FlameTorch::GetSharedFluidSubmitMilliseconds());
		ImGui::EndDisabled();
		ImGui::Text("現在の風圧: %.3f", FlameTorch::GetCurrentMaxWindStrength());
        ImGui::SliderInt("点光源の数", &PointLighting::Count, 0, PointLighting::MaxLights);
        ImGui::SliderFloat("命中音の音量", &action.HitSEVolume, 0.0f, 1.0f);
        DrawFloatTool("命中ヒットストップ基準 [秒]", action.HitStopSec, defaults.HitStopSec, 0.005f, 0.0f, 1.0f, "%.3f", 280.0f);
		DrawFloatTool("被弾・ガードの基準強さ [ゲーム距離]", action.CameraShakePower, defaults.CameraShakePower, 0.005f, 0.0f, 0.2f, "%.3f");
		DrawFloatTool("被弾・ガードの基準時間 [秒]", action.CameraShakeSec, defaults.CameraShakeSec, 0.005f, 0.0f, 0.4f, "%.3f");
		DrawFloatTool("衝撃シェイクの共通上限 [秒]（0=OFF）", action.ImpactShakeMaxSec, defaults.ImpactShakeMaxSec, 1.0f/60.0f, 0.0f, 0.4f, "%.3f");
		ImGui::SeparatorText("剣が敵に当たったときの画面効果");
		static int shakeProfile = 0;
		const char* shakeLabels[]{"コンボ1段目", "コンボ2段目", "コンボ3段目", "途中で離した溜め攻撃", "最大溜め攻撃"};
		ImGui::Combo("対象の攻撃##SwordImpactShake", &shakeProfile, shakeLabels, IM_ARRAYSIZE(shakeLabels));
		auto& shake = SwordImpactShake::Settings().Profiles[shakeProfile];
		const bool parryCombo = shakeProfile == 1;
		if (parryCombo) ImGui::TextWrapped("2段目は動きを残して敵の姿勢を崩します。HPダメージはありません。命中時の画面効果は下の「パリィ成功時の画面効果」で調整します。");
		ImGui::BeginDisabled(parryCombo);
		ImGui::SliderFloat("敵に命中・基準強さ [ゲーム距離]", &shake.Enemy.Strength, 0.0f, 0.2f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("敵に命中・基準時間 [秒]", &shake.Enemy.Seconds, 0.0f, 0.4f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("敵に命中・ヒットストップ倍率（0=OFF）", &shake.EnemyHitStopScale, 0.0f, 3.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::TextDisabled("ヒットストップは基準時間 × 選択中の倍率 × 攻撃ごとの既存倍率で決まります。");
		ImGui::EndDisabled();
		ImGui::SliderFloat("壁・地形に接触・強さ [ゲーム距離]", &shake.Wall.Strength, 0.0f, 0.2f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("壁・地形に接触・時間 [秒]", &shake.Wall.Seconds, 0.0f, 0.4f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
		const float shakeLimit = std::clamp(action.ImpactShakeMaxSec, 0.0f, 0.4f);
		const int previewStage = shakeProfile < 3 ? shakeProfile + 1 : 1;
		const auto resolvedEnemyShake = [&](float releasedCharge) {
			auto pulse = SwordImpactShake::Resolve(previewStage, releasedCharge, SwordImpactShake::Contact::Enemy,
				shakeLimit, shakeProfile == 4 ? 0.0f : 1.0f - releasedCharge);
			if (pulse.Strength <= 0.0f || pulse.Seconds <= 0.0f) pulse = {};
			return pulse;
		};
		if (parryCombo)
		{
			ImGui::TextDisabled("2段目の命中効果: 下のパリィ設定を使用（壁・地形への接触は個別設定）。");
		}
		else if (shakeProfile == 3)
		{
			const auto stronger = resolvedEnemyShake(.0001f), lighter = resolvedEnemyShake(.9989f);
			ImGui::TextDisabled("溜め量による実効範囲　強さ %.3f～%.3f / %.3f～%.3f 秒",
				lighter.Strength, stronger.Strength, lighter.Seconds, stronger.Seconds);
		}
		else
		{
			const auto pulse = resolvedEnemyShake(shakeProfile == 4 ? 1.0f : 0.0f);
			ImGui::TextDisabled("実際の命中シェイク　強さ %.3f / %.3f 秒", pulse.Strength, pulse.Seconds);
		}
		ImGui::TextDisabled("上限適用後の壁・地形シェイク　%.3f 秒",
			shake.Wall.Strength > 0.0f ? (std::min)(shake.Wall.Seconds, shakeLimit) : 0.0f);
		if (ImGui::SmallButton("選択中の命中効果を初期値に戻す"))
			shake = SwordImpactShake::Tuning{}.Profiles[shakeProfile];
		ImGui::SeparatorText("パリィ成功時の画面効果");
		ImGui::TextWrapped("ジャストガード成功と2段目の姿勢崩しに適用します。通常の1・3段目攻撃はHPダメージを与えます。");
		DrawFloatTool("パリィ・シェイク強さ（0=OFF）", action.ParryCameraShakePower, defaults.ParryCameraShakePower, 0.005f, 0.0f, 0.2f, "%.3f", 320.0f);
		DrawFloatTool("パリィ・シェイク時間 [秒]", action.ParryCameraShakeSec, defaults.ParryCameraShakeSec, 0.005f, 0.0f, 0.4f, "%.3f", 320.0f);
		DrawFloatTool("パリィ・ヒットストップ [秒]（0=OFF）", action.ParryHitStopSec, defaults.ParryHitStopSec, 0.005f, 0.0f, 0.3f, "%.3f", 320.0f);
		ImGui::TextDisabled("共通上限適用後のパリィシェイク: %.3f 秒",
			action.ParryCameraShakePower > 0.0f ? (std::min)(action.ParryCameraShakeSec, shakeLimit) : 0.0f);
		ImGui::SeparatorText("攻撃・パリィのポストエフェクト");
		ImGui::TextWrapped("攻撃の振り始めは暖色、パリィ成功時は寒色の短い画面効果です。数値を上げるほど色と周辺の暗さが強くなります。HUDには適用しません。");
		bool attackPost = action.AttackPostEnabled >= .5f;
		if (ImGui::Checkbox("攻撃時の画面効果", &attackPost)) action.AttackPostEnabled = attackPost ? 1.f : 0.f;
		ImGui::BeginDisabled(!attackPost);
		DrawFloatTool("攻撃時の強さ", action.AttackPostStrength, defaults.AttackPostStrength, .01f, 0.f, 1.f, "%.2f");
		DrawFloatTool("攻撃時の長さ [秒]", action.AttackPostDurationSec, defaults.AttackPostDurationSec, .01f, 0.f, .6f, "%.2f 秒");
		ImGui::EndDisabled();
		bool parryPost = action.ParryPostEnabled >= .5f;
		if (ImGui::Checkbox("パリィ成功時の画面効果", &parryPost)) action.ParryPostEnabled = parryPost ? 1.f : 0.f;
		ImGui::BeginDisabled(!parryPost);
		DrawFloatTool("パリィ時の強さ", action.ParryPostStrength, defaults.ParryPostStrength, .01f, 0.f, 1.f, "%.2f");
		DrawFloatTool("パリィ時の長さ [秒]", action.ParryPostDurationSec, defaults.ParryPostDurationSec, .01f, 0.f, .6f, "%.2f 秒");
		ImGui::EndDisabled();
		bool hitPost = action.HitPostEnabled >= .5f;
		if (ImGui::Checkbox("攻撃命中時の画面効果", &hitPost)) action.HitPostEnabled = hitPost ? 1.f : 0.f;
		ImGui::TextDisabled("敵へのダメージが確定した瞬間だけ発火します。空振りでは出ません。");
		ImGui::BeginDisabled(!hitPost);
		DrawFloatTool("命中時の強さ", action.HitPostStrength, defaults.HitPostStrength, .01f, 0.f, 1.f, "%.2f");
		DrawFloatTool("命中時の長さ [秒]", action.HitPostDurationSec, defaults.HitPostDurationSec, .01f, 0.f, .6f, "%.2f 秒");
		ImGui::EndDisabled();
		bool ripostePost = action.RipostePostEnabled >= .5f;
		if (ImGui::Checkbox("致命攻撃の切り抜け効果", &ripostePost)) action.RipostePostEnabled = ripostePost ? 1.f : 0.f;
		ImGui::TextDisabled("刃が止まる場面ではなく、ダメージが入る切り抜けで発火します。");
		ImGui::BeginDisabled(!ripostePost);
		DrawFloatTool("致命の強さ", action.RipostePostStrength, defaults.RipostePostStrength, .01f, 0.f, 1.f, "%.2f");
		DrawFloatTool("致命の長さ [秒]", action.RipostePostDurationSec, defaults.RipostePostDurationSec, .01f, 0.f, .6f, "%.2f 秒");
		ImGui::EndDisabled();
		ImGui::TextDisabled("上部の全体保存・再読込に含まれます。敵への命中とパリィ成功は別々に調整できます。");
		DrawFloatTool("敵の最大HP", action.EnemyMaxHp, defaults.EnemyMaxHp, 1.0f, 1.0f, 999.0f, "%.1f");
		ImGui::SeparatorText("敵の被弾演出");
		DrawFloatTool("敵の被弾姿勢 [秒]", action.EnemyHitReactionSec, defaults.EnemyHitReactionSec, 0.01f, 0.05f, 1.0f, "%.2f 秒");
		DrawFloatTool("敵の被弾後退距離", action.EnemyHitKnockbackDistance, defaults.EnemyHitKnockbackDistance, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("敵の被弾傾き", action.EnemyHitLeanDeg, defaults.EnemyHitLeanDeg, 0.5f, 0.0f, 45.0f, "%.1f 度");
		DrawFloatTool("敵への命中から画面演出まで [秒]", action.EnemyHitEffectDelaySec, defaults.EnemyHitEffectDelaySec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("敵の命中演出の表示時間 [秒]", action.EnemyHitEffectSec, defaults.EnemyHitEffectSec, 0.01f, 0.03f, 1.0f, "%.2f");
		DrawFloatTool("敵の命中演出の大きさ [px]", action.EnemyHitEffectSizePx, defaults.EnemyHitEffectSizePx, 1.0f, 4.0f, 160.0f, "%.0f");
		ImGui::SeparatorText("敵の攻撃・プレイヤー被弾");
		DrawFloatTool("敵の攻撃ダメージ", action.EnemyAttackDamage, defaults.EnemyAttackDamage, 0.5f, 0.0f, 999.0f, "%.1f");
		DrawFloatTool("敵の攻撃範囲", action.EnemyAttackRange, defaults.EnemyAttackRange, 0.05f, 0.1f, 30.0f, "%.2f");
		DrawFloatTool("敵の発見範囲", action.EnemyDetectRange, defaults.EnemyDetectRange, 0.25f, 1.0f, 100.0f, "%.2f");
		DrawFloatTool("敵の歩き速度", action.EnemyWalkSpeed, defaults.EnemyWalkSpeed, 0.10f, 0.0f, 30.0f, "%.2f m/s");
		DrawFloatTool("敵の走り速度", action.EnemyMoveSpeed, defaults.EnemyMoveSpeed, 0.10f, 0.0f, 30.0f, "%.2f m/s");
		DrawFloatTool("敵の旋回速度", action.EnemyTurnSpeed, defaults.EnemyTurnSpeed, 0.10f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("敵の停止距離", action.EnemyStopDistance, defaults.EnemyStopDistance, 0.05f, 0.1f, 15.0f, "%.2f");
		ImGui::SeparatorText("敵の接地");
		DrawFloatTool("敵の接地高さ補正", action.EnemyGroundOffset, defaults.EnemyGroundOffset, 0.01f, -3.0f, 3.0f, "%.2f");
		DrawFloatTool("接地判定の開始高さ", action.EnemyGroundRayStartHeight, defaults.EnemyGroundRayStartHeight, 0.05f, 0.01f, 20.0f, "%.2f");
		DrawFloatTool("接地判定の長さ", action.EnemyGroundRayLength, defaults.EnemyGroundRayLength, 0.05f, 0.1f, 50.0f, "%.2f");
		DrawFloatTool("地面へ合わせる最大距離", action.EnemyGroundSnapDistance, defaults.EnemyGroundSnapDistance, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("地面へ追従する速さ", action.EnemyGroundFollowSpeed, defaults.EnemyGroundFollowSpeed, 0.25f, 0.0f, 50.0f, "%.2f");
		DrawFloatTool("最大接地補正量", action.EnemyMaxGroundCorrection, defaults.EnemyMaxGroundCorrection, 0.01f, 0.01f, 5.0f, "%.2f");
		DrawFloatTool("接地できる最大斜度", action.EnemyMaxGroundSlopeDeg, defaults.EnemyMaxGroundSlopeDeg, 0.5f, 0.0f, 89.0f, "%.1f 度");
		DrawFloatTool("敵攻撃の予備動作 [秒]", action.EnemyAttackWindupSec, defaults.EnemyAttackWindupSec, 0.01f, 0.05f, 3.0f, "%.2f 秒");
		DrawFloatTool("敵攻撃の振り時間 [秒]", action.EnemyAttackActiveSec, defaults.EnemyAttackActiveSec, 0.01f, 0.05f, 2.0f, "%.2f 秒");
		DrawFloatTool("敵攻撃の命中位置 [比率]", action.EnemyAttackHitRate, defaults.EnemyAttackHitRate, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("敵攻撃後の硬直 [秒]", action.EnemyAttackRecoverySec, defaults.EnemyAttackRecoverySec, 0.01f, 0.05f, 5.0f, "%.2f 秒");
		DrawFloatTool("敵攻撃の踏み込み距離", action.EnemyAttackLungeDistance, defaults.EnemyAttackLungeDistance, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("敵攻撃の角度", action.EnemyAttackAngleDeg, defaults.EnemyAttackAngleDeg, 1.0f, 1.0f, 179.0f, "%.1f 度");
		DrawFloatTool("敵が倒れる時間 [秒]", action.EnemyDeathFallSec, defaults.EnemyDeathFallSec, 0.01f, 0.10f, 3.0f, "%.2f 秒");
		DrawFloatTool("被弾姿勢の時間 [秒]", action.HitReactionDurationSec, defaults.HitReactionDurationSec, 0.01f, 0.10f, 5.0f, "%.2f");
		DrawFloatTool("被弾時の後退距離", action.HitKnockbackDistance, defaults.HitKnockbackDistance, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("被弾時の後退時間 [秒]", action.HitKnockbackDurationSec, defaults.HitKnockbackDurationSec, 0.01f, 0.01f, 3.0f, "%.2f");
		ImGui::Text("被弾ノックバック速度（距離÷時間）: %.2f",
			action.HitKnockbackDistance / (std::max)(action.HitKnockbackDurationSec, 0.001f));
		if (ImGui::Button("攻撃だけ初期値へ##ResetAttack"))
		{
			action.AttackStaminaCost = defaults.AttackStaminaCost;
			action.ChargedAttackStaminaCost = defaults.ChargedAttackStaminaCost;
			action.Attack1RaiseSec = defaults.Attack1RaiseSec;
			action.Attack1ChargeSec = defaults.Attack1ChargeSec;
			action.Attack1ChargeThresholdSec = defaults.Attack1ChargeThresholdSec;
			action.ChargedDamageMultiplier = defaults.ChargedDamageMultiplier;
			action.ChargedKnockbackMultiplier = defaults.ChargedKnockbackMultiplier;
			action.ChargedHitStopMultiplier = defaults.ChargedHitStopMultiplier;
			action.ChargedMoveMultiplier = defaults.ChargedMoveMultiplier;
			action.FullChargeEffectDurationSec = defaults.FullChargeEffectDurationSec;
			action.FullChargeEffectDelaySec = defaults.FullChargeEffectDelaySec;
			action.FullChargeEffectScale = defaults.FullChargeEffectScale;
			action.Attack1FullChargeLoopRangeNormalized = defaults.Attack1FullChargeLoopRangeNormalized;
			action.Attack1FullChargeLoopHz = defaults.Attack1FullChargeLoopHz;
			action.AttackActiveSec = defaults.AttackActiveSec;
			action.AttackRecoverySec = defaults.AttackRecoverySec;
			action.Attack2AnticipationSec = defaults.Attack2AnticipationSec;
			action.Attack2ActiveSec = defaults.Attack2ActiveSec;
			action.Attack2RecoverySec = defaults.Attack2RecoverySec;
			action.Attack3AnticipationSec = defaults.Attack3AnticipationSec;
			action.Attack3ActiveSec = defaults.Attack3ActiveSec;
			action.Attack3RecoverySec = defaults.Attack3RecoverySec;
			action.ComboInputStartRate = defaults.ComboInputStartRate;
			action.ComboInputEndRate = defaults.ComboInputEndRate;
			action.Combo2InputStartRate = defaults.Combo2InputStartRate;
			action.Combo2InputEndRate = defaults.Combo2InputEndRate;
			action.AttackDamage = defaults.AttackDamage;
			action.AttackMoveDistance = defaults.AttackMoveDistance;
			action.Attack2MoveDistance = defaults.Attack2MoveDistance;
			action.Attack3MoveDistance = defaults.Attack3MoveDistance;
			action.Attack1Hitbox = defaults.Attack1Hitbox;
			action.Attack2Hitbox = defaults.Attack2Hitbox;
			action.Attack3Hitbox = defaults.Attack3Hitbox;
		}

		if (ImGui::Button("戦闘パラメーターを初期値へ##ResetAction"))
		{
			action = defaults;
		}
	}
	void DrawPlayerSurroundLightSection()
	{
		SceneLightTuning& light = GameTuning::Light();
		const SceneLightTuning defaults{};
		if (!ImGui::CollapsingHeader("プレイヤー周辺光", ImGuiTreeNodeFlags_DefaultOpen)) return;
		bool fillEnabled = light.PlayerFillEnabled >= 0.5f;
		if (ImGui::Checkbox("周辺光を有効にする", &fillEnabled))
			light.PlayerFillEnabled = fillEnabled ? 1.0f : 0.0f;
		DrawFloatTool("周辺光の強さ", light.PlayerFillIntensity, defaults.PlayerFillIntensity, 0.01f, 0.0f, 0.8f, "%.2f");
		DrawFloatTool("周辺光の照射範囲", light.PlayerFillRange, defaults.PlayerFillRange, 0.1f, 1.0f, 10.0f, "%.1f");
		DrawFloatTool("周辺光の高さ", light.PlayerFillHeight, defaults.PlayerFillHeight, 0.05f, 0.3f, 6.0f, "%.2f");
		ImGui::ColorEdit3("周辺光の色", &light.PlayerFillColor.x);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("鎧の暗い側に残す色。初期値は白です。");
		DrawFloatTool("周辺光の明るさ上限", light.PlayerFillCeiling, defaults.PlayerFillCeiling, 0.01f, 0.3f, 0.95f, "%.2f");
		ImGui::TextDisabled("白飛びを抑える上限。Bloom有効時はしきい値側も適用されます。");
		DrawFloatTool("周辺光の回り込み", light.PlayerFillWrap, defaults.PlayerFillWrap, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("敵の通常攻撃の予兆補助光", light.EnemyWindupFillStrength,
			defaults.EnemyWindupFillStrength, 0.01f, 0.0f, 1.0f, "%.2f");
		ImGui::TextDisabled("暗い側へ残す光の割合。上げすぎると鎧の凹凸が平坦になります。");
		ImGui::TextWrapped("プレイヤーの胴体付近に追従する補助光です。変更は即反映、上部の『調整値を保存』で保存できます。");
		if (ImGui::Button("プレイヤー周辺光だけ初期値へ"))
		{
			light.PlayerFillEnabled = defaults.PlayerFillEnabled;
			light.PlayerFillIntensity = defaults.PlayerFillIntensity;
			light.PlayerFillRange = defaults.PlayerFillRange;
			light.PlayerFillHeight = defaults.PlayerFillHeight;
			light.PlayerFillColor = defaults.PlayerFillColor;
			light.PlayerFillCeiling = defaults.PlayerFillCeiling;
			light.PlayerFillWrap = defaults.PlayerFillWrap;
			light.EnemyWindupFillStrength = defaults.EnemyWindupFillStrength;
		}
	}

	void DrawLightSection()
	{
		// Existing environmental and directional light remain independently adjustable.
		SceneLightTuning& light = GameTuning::Light();
		const SceneLightTuning defaults{};
		if (!ImGui::CollapsingHeader("シーンライティング", ImGuiTreeNodeFlags_DefaultOpen)) return;
		DrawFloatTool("全体の明るさ",light.OverallBrightness,defaults.OverallBrightness,.01f,.35f,1.5f,"%.2f");
		ImGui::TextDisabled("1.00で従来の明るさ。UIや各ライトの保存値は変えず、シーン照明をまとめて調整します。");
		DrawDirectionTool(light.Direction, defaults.Direction);
		DrawColorTool("平行光", light.Diffuse, defaults.Diffuse);
		DrawColorTool("環境光", light.Ambient, defaults.Ambient);
		if (const auto* game = Game::GetInstance(); game && game->GetCurrentSceneName() == STAGE1)
			ImGui::TextDisabled("本編の背景は黒固定");
		else
			DrawColorTool("背景色", light.ClearColor, defaults.ClearColor);

		if (ImGui::Button("ライティングを初期値へ##ResetLighting"))
		{
			light = defaults;
		}
	}

	void DrawShadowSection()
	{
		ShadowTuning& shadow = GameTuning::Shadow();
		const ShadowTuning defaults{};
		if (!ImGui::CollapsingHeader("リアルタイムシャドウ", ImGuiTreeNodeFlags_DefaultOpen)) return;

		bool enabled = shadow.Enabled >= 0.5f;
		if (ImGui::Checkbox("影を表示", &enabled)) shadow.Enabled = enabled ? 1.0f : 0.0f;
		bool stageCasterEnabled = shadow.StageCasterEnabled >= 0.5f;
		if (ImGui::Checkbox("床・壁も影を落とす", &stageCasterEnabled))
			shadow.StageCasterEnabled = stageCasterEnabled ? 1.0f : 0.0f;
		ImGui::TextDisabled("オフの場合はプレイヤーと敵だけが影を落とします");
		ImGui::SeparatorText("【プレイヤー影】");
		DrawFloatTool("影の濃さ", shadow.Strength, defaults.Strength, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("影の長さ", shadow.PlayerShadowLengthScale, defaults.PlayerShadowLengthScale, 0.01f, 0.35f, 2.0f, "%.2f");
		ImGui::BeginDisabled();
		DrawFloatTool("旧・影の方向補正", shadow.TorchDirectionInfluence, defaults.TorchDirectionInfluence, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("旧・近くの松明の影響量", shadow.TorchLightShadowAmount, defaults.TorchLightShadowAmount, 0.01f, 0.0f, 1.0f, "%.2f");
		ImGui::EndDisabled();
		ImGui::BeginDisabled();
		DrawFloatTool("旧・Scene接地影の強さ", shadow.ContactShadowStrength, defaults.ContactShadowStrength, 0.01f, 0.0f, 0.4f, "%.2f");
		ImGui::EndDisabled();
		DrawFloatTool("接地影の広さ", shadow.ContactShadowRadius, defaults.ContactShadowRadius, 0.02f, 0.25f, 2.0f, "%.2f");
		DrawFloatTool("方向切替の滑らかさ", shadow.DirectionSmoothSec, defaults.DirectionSmoothSec, 0.01f, 0.02f, 1.0f, "%.2f 秒");
		ImGui::TextDisabled("平行光の影マップ専用です。以前の設定値は保存したまま残します。");
		ImGui::SeparatorText("【松明ごとのキャラクター影】");
		ImGui::TextUnformatted("キャラクターの影は松明の光だけを使います");
		bool torchCharacterShadowEnabled = shadow.TorchCharacterShadowEnabled >= 0.5f;
		if (ImGui::Checkbox("松明別の影を追加", &torchCharacterShadowEnabled))
			shadow.TorchCharacterShadowEnabled = torchCharacterShadowEnabled ? 1.0f : 0.0f;
		DrawFloatTool("1人あたりの最大松明数", shadow.TorchCharacterShadowMaxLights, defaults.TorchCharacterShadowMaxLights, 1.0f, 1.0f, 3.0f, "%.0f");
		DrawFloatTool("松明影の基準濃度", shadow.TorchCharacterShadowOpacity, defaults.TorchCharacterShadowOpacity, 0.01f, 0.0f, 0.8f, "%.2f");
		DrawFloatTool("影の濃さ倍率", shadow.TorchCharacterShadowStrengthMultiplier, defaults.TorchCharacterShadowStrengthMultiplier, 0.05f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("松明影1本の最大濃度", shadow.TorchCharacterShadowMaxOpacity, defaults.TorchCharacterShadowMaxOpacity, 0.01f, 0.1f, 0.80f, "%.2f");
		DrawFloatTool("重なった影の最大濃度", shadow.TorchCharacterShadowMaxCombinedOpacity, defaults.TorchCharacterShadowMaxCombinedOpacity, 0.01f, 0.05f, 0.95f, "%.2f");
		ImGui::TextDisabled("松明の光だけを遮蔽します。環境光・他の光は暗くしません");
		DrawFloatTool("影マップ端のフェード", shadow.TorchCharacterShadowBorderFade, defaults.TorchCharacterShadowBorderFade, 0.002f, 0.04f, 0.20f, "%.3f");
		DrawFloatTool("足元の浮き補正（Depth Bias）", shadow.TorchCharacterShadowDepthBias, defaults.TorchCharacterShadowDepthBias, 10.0f, 0.0f, 1500.0f, "%.0f");
		DrawFloatTool("斜面の浮き補正", shadow.TorchCharacterShadowSlopeBias, defaults.TorchCharacterShadowSlopeBias, 0.05f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("最短の長さ", shadow.TorchCharacterShadowMinLength, defaults.TorchCharacterShadowMinLength, 0.05f, 0.25f, 5.0f, "%.2f");
		DrawFloatTool("最長の長さ", shadow.TorchCharacterShadowMaxLength, defaults.TorchCharacterShadowMaxLength, 0.05f, 0.5f, 10.0f, "%.2f");
		DrawFloatTool("影の幅", shadow.TorchCharacterShadowWidth, defaults.TorchCharacterShadowWidth, 0.02f, 0.1f, 2.0f, "%.2f");
		DrawFloatTool("距離フェード開始（ライト範囲比）", shadow.TorchCharacterShadowFadeStart, defaults.TorchCharacterShadowFadeStart, 0.01f, 0.2f, 0.95f, "%.2f");
		bool torchShadowDebugDraw = shadow.TorchCharacterShadowDebugDraw >= 0.5f;
		if (ImGui::Checkbox("採用した松明からCharacterへ線を表示", &torchShadowDebugDraw))
			shadow.TorchCharacterShadowDebugDraw = torchShadowDebugDraw ? 1.0f : 0.0f;
		ImGui::Text("現在: Character %d / 影 %d / 距離判定 %d",
			CharacterTorchShadow::GetLastCharacterCount(), CharacterTorchShadow::GetLastShadowCount(),
			CharacterTorchShadow::GetLastEvaluatedLightCount());
		ImGui::TextDisabled("最大3本の影マップ。距離フェードは床・壁の各位置でも計算します");
		int affectingLightCount = 0;
		for (int i = 0; i < CharacterTorchShadow::GetPlayerLightDebugCount(); ++i)
		{
			CharacterTorchShadow::LightDebugInfo info{};
			if (CharacterTorchShadow::GetPlayerLightDebug(i, info) && info.Attenuation > 0.0f)
				++affectingLightCount;
		}
		ImGui::Text("プレイヤーに届く松明: %d / 点光源の合計寄与: %.3f",
			affectingLightCount, CharacterTorchShadow::GetPlayerTotalLightContribution());
		if (ImGui::BeginTable("PlayerTorchLightingDebug", 9, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX))
		{
			ImGui::TableSetupColumn("松明");
			ImGui::TableSetupColumn("距離");
			ImGui::TableSetupColumn("範囲");
			ImGui::TableSetupColumn("元の強さ");
			ImGui::TableSetupColumn("減衰");
			ImGui::TableSetupColumn("最終寄与");
			ImGui::TableSetupColumn("影の影響");
			ImGui::TableSetupColumn("影の長さ");
			ImGui::TableSetupColumn("影の濃さ");
			ImGui::TableHeadersRow();
			for (int i = 0; i < CharacterTorchShadow::GetPlayerLightDebugCount(); ++i)
			{
				CharacterTorchShadow::LightDebugInfo info{};
				if (!CharacterTorchShadow::GetPlayerLightDebug(i, info)) continue;
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0); ImGui::Text("%02d", info.LightIndex + 1);
				ImGui::TableSetColumnIndex(1); ImGui::Text("%.2f", info.Distance);
				ImGui::TableSetColumnIndex(2); ImGui::Text("%.2f", info.Range);
				ImGui::TableSetColumnIndex(3); ImGui::Text("%.2f", info.BaseIntensity);
				ImGui::TableSetColumnIndex(4); ImGui::Text("%.3f", info.Attenuation);
				ImGui::TableSetColumnIndex(5); ImGui::Text("%.3f", info.FinalContribution);
				ImGui::TableSetColumnIndex(6); ImGui::Text("%.3f", info.ShadowInfluence);
				ImGui::TableSetColumnIndex(7); ImGui::Text("%.2f", info.ShadowLength);
				ImGui::TableSetColumnIndex(8); ImGui::Text("%.3f", info.ShadowOpacity);
			}
			ImGui::EndTable();
		}

		const char* mapSizeLabels[] = { "1024", "2048", "4096" };
		static int mapSizeIndex = shadow.MapSize <= 1024.0f ? 0 : (shadow.MapSize <= 2048.0f ? 1 : 2);
		ImGui::Combo("影マップ解像度（選択）", &mapSizeIndex, mapSizeLabels, 3);
		ImGui::SameLine();
		if (ImGui::Button("解像度を適用"))
			shadow.MapSize = mapSizeIndex == 0 ? 1024.0f : (mapSizeIndex == 1 ? 2048.0f : 4096.0f);

		ImGui::TextUnformatted("光の向き（シーンライトと共通）");
		SceneLightTuning& light = GameTuning::Light();
		DrawDirectionTool(light.Direction, SceneLightTuning{}.Direction);
		DrawFloatTool("影の描画範囲（幅・高さ）", shadow.AreaSize, defaults.AreaSize, 1.0f, 8.0f, 200.0f, "%.1f");
		DrawFloatTool("視線方向への先行距離", shadow.ForwardOffset, defaults.ForwardOffset, 0.5f, 0.0f, 26.0f, "%.1f");
		DrawFloatTool("影 Near", shadow.NearPlane, defaults.NearPlane, 0.1f, 0.01f, 50.0f, "%.2f");
		DrawFloatTool("影 Far", shadow.FarPlane, defaults.FarPlane, 1.0f, 10.0f, 400.0f, "%.1f");
		DrawFloatTool("影の深度補正", shadow.DepthBias, defaults.DepthBias, 25.0f, 0.0f, 10000.0f, "%.0f");
		DrawFloatTool("斜面に応じた影の補正", shadow.SlopeScaledDepthBias, defaults.SlopeScaledDepthBias, 0.05f, 0.0f, 10.0f, "%.2f");
		bool pcfEnabled = shadow.PcfEnabled >= 0.5f;
		if (ImGui::Checkbox("3x3 PCF", &pcfEnabled)) shadow.PcfEnabled = pcfEnabled ? 1.0f : 0.0f;
		DrawFloatTool("影のぼかし半径", shadow.PcfRadius, defaults.PcfRadius, 1.0f, 0.0f, 2.0f, "%.0f 画素");

		ImGui::SeparatorText("影描画の現在値");
		ImGui::Text("解像度: %d", Renderer::GetShadowMapSize());
		ImGui::Text("影を落とす物体・描画回数: %d / %d",
			Renderer::GetShadowCasterCount(), Renderer::GetShadowDrawCalls());
		ImGui::Text("CPUによる影描画: %.3f ms", Renderer::GetShadowPassMilliseconds());
		ImGui::Text("D3D11 デバッグ機能: %s", Renderer::IsDebugLayerEnabled() ? "ON" : "OFF / unavailable");
		if (ID3D11ShaderResourceView* preview = Renderer::GetShadowShaderResourceView())
		{
			ImGui::TextUnformatted("影マップのプレビュー（深度）");
			ImGui::Image(reinterpret_cast<ImTextureID>(preview), ImVec2(240.0f, 240.0f));
		}
		if (ImGui::Button("シャドウを初期値へ##ResetShadow")) shadow = defaults;
	}

	void DrawCameraSection()
	{
		// カメラ操作感と現在角度を確認するセクション。
		if (!ImGui::CollapsingHeader("カメラ調整・現在値", ImGuiTreeNodeFlags_DefaultOpen)) return;

		CameraTuning& cameraTuning = GameTuning::Camera();
		const CameraTuning defaults{};

		DrawFloatTool(
			"マウス感度",
			cameraTuning.MouseSensitivity,
			defaults.MouseSensitivity,
			0.01f,
			0.0f,
			5.0f,
			"%.2f");
		DrawFloatTool("カメラ距離", cameraTuning.Distance, defaults.Distance, 0.1f, 1.0f, 80.0f, "%.2f");
		DrawFloatTool("カメラ高さ", cameraTuning.Height, defaults.Height, 0.05f, -10.0f, 30.0f, "%.2f");
		DrawFloatTool("基本追従倍率", cameraTuning.FollowSpeed, defaults.FollowSpeed, 0.01f, 0.0f, 4.0f, "%.2f");
		DrawFloatTool("位置追従の滑らかさ", cameraTuning.PositionSmoothTimeSec, defaults.PositionSmoothTimeSec, 0.005f, 0.0f, 2.0f, "%.3f 秒");
		DrawFloatTool("マウス左右速度", cameraTuning.YawSpeed, defaults.YawSpeed, 0.0001f, 0.0f, 0.0500f, "%.4f");
		DrawFloatTool("マウス上下速度", cameraTuning.PitchSpeed, defaults.PitchSpeed, 0.0001f, 0.0f, 0.0500f, "%.4f");
		DrawFloatTool("右スティック左右速度", cameraTuning.StickYawSpeed, defaults.StickYawSpeed, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("右スティック上下速度", cameraTuning.StickPitchSpeed, defaults.StickPitchSpeed, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("上下角度 下限", cameraTuning.MinPitchDeg, defaults.MinPitchDeg, 0.5f, -89.0f, 89.0f, "%.1f");
		DrawFloatTool("上下角度 上限", cameraTuning.MaxPitchDeg, defaults.MaxPitchDeg, 0.5f, -89.0f, 89.0f, "%.1f");
		ImGui::SeparatorText("壁際の視認性");
		bool cameraCollision=cameraTuning.CollisionEnabled>=.5f;
		if(ImGui::Checkbox("壁・柱でカメラを押し戻す",&cameraCollision))cameraTuning.CollisionEnabled=cameraCollision?1.f:0.f;
		DrawFloatTool("壁接触後の距離復帰速度", cameraTuning.CollisionRecoverySpeed, defaults.CollisionRecoverySpeed, 0.1f, 0.0f, 50.0f, "%.1f u/s");
		DrawFloatTool("カメラ当たり半径", cameraTuning.CollisionRadius, defaults.CollisionRadius, 0.01f, 0.12f, 5.0f, "%.2f");
		bool wallFade=cameraTuning.WallFadeEnabled>=.5f;
		if(ImGui::Checkbox("プレイヤー・敵を隠す壁を半透明にする",&wallFade))cameraTuning.WallFadeEnabled=wallFade?1.f:0.f;
		bool wallPassThrough = cameraTuning.WallPassThroughEnabled >= .5f;
		ImGui::BeginDisabled(!cameraCollision || !wallFade || cameraTuning.WallOpacity >= .999f);
		if (ImGui::Checkbox("半透明の壁・柱をカメラだけ通過", &wallPassThrough))
			cameraTuning.WallPassThroughEnabled = wallPassThrough ? 1.f : 0.f;
		ImGui::EndDisabled();
		DrawFloatTool("壁の透過時の不透明度",cameraTuning.WallOpacity,defaults.WallOpacity,.01f,0.f,1.f,"%.2f");
		DrawFloatTool("松明の透過時の不透明度",cameraTuning.TorchFadeOpacity,defaults.TorchFadeOpacity,.01f,0.f,1.f,"%.2f");
		ImGui::TextDisabled("0＝完全に透明、1＝完全に不透明。壁と松明を個別に調整できます。");
		ImGui::TextDisabled("カメラは床・天井に入りません。移動や攻撃の壁判定は残ります。");
		ImGui::SeparatorText("致命攻撃のカメラ");
		DrawFloatTool("敵の肩へ寄る距離", cameraTuning.RiposteCameraDistance, defaults.RiposteCameraDistance, .05f, .6f, 8.f, "%.2f m");
		DrawFloatTool("敵の周囲を回り込む角度", cameraTuning.RiposteCameraOrbitDeg, defaults.RiposteCameraOrbitDeg, 1.f, -140.f, 140.f, "%.1f 度");
		DrawFloatTool("寄ったカメラの高さ", cameraTuning.RiposteCameraEyeHeight, defaults.RiposteCameraEyeHeight, .05f, 1.f, 7.f, "%.2f m");
		DrawFloatTool("上半身を映す注視高さ", cameraTuning.RiposteCameraFocusHeight, defaults.RiposteCameraFocusHeight, .05f, 1.f, 7.f, "%.2f m");
		DrawFloatTool("寄る・戻る時間", cameraTuning.RiposteCameraBlendSec, defaults.RiposteCameraBlendSec, .01f, .05f, 1.f, "%.2f 秒");
		ImGui::TextWrapped("寄る距離を小さくするとアップになります。角度は正で敵の右肩側、負で左肩側へ回ります。DebugビルドではF1画面を開き、近くの敵（3.5以内）に向けてKで致命攻撃を試せます。入力欄の編集中は発動しません。");
		DrawFloatTool("壁が透ける時間",cameraTuning.WallFadeInSec,defaults.WallFadeInSec,.01f,.01f,2.f,"%.2f s");
		DrawFloatTool("壁が戻る時間",cameraTuning.WallFadeOutSec,defaults.WallFadeOutSec,.01f,.01f,2.f,"%.2f s");
		DrawFloatTool("人物の周囲の判定幅",cameraTuning.WallFadeRadius,defaults.WallFadeRadius,.05f,0.f,3.f,"%.2f");
		DrawFloatTool("敵を見せる範囲",cameraTuning.WallFadeEnemyRange,defaults.WallFadeEnemyRange,.5f,1.f,80.f,"%.1f");
		if(auto* game=Game::GetInstance())if(auto* ground=game->GetFirstObject<FieldGround>())ImGui::Text("半透明中の壁・柱: %zu",ground->GetFadedWallCount());
		ImGui::SeparatorText("ロックオンカメラ");
		DrawFloatTool("自動左右追従ゲイン", cameraTuning.LockOnCameraYawSpeed, defaults.LockOnCameraYawSpeed, 0.05f, 0.0f, 12.0f, "%.2f");
		DrawFloatTool("自動左右追従 最大速度", cameraTuning.LockOnCameraMaxYawSpeed, defaults.LockOnCameraMaxYawSpeed, 0.05f, 0.0f, 6.0f, "%.2f rad/s");
		DrawFloatTool("自動左右追従 加速度", cameraTuning.LockOnCameraYawAcceleration, defaults.LockOnCameraYawAcceleration, 0.1f, 0.0f, 20.0f, "%.2f rad/s2");
		DrawFloatTool("対象Yaw平滑速度", cameraTuning.LockOnTargetYawSmoothingSpeed, defaults.LockOnTargetYawSmoothingSpeed, 0.05f, 0.0f, 12.0f, "%.2f rad/s");
		DrawFloatTool("Yawデッドゾーン", cameraTuning.LockOnYawDeadZoneDeg, defaults.LockOnYawDeadZoneDeg, 0.1f, 0.0f, 30.0f, "%.1f 度");
		DrawFloatTool("横旋回が遅くなる角度", cameraTuning.LockOnYawSlowThresholdDeg, defaults.LockOnYawSlowThresholdDeg, 0.5f, 1.0f, 120.0f, "%.1f 度");
		DrawFloatTool("横旋回が速くなる角度", cameraTuning.LockOnYawFastThresholdDeg, defaults.LockOnYawFastThresholdDeg, 0.5f, 2.0f, 179.0f, "%.1f 度");
		DrawFloatTool("遅い横旋回の速度倍率", cameraTuning.LockOnYawSlowSpeedScale, defaults.LockOnYawSlowSpeedScale, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("通常の横旋回の速度倍率", cameraTuning.LockOnYawNormalSpeedScale, defaults.LockOnYawNormalSpeedScale, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("自動上下追従速度", cameraTuning.LockOnCameraPitchSpeed, defaults.LockOnCameraPitchSpeed, 0.01f, 0.0f, 3.0f, "%.2f rad/s");
		DrawFloatTool("自動上下追従加速度", cameraTuning.LockOnCameraPitchAcceleration, defaults.LockOnCameraPitchAcceleration, 0.05f, 0.0f, 10.0f, "%.2f rad/s2");
		DrawFloatTool("縦追従の高さ無反応域", cameraTuning.LockOnPitchHeightDeadZone, defaults.LockOnPitchHeightDeadZone, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("縦追従への高さの影響", cameraTuning.LockOnPitchHeightInfluence, defaults.LockOnPitchHeightInfluence, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("近距離のしきい値", cameraTuning.LockOnCloseDistance, defaults.LockOnCloseDistance, 0.1f, 0.1f, 30.0f, "%.1f");
		DrawFloatTool("近距離の横旋回倍率", cameraTuning.LockOnCloseYawSpeedScale, defaults.LockOnCloseYawSpeedScale, 0.01f, 0.1f, 1.0f, "%.2f");
		DrawFloatTool("手動操作後の復帰待ち", cameraTuning.LockOnManualReturnDelaySec, defaults.LockOnManualReturnDelaySec, 0.01f, 0.0f, 2.0f, "%.2f 秒");
		DrawFloatTool("ロックオン注視の速さ", cameraTuning.LockOnFocusSpeed, defaults.LockOnFocusSpeed, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("ロック対象高さ", cameraTuning.LockOnTargetHeight, defaults.LockOnTargetHeight, 0.05f, -5.0f, 20.0f, "%.2f");
		DrawFloatTool("ロック対象の画面内高さ補正", cameraTuning.LockOnTargetScreenYOffset, defaults.LockOnTargetScreenYOffset, 0.05f, -5.0f, 5.0f, "%.2f");
		DrawFloatTool("ロック注視 左右の滑らかさ", cameraTuning.LockOnViewHorizontalSmoothTimeSec, defaults.LockOnViewHorizontalSmoothTimeSec, 0.005f, 0.0f, 2.0f, "%.3f 秒");
		DrawFloatTool("ロック注視 上下の滑らかさ", cameraTuning.LockOnViewVerticalSmoothTimeSec, defaults.LockOnViewVerticalSmoothTimeSec, 0.005f, 0.0f, 2.0f, "%.3f 秒");
		DrawFloatTool("敵の画面右寄せ角度", cameraTuning.LockOnEnemyScreenRightDeg, defaults.LockOnEnemyScreenRightDeg, 0.25f, -30.0f, 30.0f, "%.1f 度");
		DrawFloatTool("敵への注視比率", cameraTuning.LockOnFocusWeight, defaults.LockOnFocusWeight, 0.01f, 0.0f, 1.0f, "%.2f");
		if (ImGui::Button("ロックオンカメラだけ初期値へ##ResetLockOnCamera"))
		{
			cameraTuning.LockOnCameraYawSpeed = defaults.LockOnCameraYawSpeed;
			cameraTuning.LockOnCameraMaxYawSpeed = defaults.LockOnCameraMaxYawSpeed;
			cameraTuning.LockOnCameraYawAcceleration = defaults.LockOnCameraYawAcceleration;
			cameraTuning.LockOnTargetYawSmoothingSpeed = defaults.LockOnTargetYawSmoothingSpeed;
			cameraTuning.LockOnYawDeadZoneDeg = defaults.LockOnYawDeadZoneDeg;
			cameraTuning.LockOnYawSlowThresholdDeg = defaults.LockOnYawSlowThresholdDeg;
			cameraTuning.LockOnYawFastThresholdDeg = defaults.LockOnYawFastThresholdDeg;
			cameraTuning.LockOnYawSlowSpeedScale = defaults.LockOnYawSlowSpeedScale;
			cameraTuning.LockOnYawNormalSpeedScale = defaults.LockOnYawNormalSpeedScale;
			cameraTuning.LockOnCameraPitchSpeed = defaults.LockOnCameraPitchSpeed;
			cameraTuning.LockOnCameraPitchAcceleration = defaults.LockOnCameraPitchAcceleration;
			cameraTuning.LockOnPitchHeightDeadZone = defaults.LockOnPitchHeightDeadZone;
			cameraTuning.LockOnPitchHeightInfluence = defaults.LockOnPitchHeightInfluence;
			cameraTuning.LockOnCloseDistance = defaults.LockOnCloseDistance;
			cameraTuning.LockOnCloseYawSpeedScale = defaults.LockOnCloseYawSpeedScale;
			cameraTuning.LockOnManualReturnDelaySec = defaults.LockOnManualReturnDelaySec;
			cameraTuning.LockOnFocusSpeed = defaults.LockOnFocusSpeed;
			cameraTuning.LockOnTargetHeight = defaults.LockOnTargetHeight;
			cameraTuning.LockOnTargetScreenYOffset = defaults.LockOnTargetScreenYOffset;
			cameraTuning.LockOnViewHorizontalSmoothTimeSec = defaults.LockOnViewHorizontalSmoothTimeSec;
			cameraTuning.LockOnViewVerticalSmoothTimeSec = defaults.LockOnViewVerticalSmoothTimeSec;
			cameraTuning.LockOnEnemyScreenRightDeg = defaults.LockOnEnemyScreenRightDeg;
			cameraTuning.LockOnFocusWeight = defaults.LockOnFocusWeight;
		}
		if (ImGui::Button("カメラを初期値へ##ResetCamera"))
		{
			cameraTuning = defaults;
		}
		ImGui::SeparatorText("カメラ現在値（読み取り専用）");

		Camera* camera = Game::GetInstance() ? Game::GetInstance()->GetCamera() : nullptr;
		if (!camera)
		{
			// タイトル初期化中など、カメラ取得前に描画されても落ちないようにする。
			ImGui::TextUnformatted("このシーンにカメラがありません。");
			return;
		}

		// 角度はラジアンではなく度数で出す。調整中に直感的に確認しやすくするため。
		ImGui::Text("横角度: %.1f 度", DirectX::XMConvertToDegrees(camera->GetYaw()));
		ImGui::Text("縦角度: %.1f 度", DirectX::XMConvertToDegrees(camera->GetPitch()));
		ImGui::Text("カメラ距離（希望・衝突後）: %.2f / %.2f", camera->GetDistance(), camera->GetCollisionDistance());
		ImGui::Text("高さ: %.2f", camera->GetTargetHeight());
		ImGui::Text("ロック・注視補間: %s / %.2f", camera->IsLockOnEnabled() ? "ON" : "OFF", camera->GetLockOnFocusBlend());
		ImGui::Text("手動操作後の復帰待ち: %.2f 秒", camera->GetLockOnManualReturnDelayRemainingSec());
		ImGui::Text("ロック対象までの距離: %.2f", camera->GetLockOnTargetDistance());
		ImGui::Text("目標横角度（補正前・後）: %.1f / %.1f 度",
			DirectX::XMConvertToDegrees(camera->GetLockOnRawTargetYaw()),
			DirectX::XMConvertToDegrees(camera->GetLockOnTargetYaw()));
		ImGui::Text("横角度の差・速度: %.1f 度 / %.2f 度/秒",
			DirectX::XMConvertToDegrees(camera->GetLockOnYawDifference()),
			DirectX::XMConvertToDegrees(camera->GetLockOnYawVelocity()));
		ImGui::Text("目標縦角度・差: %.1f / %.1f 度",
			DirectX::XMConvertToDegrees(camera->GetLockOnTargetPitch()),
			DirectX::XMConvertToDegrees(camera->GetLockOnPitchDifference()));
		ImGui::Text("縦角度の速度: %.2f 度/秒",
			DirectX::XMConvertToDegrees(camera->GetLockOnPitchVelocity()));
		const DirectX::SimpleMath::Vector3 lockPoint = camera->GetLockOnPoint();
		const DirectX::SimpleMath::Vector3 desiredPosition = camera->GetDesiredPosition();
		const DirectX::SimpleMath::Vector3 viewFocus = camera->GetViewFocus();
		const DirectX::SimpleMath::Vector3 desiredViewFocus = camera->GetDesiredViewFocus();
		const DirectX::SimpleMath::Vector3 cameraForward = camera->GetForwardXZ();
		ImGui::Text("ロック位置: %.2f, %.2f, %.2f", lockPoint.x, lockPoint.y, lockPoint.z);
		ImGui::Text("希望カメラ位置: %.2f, %.2f, %.2f", desiredPosition.x, desiredPosition.y, desiredPosition.z);
		ImGui::Text("実際のカメラ位置: %.2f, %.2f, %.2f", camera->GetPosition().x, camera->GetPosition().y, camera->GetPosition().z);
		ImGui::Text("現在の注視位置: %.2f, %.2f, %.2f", viewFocus.x, viewFocus.y, viewFocus.z);
		ImGui::Text("希望の注視位置: %.2f, %.2f, %.2f", desiredViewFocus.x, desiredViewFocus.y, desiredViewFocus.z);
		ImGui::Text("カメラの水平前方: %.3f, %.3f, %.3f", cameraForward.x, cameraForward.y, cameraForward.z);
		ImGui::TextUnformatted("カメラの縦横角度は移動入力の基準軸だけを変え、プレイヤーを直接回転させません。");
	}

	void DrawAnimationPhaseTuning(
		const char* label,
		AnimationPhaseTuning& phase,
		const AnimationPhaseTuning& defaults)
	{
		if (!ImGui::TreeNode(label)) return;
		DrawFloatTool("区間Aの終わり", phase.AEnd, defaults.AEnd, 0.005f, 0.01f, 0.97f, "%.3f");
		DrawFloatTool("区間Bの終わり", phase.BEnd, defaults.BEnd, 0.005f, 0.02f, 0.99f, "%.3f");
		DrawFloatTool("区間Aの速度", phase.ASpeed, defaults.ASpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("区間Bの速度", phase.BSpeed, defaults.BSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("区間Cの速度", phase.CSpeed, defaults.CSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		phase.AEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		phase.BEnd = std::clamp(phase.BEnd, phase.AEnd + 0.01f, 0.99f);
		phase.ASpeed = std::clamp(phase.ASpeed, 0.10f, 4.0f);
		phase.BSpeed = std::clamp(phase.BSpeed, 0.10f, 4.0f);
		phase.CSpeed = std::clamp(phase.CSpeed, 0.10f, 4.0f);
		ImGui::TreePop();
	}

	void DrawAnimationSection()
	{
		// 状態ごとのアニメーション速度をまとめて調整するセクション。
		// 攻撃判定や回避移動の時間と見た目の動きを合わせるために使う。
		AnimationTuning& animation = GameTuning::Animation();
		const AnimationTuning defaults{};

		if (!ImGui::CollapsingHeader("アニメーション調整")) return;

		DrawFloatTool("待機の再生速度", animation.IdleSpeed, defaults.IdleSpeed, 0.01f, 0.1f, 5.0f, "%.2f");
		ImGui::TextUnformatted("歩行の再生倍率");
		DrawFloatTool("歩行の最低倍率", animation.WalkSpeedMin, defaults.WalkSpeedMin, 0.01f, 0.1f, 3.0f, "%.2f");
		DrawFloatTool("歩行の通常倍率", animation.WalkSpeedNormal, defaults.WalkSpeedNormal, 0.01f, 0.1f, 3.0f, "%.2f");
		DrawFloatTool("歩行の最高倍率", animation.WalkSpeedMax, defaults.WalkSpeedMax, 0.01f, 0.1f, 3.0f, "%.2f");
		ImGui::TextUnformatted("走行の再生倍率");
		DrawFloatTool("走行の最低倍率", animation.RunSpeedMin, defaults.RunSpeedMin, 0.01f, 0.1f, 3.0f, "%.2f");
		DrawFloatTool("走行の通常倍率", animation.RunSpeedNormal, defaults.RunSpeedNormal, 0.01f, 0.1f, 3.0f, "%.2f");
		DrawFloatTool("走行の最高倍率", animation.RunSpeedMax, defaults.RunSpeedMax, 0.01f, 0.1f, 3.0f, "%.2f");
		ImGui::TextUnformatted("攻撃の再生は下にある予備動作・振り・硬直の時間で決まります。");
		DrawFloatTool("回避の再生速度", animation.DodgeSpeed, defaults.DodgeSpeed, 0.01f, 0.1f, 5.0f, "%.2f");
		DrawFloatTool("予備の補間時間 [秒]", animation.BlendSec, defaults.BlendSec, 0.01f, 0.0f, 2.0f, "%.2f");
		DrawFloatTool("移動同士の補間時間 [秒]", animation.LocomotionBlendSec, defaults.LocomotionBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		int crossFadeMethod = static_cast<int>(std::clamp(animation.CrossFadeMethod,0.f,4.f));
		ImGui::TextUnformatted("クロスフェード方式");
		if (ImGui::RadioButton("従来の頂点補間", crossFadeMethod == 0))
		{
			animation.CrossFadeMethod = 0.0f;
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("骨のローカル姿勢補間", crossFadeMethod == 1))
		{
			animation.CrossFadeMethod = 1.0f;
		}
        ImGui::SameLine();
        if(ImGui::RadioButton("速度を引き継ぐLocal Pose",crossFadeMethod==2))animation.CrossFadeMethod=2.f;
        if(ImGui::RadioButton("接地優先・上半身の速度減衰",crossFadeMethod==3))animation.CrossFadeMethod=3.f;
        if(ImGui::RadioButton("次の動きを保って接続",crossFadeMethod==AnimationTransition::IncomingMotionOffset))
            animation.CrossFadeMethod=AnimationTransition::IncomingMotionOffset;
        ImGui::TextDisabled("次の動きを保つ方式は、接続点での関節の差だけを徐々に消します。");
        if(ImGui::TreeNode("接続ごとの補間方式")){
            const char* labels[]={"移動同士","移動から攻撃","攻撃3→2","攻撃1→3","攻撃終了","回避終了","パリィ→自動2段目"};
            const char* methods[]={"全体設定を継承","旧・頂点混合","Local Pose","速度を引き継ぐLocal Pose","接地優先・上半身の速度減衰","次の動きを保って接続"};
            for(int transition=0;transition<7;++transition){
                int selected=static_cast<int>(animation.TransitionBlendMethod[transition])+1;
                if(ImGui::Combo(labels[transition],&selected,methods,IM_ARRAYSIZE(methods)))animation.TransitionBlendMethod[transition]=static_cast<float>(selected-1);
            }
            ImGui::TextDisabled("方式は次の接続から反映。工房の前後比較も同じ設定を使います。");
            ImGui::TreePop();
        }
		DrawFloatTool("行動へ入る補間時間 [秒]", animation.ActionEnterBlendSec, defaults.ActionEnterBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("行動から戻る補間時間 [秒]", animation.ActionExitBlendSec, defaults.ActionExitBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("回避へ入る補間時間 [秒]", animation.DodgeEnterBlendSec, defaults.DodgeEnterBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("回避から戻る補間時間 [秒]", animation.DodgeExitBlendSec, defaults.DodgeExitBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("ジャンプから戻る補間時間 [秒]", animation.JumpExitBlendSec, defaults.JumpExitBlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		DrawFloatTool("攻撃2から3への補間時間 [秒]", animation.Attack2To3BlendSec, defaults.Attack2To3BlendSec, 0.005f, 0.0f, 0.5f, "%.3f");
		const float currentAttack3To2Blend = animation.GetAttack3To2VisualBlendSec();
		float attack3To2Blend = currentAttack3To2Blend;
		DrawFloatTool("攻撃3 → 2 の補間時間", attack3To2Blend, animation.Attack1To2BlendSec, 0.005f, 0.0f, 1.0f, "%.3f 秒");
		if (attack3To2Blend != currentAttack3To2Blend) animation.Attack3To2VisualBlendSec = attack3To2Blend;
		ImGui::TextDisabled("補間時間を変えても踏み込みのタイミングは維持し、補間は振り始めまでに終えます。");
		DrawFloatTool("攻撃2の開始位置 [進行率]", animation.Attack2StartNormalizedTime, defaults.Attack2StartNormalizedTime, 0.005f, 0.0f, 0.4f, "%.3f");
		DrawFloatTool("攻撃3の開始位置 [進行率]", animation.Attack3StartNormalizedTime, defaults.Attack3StartNormalizedTime, 0.005f, 0.0f, 0.4f, "%.3f");
		ImGui::SeparatorText("三段階の再生");
		ImGui::TextUnformatted("ジャンプでは区間Aの終わりが離地、区間Bの終わりが着地です。");
		DrawAnimationPhaseTuning("Idle", animation.IdlePhase, defaults.IdlePhase);
		DrawAnimationPhaseTuning("Walk", animation.WalkPhase, defaults.WalkPhase);
		DrawAnimationPhaseTuning("Run", animation.RunPhase, defaults.RunPhase);
		DrawAnimationPhaseTuning("Jump", animation.JumpPhase, defaults.JumpPhase);
		DrawAnimationPhaseTuning("Attack1", animation.Attack1Phase, defaults.Attack1Phase);
		DrawAnimationPhaseTuning("Attack2", animation.Attack2Phase, defaults.Attack2Phase);
		DrawAnimationPhaseTuning("Attack3", animation.Attack3Phase, defaults.Attack3Phase);
		DrawAnimationPhaseTuning("Step (reserved)", animation.StepPhase, defaults.StepPhase);
		DrawAnimationPhaseTuning("Dodge", animation.DodgePhase, defaults.DodgePhase);
		DrawAnimationPhaseTuning("Hit Reaction", animation.HitPhase, defaults.HitPhase);
		DrawAnimationPhaseTuning("Death", animation.DeathPhase, defaults.DeathPhase);

		if (ImGui::Button("アニメーション設定を初期化"))
		{
			animation = defaults;
		}
	}

	void DrawAttackDurationTimeline(
		int attackStep,
		float& startupSec,
		float& activeSec,
		float& recoverySec,
		const Player* player,
		float* holdSec = nullptr)
	{
		ImGui::PushID(attackStep);
		const std::string label = "Attack" + std::to_string(attackStep);
		// Attack1 の holdSec は「押下から最大溜めまでの合計時間」。表示上だけ
		// Raise と ChargeHold に分解し、二重加算しない。
		float chargePhaseSec = holdSec ? (std::max)(*holdSec - startupSec, 0.001f) : 0.0f;
		float totalSec = startupSec + chargePhaseSec + activeSec + recoverySec;
		const float oldTotalSec = (std::max)(totalSec, 0.03f);
		if (ImGui::DragFloat("全体時間 [秒]", &totalSec, 0.01f, 0.10f, 5.0f, "%.3f 秒"))
		{
			totalSec = std::clamp(totalSec, 0.10f, 5.0f);
			// ゲームStateだけ先に終わらないよう、既存区間の比率を保って全体時間を変更する。
			const float startupRatio = startupSec / oldTotalSec;
			const float holdRatio = holdSec ? chargePhaseSec / oldTotalSec : 0.0f;
			const float activeRatio = activeSec / oldTotalSec;
			startupSec = (std::max)(0.01f, totalSec * startupRatio);
			if (holdSec)
			{
				chargePhaseSec = (std::max)(0.01f, totalSec * holdRatio);
				*holdSec = startupSec + chargePhaseSec;
			}
			activeSec = (std::max)(0.01f, totalSec * activeRatio);
			recoverySec = (std::max)(0.01f,
				totalSec - startupSec - chargePhaseSec - activeSec);
		}

		const bool isCurrentAttack = player && player->GetAttackStep() == attackStep;
        const float displayRecovery=player?(isCurrentAttack?player->GetEffectiveAttackRecoverySeconds(attackStep):player->GetAttackPreviewRecoverySeconds(attackStep,holdSec!=nullptr,holdSec?*holdSec:startupSec)):recoverySec;
        float displayHold=chargePhaseSec;
		float normalized = isCurrentAttack ? player->GetActionNormalizedTime() : 0.0f;
		int activePhase = -1;
		if (isCurrentAttack)
		{
			const PlayerActionState state = player->GetActionState();
			const bool isActive = state == PlayerActionState::Attack1Active ||
				state == PlayerActionState::Attack2Active || state == PlayerActionState::Attack3Active;
			const bool isRecovery = state == PlayerActionState::Attack1Recovery ||
				state == PlayerActionState::Attack2Recovery || state == PlayerActionState::Attack3Recovery;
			if (holdSec)
			{
				const float phaseSeconds = player->GetActionPhaseSeconds();
                if(isActive || isRecovery)displayHold=(std::max)(0.f,player->GetEffectiveAttackStartupSeconds(attackStep)-startupSec);
                const float displayPrefix=startupSec+displayHold;
				const ChargeAttackPhase chargePhase = player->GetChargeAttackPhase();
				activePhase = chargePhase == ChargeAttackPhase::Raise ? 0 :
					chargePhase == ChargeAttackPhase::ChargeHold ? 1 :
					chargePhase == ChargeAttackPhase::Active ? 2 :
					chargePhase == ChargeAttackPhase::Recovery ? 3 : -1;
				float elapsedSec = 0.0f;
				if (activePhase >= 0 && activePhase <= 1)
					elapsedSec = player->GetCurrentChargeTimeSec();
				else if (activePhase == 2)
					elapsedSec = displayPrefix + phaseSeconds;
				else if (activePhase == 3)
					elapsedSec = displayPrefix + activeSec + phaseSeconds;
				else
				{
					// チャージ入力を使わない攻撃1の再生経路は従来Stateで表示する。
					activePhase = isActive ? 2 : isRecovery ? 3 : 0;
					elapsedSec = activePhase == 0 ? phaseSeconds :
						activePhase == 2 ? displayPrefix + phaseSeconds :
						displayPrefix + activeSec + phaseSeconds;
				}
				normalized = std::clamp(elapsedSec / (std::max)(displayPrefix+activeSec+displayRecovery, 0.001f), 0.0f, 1.0f);
			}
			else
			{
				activePhase = isActive ? 1 : isRecovery ? 2 : 0;
			}
		}
		if (holdSec)
		{
			const float durations[] = { startupSec, displayHold, activeSec, displayRecovery };
			const char* phaseNames[] = { "構え", "溜め維持", "振り", "硬直" };
			DrawSegmentedTimeline(label.c_str(), phaseNames, durations, 4, normalized, activePhase);
			ImGui::Text("構え %.3f / 溜め維持 %.3f / 自動発動 %.3f / 振り %.3f / 硬直 %.3f 秒",
				startupSec, displayHold, startupSec+displayHold, activeSec, displayRecovery);
		}
		else
		{
			const float durations[] = { startupSec, activeSec, displayRecovery };
			const char* phaseNames[] = { "予備動作", "振り", "硬直" };
			DrawSegmentedTimeline(label.c_str(), phaseNames, durations, 3, normalized, activePhase);
			const float startupEnd = startupSec;
			const float activeEnd = startupSec + activeSec;
			const float completion = startupSec + activeSec + displayRecovery;
			ImGui::Text("0.000  |  Startup end %.3f  |  Active end %.3f  |  Complete %.3f sec",
				startupEnd, activeEnd, completion);
		}
        ImGui::TextDisabled("硬直：元設定 %.3f秒 → 区間編集後 %.3f秒",recoverySec,displayRecovery);
		ImGui::PopID();
	}

	void DrawAnimationTuningTab()
	{
		AnimationTuning& animation = GameTuning::Animation();
		const AnimationTuning defaults{};
		Player* player = FindDebugPlayer();
		if (player)
		{
			ImGui::Text("現在のモーション: %s", player->GetCurrentAnimationClipName());
			ImGui::Text("時刻・進行率: %.3f / %.3f 秒（%.3f）",
				player->GetAnimationTimeSeconds(), player->GetAnimationDurationSeconds(), player->GetAnimationNormalizedTime());
			ImGui::Text("再生倍率・区間: %.3f / %s", player->GetAnimationPlaybackRate(), player->GetAnimationPhaseName());
			DrawCurrentAnimationPhaseTimeline(*player);
		}

		ImGui::SeparatorText("攻撃完了タイムライン");
		PlayerActionTuning& action = GameTuning::Action();
		const PlayerActionTuning actionDefaults{};
		ImGui::SeparatorText("攻撃1 振り上げ・溜め");
		DrawFloatTool("攻撃1 速度（溜めあり・既存値）", animation.Attack1Speed, defaults.Attack1Speed, 0.05f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("攻撃1 速度（溜めなし）", animation.Attack1NoChargeSpeed, defaults.Attack1NoChargeSpeed, 0.05f, 0.10f, 4.0f, "%.2f");
		if (player) ImGui::Text("現在Phase: %s", player->GetChargeAttackPhaseName());
		ImGui::TextWrapped("R2 / RTまたは右クリックで開始した攻撃1は溜め対応です。短押しでも攻撃できます。攻撃1の溜めなし速度はチャージ入力を使わない再生経路用で、判定時間は変更しません。");
		DrawFloatTool("構えの時間", action.Attack1RaiseSec, actionDefaults.Attack1RaiseSec, 0.01f, 0.01f, 3.0f, "%.2f 秒");
		DrawFloatTool("最大溜め時間 / 自動攻撃", action.Attack1ChargeSec, actionDefaults.Attack1ChargeSec, 0.01f, 0.01f, 3.0f, "%.2f 秒");
		DrawFloatTool("溜め威力開始時間", action.Attack1ChargeThresholdSec, actionDefaults.Attack1ChargeThresholdSec, 0.01f, 0.0f, 3.0f, "%.2f 秒");
		action.Attack1ChargeSec = (std::max)(action.Attack1ChargeSec, action.Attack1RaiseSec + 0.001f);
		action.Attack1ChargeThresholdSec = (std::min)(
			action.Attack1ChargeThresholdSec, action.Attack1ChargeSec - 0.001f);
		DrawFloatTool("構えの終了位置 [FBX進行率]", animation.Attack1RaiseEndNormalizedTime, defaults.Attack1RaiseEndNormalizedTime, 0.005f, 0.001f, 0.96f, "%.3f");
		DrawFloatTool("構えの再生速度", animation.Attack1RaisePlaybackSpeed, defaults.Attack1RaisePlaybackSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("溜め維持の再生速度", animation.Attack1ChargePlaybackSpeed, defaults.Attack1ChargePlaybackSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("攻撃1の振り時間 [秒]", action.AttackActiveSec, actionDefaults.AttackActiveSec, 0.01f, 0.01f, 3.0f, "%.2f 秒");
		DrawFloatTool("振りの再生速度", animation.Attack1ActivePlaybackSpeed, defaults.Attack1ActivePlaybackSpeed, 0.05f, 0.25f, 4.0f, "%.2f");
		animation.Attack1RaiseEndNormalizedTime = (std::min)(
			animation.Attack1RaiseEndNormalizedTime,
			animation.Attack1Phase.AEnd - 0.001f);
		ImGui::TextWrapped("R2 / RTまたは右クリック押下でRaiseを開始します。Raise途中で離した場合も待機せず、その時点のPoseからActiveへ接続します。最大溜めでは一度だけ自動攻撃し、Hit WindowはActive内に維持されます。");
		DrawAttackDurationTimeline(1, action.Attack1RaiseSec, action.AttackActiveSec, action.AttackRecoverySec, player, &action.Attack1ChargeSec);
		DrawAttackDurationTimeline(2, action.Attack2AnticipationSec, action.Attack2ActiveSec, action.Attack2RecoverySec, player);
		DrawAttackDurationTimeline(3, action.Attack3AnticipationSec, action.Attack3ActiveSec, action.Attack3RecoverySec, player);
		ImGui::TextWrapped("攻撃1: RaiseとChargeHoldは連続してPhase A終端へ進みます。設定した最大溜め時間でActiveへ自動遷移し、コンボ入力はRecovery終了時に実行されます。");

		static int selectedAnimation = 0;
		const char* displayNames[] =
		{
			"Idle", "Walk", "Run", "Jump", "Attack1", "Attack2", "Attack3",
			"Step (reserved)", "Dodge", "Hit Reaction", "Death"
		};
		const char* clipNames[] =
		{
			"Idle", "Walk", "Run", "Jump", "Attack01", "Attack02", "Attack03",
			"Step", "DodgeForward", "HitReaction", "Death"
		};
		AnimationPhaseTuning* phases[] =
		{
			&animation.IdlePhase, &animation.WalkPhase, &animation.RunPhase, &animation.JumpPhase,
			&animation.Attack1Phase, &animation.Attack2Phase, &animation.Attack3Phase,
			&animation.StepPhase, &animation.DodgePhase, &animation.HitPhase, &animation.DeathPhase
		};
		const AnimationPhaseTuning* defaultPhases[] =
		{
			&defaults.IdlePhase, &defaults.WalkPhase, &defaults.RunPhase, &defaults.JumpPhase,
			&defaults.Attack1Phase, &defaults.Attack2Phase, &defaults.Attack3Phase,
			&defaults.StepPhase, &defaults.DodgePhase, &defaults.HitPhase, &defaults.DeathPhase
		};
		ImGui::SeparatorText("選択中のアニメーション");
		ImGui::Combo("アニメーション", &selectedAnimation, displayNames, IM_ARRAYSIZE(displayNames));
		if (player && ImGui::Button("現在のモーションを選択"))
		{
			for (int i = 0; i < IM_ARRAYSIZE(clipNames); ++i)
			{
				if (std::string(player->GetCurrentAnimationClipName()) == clipNames[i])
				{
					selectedAnimation = i;
					break;
				}
			}
		}

		AnimationPhaseTuning& phase = *phases[selectedAnimation];
		const AnimationPhaseTuning& defaultPhase = *defaultPhases[selectedAnimation];
		phase.AEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		phase.BEnd = std::clamp(phase.BEnd, phase.AEnd + 0.01f, 0.99f);
		const float ranges[] = { phase.AEnd, phase.BEnd - phase.AEnd, 1.0f - phase.BEnd };
		const char* genericNames[] = { "Phase A", "Phase B", "Phase C" };
		const char* attackNames[] = { "予備動作", "振り", "硬直" };
		const char* jumpNames[] = { "Preparation", "Airborne", "Landing" };
		const char* dodgeNames[] = { "開始", "移動", "硬直" };
		const char* const* phaseNames = genericNames;
		if (selectedAnimation >= 4 && selectedAnimation <= 6) phaseNames = attackNames;
		else if (selectedAnimation == 3) phaseNames = jumpNames;
		else if (selectedAnimation == 7 || selectedAnimation == 8) phaseNames = dodgeNames;
		const bool showingCurrent = player && std::string(player->GetCurrentAnimationClipName()) == clipNames[selectedAnimation];
		const float marker = showingCurrent ? player->GetAnimationNormalizedTime() : 0.0f;
		DrawSegmentedTimeline(displayNames[selectedAnimation], phaseNames, ranges, 3, marker,
			marker < phase.AEnd ? 0 : marker < phase.BEnd ? 1 : 2);

		ImGui::PushID(selectedAnimation);
		DrawFloatTool("区間Aの終わり", phase.AEnd, defaultPhase.AEnd, 0.005f, 0.01f, 0.97f, "%.3f");
		DrawFloatTool("区間Bの終わり", phase.BEnd, defaultPhase.BEnd, 0.005f, 0.02f, 0.99f, "%.3f");
		DrawFloatTool("区間Aの速度", phase.ASpeed, defaultPhase.ASpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("区間Bの速度", phase.BSpeed, defaultPhase.BSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		DrawFloatTool("区間Cの速度", phase.CSpeed, defaultPhase.CSpeed, 0.01f, 0.10f, 4.0f, "%.2f");
		phase.AEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		phase.BEnd = std::clamp(phase.BEnd, phase.AEnd + 0.01f, 0.99f);
		phase.ASpeed = std::clamp(phase.ASpeed, 0.10f, 4.0f);
		phase.BSpeed = std::clamp(phase.BSpeed, 0.10f, 4.0f);
		phase.CSpeed = std::clamp(phase.CSpeed, 0.10f, 4.0f);
		if (ImGui::Button("選択中のモーションを初期化")) phase = defaultPhase;
		ImGui::PopID();
		ImGui::SameLine();
		if (ImGui::Button("全モーションの時間設定を初期化"))
		{
			animation.IdlePhase = defaults.IdlePhase;
			animation.WalkPhase = defaults.WalkPhase;
			animation.RunPhase = defaults.RunPhase;
			animation.JumpPhase = defaults.JumpPhase;
			animation.Attack1Phase = defaults.Attack1Phase;
			animation.Attack2Phase = defaults.Attack2Phase;
			animation.Attack3Phase = defaults.Attack3Phase;
			animation.EnemyAttackPhase = defaults.EnemyAttackPhase;
			animation.EnemyHitPhase = defaults.EnemyHitPhase;
			animation.EnemyDeathPhase = defaults.EnemyDeathPhase;
			animation.StepPhase = defaults.StepPhase;
			animation.DodgePhase = defaults.DodgePhase;
			animation.HitPhase = defaults.HitPhase;
			animation.DeathPhase = defaults.DeathPhase;
		}
		ImGui::TextUnformatted("区間・コンボ・補間・ジャンプの値は、上の全体保存で次回起動時にも維持します。");
	}

	void DrawEnemyAttackProfileTuning(
		const char* name,
		EnemyAttackTuning& profile,
		const EnemyAttackTuning& defaults)
	{
		if (!ImGui::TreeNode(name)) return;
		DrawFloatTool("有効", profile.Enabled, defaults.Enabled, 1.0f, 0.0f, 1.0f, "%.0f");
		DrawFloatTool("選択の重み", profile.BaseWeight, defaults.BaseWeight, 0.02f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("攻撃開始の最短距離", profile.MinStartDistance, defaults.MinStartDistance, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("攻撃開始の最長距離", profile.MaxStartDistance, defaults.MaxStartDistance, 0.05f, 0.1f, 30.0f, "%.2f");
		profile.MaxStartDistance = (std::max)(profile.MaxStartDistance, profile.MinStartDistance + 0.1f);
		DrawFloatTool("予備動作 [秒]", profile.WindupSec, defaults.WindupSec, 0.01f, 0.05f, 3.0f, "%.2f 秒");
		DrawFloatTool("振り [秒]", profile.ActiveSec, defaults.ActiveSec, 0.01f, 0.05f, 2.0f, "%.2f 秒");
		DrawFloatTool("硬直 [秒]", profile.RecoverySec, defaults.RecoverySec, 0.01f, 0.05f, 5.0f, "%.2f 秒");
		DrawFloatTool("ダメージ", profile.Damage, defaults.Damage, 0.5f, 0.0f, 100.0f, "%.1f");
		DrawFloatTool("命中距離", profile.Range, defaults.Range, 0.05f, 0.1f, 20.0f, "%.2f");
		DrawFloatTool("踏み込み距離", profile.LungeDistance, defaults.LungeDistance, 0.02f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("命中角度", profile.AngleDeg, defaults.AngleDeg, 0.5f, 1.0f, 179.0f, "%.1f 度");
		DrawFloatTool("命中受付の開始位置", profile.HitWindowStart, defaults.HitWindowStart, 0.01f, 0.0f, 0.99f, "%.2f");
		DrawFloatTool("命中受付の終了位置", profile.HitWindowEnd, defaults.HitWindowEnd, 0.01f, 0.01f, 1.0f, "%.2f");
		profile.HitWindowEnd = (std::max)(profile.HitWindowEnd, profile.HitWindowStart + 0.01f);
		DrawFloatTool("方向を固定する位置", profile.DirectionLockRate, defaults.DirectionLockRate, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("再使用までの時間 [秒]", profile.CooldownSec, defaults.CooldownSec, 0.02f, 0.0f, 10.0f, "%.2f 秒");
		ImGui::TreePop();
	}

	void DrawEnemyAttackTimeline(const Enemy& enemy, int enemyId)
	{
		const float windup = (std::max)(enemy.GetCurrentAttackWindupSec(), 0.05f);
		const float active = (std::max)(enemy.GetCurrentAttackActiveSec(), 0.05f);
		const float recovery = (std::max)(enemy.GetCurrentAttackRecoverySec(), 0.05f);
		const float total = windup + active + recovery;
		const float lockTime = windup * std::clamp(enemy.GetCurrentAttackDirectionLockRate(), 0.0f, 1.0f);
		const float hitStartRate = std::clamp(enemy.GetCurrentAttackHitWindowStart(), 0.0f, 0.99f);
		const float hitStart = windup + active * hitStartRate;
		const float hitEnd = windup + active * std::clamp(enemy.GetCurrentAttackHitWindowEnd(), hitStartRate + 0.01f, 1.0f);
		const float width = (std::max)(ImGui::GetContentRegionAvail().x, 180.0f);
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float height = 18.0f;
		ImDrawList* draw = ImGui::GetWindowDrawList();
		const auto xAt = [&](float seconds) { return origin.x + width * std::clamp(seconds / total, 0.0f, 1.0f); };
		draw->AddRectFilled(origin, ImVec2(xAt(windup), origin.y + height), IM_COL32(110, 91, 55, 255));
		draw->AddRectFilled(ImVec2(xAt(windup), origin.y), ImVec2(xAt(windup + active), origin.y + height), IM_COL32(155, 58, 49, 255));
		draw->AddRectFilled(ImVec2(xAt(windup + active), origin.y), ImVec2(origin.x + width, origin.y + height), IM_COL32(65, 91, 111, 255));
		const auto marker = [&](float seconds, ImU32 color, float thickness) {
			const float x = xAt(seconds);
			draw->AddLine(ImVec2(x, origin.y - 3.0f), ImVec2(x, origin.y + height + 3.0f), color, thickness);
		};
		marker(lockTime, IM_COL32(255, 215, 100, 255), 2.0f);
		marker(hitStart, IM_COL32(255, 255, 255, 255), 2.0f);
		marker(hitEnd, IM_COL32(255, 255, 255, 255), 2.0f);
		const EnemyState state = enemy.GetState();
		if (state == EnemyState::AttackWindup || state == EnemyState::AttackActive || state == EnemyState::AttackRecovery)
		{
			const float elapsed = (state == EnemyState::AttackWindup ? 0.0f : windup) +
				(state == EnemyState::AttackRecovery ? active : 0.0f) + enemy.GetStateElapsedSec();
			marker(elapsed, IM_COL32(90, 235, 135, 255), 3.0f);
		}
		ImGui::Dummy(ImVec2(width, height + 5.0f));
		ImGui::Text("茶=予兆 %.2f秒 / 赤=振り %.2f秒 / 青=後隙 %.2f秒", windup, active, recovery);
		ImGui::Text("黄=方向確定 %.2f秒  白=命中 %.2f～%.2f秒  緑=現在位置", lockTime, hitStart, hitEnd);
#if defined(_DEBUG)
		if (state == EnemyState::AttackWindup || state == EnemyState::AttackActive || state == EnemyState::AttackRecovery)
		{
			const auto events = CombatTuning::DebugBridge::Instance().CopyCombatEvents(0, 256);
			double startedAt = -1.0;
			for (const auto& event : events)
				if (event.Type == CombatTuning::CombatEventType::EnemyAttackStarted && event.EnemyId == enemyId)
					startedAt = event.Timestamp;
			if (startedAt >= 0.0)
			{
				const ImVec2 rows = ImGui::GetCursorScreenPos();
				const auto eventX = [&](double time) {
					return rows.x + width * std::clamp(static_cast<float>((time - startedAt) / total), 0.0f, 1.0f);
				};
				const CombatTuning::CombatEvent* lastDefense = nullptr;
				for (const auto& event : events)
				{
					if (event.Timestamp < startedAt || event.Timestamp > startedAt + total) continue;
					ImU32 color = 0;
					float rowY = rows.y;
					switch (event.Type)
					{
					case CombatTuning::CombatEventType::PlayerAttackInput: color = IM_COL32(255, 145, 80, 255); break;
					case CombatTuning::CombatEventType::PlayerGuardInput: color = IM_COL32(110, 205, 255, 255); break;
					case CombatTuning::CombatEventType::PlayerDodgeInput: color = IM_COL32(190, 145, 255, 255); break;
					case CombatTuning::CombatEventType::DefenseResolved:
						if (event.EnemyId != enemyId) continue;
						lastDefense = &event;
						rowY += 14.0f;
						color = event.DefenseResult == PlayerDefense::Result::Hit ? IM_COL32(255, 90, 90, 255) :
							IM_COL32(90, 235, 135, 255);
						break;
					default: continue;
					}
					const float x = eventX(event.Timestamp);
					draw->AddLine(ImVec2(x, rowY), ImVec2(x, rowY + 11.0f), color, 2.0f);
				}
				ImGui::Dummy(ImVec2(width, 28.0f));
				ImGui::TextUnformatted("上段: 攻撃入力=橙 ガード入力=水色 回避入力=紫 / 下段: 防御成功=緑 被弾=赤");
				if (lastDefense)
				{
					const char* reason = "理由なし";
					switch (lastDefense->DefenseReason)
					{
					case PlayerDefense::Reason::Invincible: reason = "無敵中"; break;
					case PlayerDefense::Reason::GuardUnavailable: reason = "ガード不可"; break;
					case PlayerDefense::Reason::GuardInactive: reason = "ガード未入力"; break;
					case PlayerDefense::Reason::OutsideGuardAngle: reason = "ガード角度外"; break;
					case PlayerDefense::Reason::InsufficientStamina: reason = "スタミナ不足"; break;
					case PlayerDefense::Reason::Guarded: reason = "正面防御"; break;
					case PlayerDefense::Reason::Parried: reason = "受付内"; break;
					case PlayerDefense::Reason::LethalChip: reason = "削りで死亡"; break;
					default: break;
					}
					ImGui::Text("直近の防御: %.2f秒 / %s", lastDefense->Timestamp - startedAt, reason);
				}
			}
		}
#endif
	}

    void DrawEnemyStatusSection()
    {
        static bool boss=false;
        ImGui::SeparatorText("ステータスの調整対象");
        if(ImGui::RadioButton("通常敵",!boss))boss=false;
        ImGui::SameLine();if(ImGui::RadioButton("ボス",boss))boss=true;
        auto& profile=GameTuning::Enemy(boss);
        const auto defaults=boss?EnemyProfileFields::LegacyBoss(PlayerActionTuning{}):PlayerActionTuning{};
        ImGui::PushID(boss?"BossStats":"EnemyStats");
        ImGui::TextWrapped("選んだ対象だけに即時反映します。ボスが未登場でも設定できます。保存・読込で別々に保持します。");
        DrawFloatTool("最大HP",profile.EnemyMaxHp,defaults.EnemyMaxHp,1,1,100000,"%.0f");
        DrawFloatTool("歩き速度",profile.EnemyWalkSpeed,defaults.EnemyWalkSpeed,.05f,0,30,"%.2f m/s");
        DrawFloatTool("走り速度",profile.EnemyMoveSpeed,defaults.EnemyMoveSpeed,.05f,0,30,"%.2f m/s");
        ImGui::TextWrapped("歩きは巡回・音の調査、走りはプレイヤーの追跡に適用します。ボスと通常敵は別々に保存されます。");
        DrawFloatTool("加速度",profile.EnemyAcceleration,defaults.EnemyAcceleration,.1f,0,150,"%.2f");
        DrawFloatTool("減速度",profile.EnemyDeceleration,defaults.EnemyDeceleration,.1f,0,150,"%.2f");
        DrawFloatTool("旋回速度",profile.EnemyTurnSpeed,defaults.EnemyTurnSpeed,.05f,0,30,"%.2f");
        DrawFloatTool("被弾の硬直 [秒]",profile.EnemyHitReactionSec,defaults.EnemyHitReactionSec,.01f,.01f,5,"%.2f");
        if(ImGui::Button("生存中の対象を全回復"))if(auto* game=Game::GetInstance())
            for(auto* enemy:game->GetObjects<Enemy>())if(enemy->IsDungeonBoss()==boss)enemy->RefillHealthForTuning();
        constexpr const char* names[]={"通常攻撃","速い攻撃","溜め攻撃","踏み込み攻撃","薙ぎ払い"};
        for(size_t i=0;i<profile.EnemyAttacks.size();++i){
            ImGui::PushID(static_cast<int>(i));
            if(ImGui::TreeNode(names[i])){
                auto& attack=profile.EnemyAttacks[i];const auto& base=defaults.EnemyAttacks[i];
                DrawFloatTool("ダメージ",attack.Damage,base.Damage,.5f,0,10000,"%.1f");
                DrawFloatTool("攻撃距離",attack.Range,base.Range,.05f,.1f,30,"%.2f");
                DrawFloatTool("予備動作 [秒]",attack.WindupSec,base.WindupSec,.01f,.02f,5,"%.2f");
                DrawFloatTool("攻撃判定 [秒]",attack.ActiveSec,base.ActiveSec,.01f,.02f,5,"%.2f");
                DrawFloatTool("後隙 [秒]",attack.RecoverySec,base.RecoverySec,.01f,.02f,5,"%.2f");
                DrawFloatTool("再攻撃間隔 [秒]",attack.CooldownSec,base.CooldownSec,.01f,0,10,"%.2f");
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if(ImGui::TreeNode("単一攻撃モードの数値")){
            DrawFloatTool("ダメージ",profile.EnemyAttackDamage,defaults.EnemyAttackDamage,.5f,0,10000,"%.1f");
            DrawFloatTool("再攻撃間隔 [秒]",profile.EnemyAttackIntervalSec,defaults.EnemyAttackIntervalSec,.01f,0,10,"%.2f");
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

	void DrawEnemyAiSection()
	{
		Game* game = Game::GetInstance();
		const std::vector<Enemy*> enemies = game ? game->GetObjects<Enemy>() : std::vector<Enemy*>{};
		if (enemies.empty())
		{
			ImGui::TextUnformatted("このシーンに敵がいません。");
			return;
		}

		// The event bridge numbers enemies in the same scene enumeration order, starting at 1.
		static int selectedEnemyIndex = -1;
		if (selectedEnemyIndex >= static_cast<int>(enemies.size())) selectedEnemyIndex = -1;
		const Player* player = game->GetFirstObject<Player>();
		int nearestEnemyIndex = -1;
		float nearestDistanceSquared = (std::numeric_limits<float>::max)();
		for (int i = 0; i < static_cast<int>(enemies.size()); ++i)
		{
			if (!enemies[i] || !enemies[i]->IsAlive()) continue;
			const auto delta = player ? enemies[i]->GetPosition() - player->GetPosition() :
				enemies[i]->GetPosition();
			const float distanceSquared = delta.LengthSquared();
			if (distanceSquared < nearestDistanceSquared)
			{
				nearestDistanceSquared = distanceSquared;
				nearestEnemyIndex = i;
			}
		}
		if (nearestEnemyIndex < 0) nearestEnemyIndex = 0;
		const int selectedIndex = selectedEnemyIndex < 0 ? nearestEnemyIndex : selectedEnemyIndex;
		Enemy* enemy = enemies[selectedIndex];
		if (!enemy) return;
		char selectedLabel[64]{};
		if (selectedEnemyIndex < 0)
			std::snprintf(selectedLabel, sizeof(selectedLabel), "自動（最寄り）: 敵%d", selectedIndex + 1);
		else
			std::snprintf(selectedLabel, sizeof(selectedLabel), "敵%d", selectedIndex + 1);
		if (ImGui::BeginCombo("表示する敵", selectedLabel))
		{
			if (ImGui::Selectable("自動（最寄りの生存敵）", selectedEnemyIndex < 0)) selectedEnemyIndex = -1;
			for (int i = 0; i < static_cast<int>(enemies.size()); ++i)
			{
				char label[64]{};
				std::snprintf(label, sizeof(label), "敵%d (%s)", i + 1,
					enemies[i] && enemies[i]->IsAlive() ? "生存" : "死亡");
				if (ImGui::Selectable(label, selectedEnemyIndex == i)) selectedEnemyIndex = i;
			}
			ImGui::EndCombo();
		}
		ImGui::Text("表示対象: 敵%d / 全%d体", selectedIndex + 1, static_cast<int>(enemies.size()));

		PlayerActionTuning& action = GameTuning::Enemy(enemy->IsDungeonBoss());
		AnimationTuning& animation = GameTuning::Animation();
		const PlayerActionTuning actionDefaults=enemy->IsDungeonBoss()?EnemyProfileFields::LegacyBoss(PlayerActionTuning{}):PlayerActionTuning{};
		const AnimationTuning animationDefaults{};
        ImGui::TextUnformatted(enemy->IsDungeonBoss()?"調整対象: ボス専用設定":"調整対象: 通常敵設定");

		ImGui::SeparatorText("現在状態（読み取り専用）");
		ImGui::Text("状態: %s", enemy->GetStateName());
		DrawVector3Line("Enemy Position", enemy->GetPosition());
		const DirectX::SimpleMath::Vector3 enemyForward = enemy->GetForwardXZ();
		const float enemyYawDeg = DirectX::XMConvertToDegrees(std::atan2(enemyForward.x, enemyForward.z));
		ImGui::Text("敵の向き: %.1f 度", enemyYawDeg);
		DrawVector3Line("Enemy Forward / Vision Direction", enemyForward);
		if (enemy->GetState() == EnemyState::AttackWindup || enemy->GetState() == EnemyState::AttackActive)
		{
			const auto attackDirection = enemy->GetAttackDirectionXZ();
			const float facingGap = DirectX::XMConvertToDegrees(std::acos(std::clamp(
				enemyForward.Dot(attackDirection), -1.0f, 1.0f)));
			ImGui::Text("踏み込み・判定方向と見た目の差: %.2f 度", facingGap);
			ImGui::TextUnformatted(enemy->GetState() == EnemyState::AttackWindup &&
				enemy->GetStateNormalizedTime() < enemy->GetCurrentAttackDirectionLockRate() ?
				"追尾中" : "方向確定済み");
		}
		ImGui::Text("状態の経過: %.3f 秒 / 残り: %.3f 秒", enemy->GetStateElapsedSec(), enemy->GetStateRemainingSec());
		ImGui::Text("距離: %.2f / 速度: %.2f → %.2f", enemy->GetDistanceToPlayer(), enemy->GetCurrentSpeed(), enemy->GetTargetSpeed());
		ImGui::Text("プレイヤー発見: %s / 現在の対象: %s",
			enemy->HasDetectedPlayer() ? "YES" : "NO", enemy->GetCurrentTargetName());
		ImGui::Text("敵対中: %s / 移動が塞がれた: %s", enemy->HasAggro() ? "YES" : "NO", enemy->IsMovementBlocked() ? "YES" : "NO");
		ImGui::Text("プレイヤーとの距離: %.2f / 視認距離: %.2f / 見失う距離: %.2f",
			enemy->GetDistanceToPlayer(), action.EnemyVisionDistance,
			(std::max)(action.EnemyForgetPlayerDistance, action.EnemyVisionDistance + 0.5f));
		ImGui::Text("次の攻撃まで: %.2f 秒 / 命中受付: %s", enemy->GetAttackCooldownSec(), enemy->IsAttackDamageWindowActive() ? "ON" : "OFF");
		ImGui::SeparatorText("敵攻撃の時間軸（現在の技）");
		DrawEnemyAttackTimeline(*enemy, selectedIndex + 1);
#if defined(_DEBUG)
		ImGui::SeparatorText("一対一の固定技確認（保存しない）");
		const char* practiceNames[] = { "通常選択", "通常単発", "素早い単発", "遅い攻撃", "踏み込み攻撃", "横薙ぎ" };
		const EnemyAttackType forced = enemy->GetDebugForcedAttackType();
		int practiceSelection = forced == EnemyAttackType::Count ? 0 : static_cast<int>(forced) + 1;
		if (ImGui::Combo("表示中の敵が次に使う技", &practiceSelection, practiceNames, 6))
			enemy->SetDebugForcedAttackType(practiceSelection == 0 ? EnemyAttackType::Count :
				static_cast<EnemyAttackType>(practiceSelection - 1));
		ImGui::TextWrapped("選んだ技だけを次回の攻撃から使います。距離条件と後隙はその技の設定を使用します。敵オブジェクトの再生成で解除され、設定ファイルには保存しません。");
		if (action.EnemyAttackVariationEnabled < 0.5f)
			ImGui::TextUnformatted("状況別5攻撃がOFFのため、固定技は現在無効です。");
#endif
		ImGui::SeparatorText("攻撃選択（読み取り専用）");
		ImGui::Text("攻撃方式: %s", action.EnemyAttackVariationEnabled >= 0.5f ? "状況別の5種類" : "従来の1種類");
		ImGui::Text("選択中: %s / 前回: %s", enemy->GetCurrentAttackTypeName(), enemy->GetPreviousAttackTypeName());
		ImGui::TextWrapped("選択理由: %s", enemy->GetAttackSelectionReason());
		ImGui::Text("相対角度: %.1f 度 / 横移動速度: %.2f",
			enemy->GetPlayerRelativeAngleDeg(), enemy->GetPlayerLateralSpeed());
		const char* attackNames[] = { "Standard", "Quick", "Delayed", "Gap Closer", "Sweep" };
		for (int i = 0; i < 5; ++i)
		{
			const bool selected = i == static_cast<int>(enemy->GetCurrentAttackType());
			if (selected) ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.20f, 1.0f), "%s 評価値: %.3f ＜ 選択中", attackNames[i], enemy->GetAttackSelectionScore(i));
			else ImGui::Text("%s 評価値: %.3f", attackNames[i], enemy->GetAttackSelectionScore(i));
		}
		const auto hpBarState = g_EnemyHpBarStates.find(enemy);
		if (hpBarState != g_EnemyHpBarStates.end())
		{
			const EnemyHpBarDebugState& hp = hpBarState->second;
			ImGui::SeparatorText("敵HPバー判定（読み取り専用）");
			ImGui::Text("距離: %.2f / 表示・非表示: %.2f / %.2f",
				hp.Distance, GameTuning::Player().EnemyHPDisplayDistance,
				GameTuning::Player().EnemyHPHideDistance);
			ImGui::Text("HP: %.1f / %.1f / 生存: %s",
				enemy->GetHp(), enemy->GetMaxHp(), hp.Alive ? "YES" : "NO");
			ImGui::Text("視界内: %s / 遮蔽: %s / 画面内: %s / HPバー: %s",
				hp.LineVisible ? "YES" : "NO", hp.Occluded ? "YES" : "NO",
				hp.InScreen ? "YES" : "NO", hp.HpBarVisible ? "VISIBLE" : "HIDDEN");
			ImGui::Text("光線の命中: %s", hp.RayHitName.empty() ? "None" : hp.RayHitName.c_str());
			DrawVector3Line("HP Ray Start", hp.RayStart);
			DrawVector3Line("HP Ray End", hp.RayEnd);
			DrawVector3Line("HP Ray Hit", hp.RayHit);
		}

		ImGui::SeparatorText("視界判定結果（読み取り専用）");
		ImGui::TextColored(enemy->CanSeePlayer() ? ImVec4(0.25f, 1.0f, 0.35f, 1.0f) : ImVec4(1.0f, 0.30f, 0.25f, 1.0f),
			"Can See Player : %s", enemy->CanSeePlayer() ? "YES" : "NO");
		ImGui::Text("距離内: %s / 視野角内: %s / 遮蔽: %s",
			enemy->IsPlayerInVisionRange() ? "IN" : "OUT",
			enemy->IsPlayerInVisionCone() ? "IN" : "OUT",
			enemy->IsVisionOccluded() ? "YES" : "NO");
		ImGui::Text("既知の対象を遮蔽: %s / プレイヤーの音を検知: %s",
			enemy->IsKnownTargetOccluded() ? "YES" : "NO",
			enemy->CanHearLastNoise() ? "YES" : "NO");
		ImGui::Text("プレイヤーとの角度: %.2f 度 / 見失ってから: %.2f 秒", enemy->GetVisionAngleToPlayerDeg(), enemy->GetLostSightElapsedSec());
		ImGui::Text("視線が当たった対象: %s", enemy->GetVisionHitName());
		DrawVector3Line("Ray Start", enemy->GetVisionRayStart());
		DrawVector3Line("Ray End", enemy->GetVisionRayEnd());
		DrawVector3Line("Ray Hit", enemy->GetVisionHitPosition());
		DrawVector3Line("Last Seen", enemy->GetLastSeenPosition());

		ImGui::SeparatorText("接地・アニメーション現在値");
		ImGui::Text("接地: %s / 光線の命中: %s / 距離: %.3f / 足補正: %.3f",
			enemy->IsGrounded() ? "YES" : "NO", enemy->DidGroundRayHit() ? "YES" : "NO",
			enemy->GetGroundDistance(), enemy->GetModelFootCorrectionY());
		DrawVector3Line("Ground Normal", enemy->GetGroundNormal());
		ImGui::Text("メッシュ: %s / モーション: %s", enemy->IsAnimationMeshEnabled() ? "CPUスキニング" : "静的モデルで代替", enemy->GetCurrentAnimationClipName());
		ImGui::Text("モーション時刻: %.3f / 再生倍率: %.2f / 補間: %.2f",
			enemy->GetAnimationNormalizedTime(), enemy->GetAnimationPlaybackRate(), enemy->GetAnimationBlendRate());

		const float windup = (std::max)(enemy->GetCurrentAttackWindupSec(), 0.01f);
		const float active = (std::max)(enemy->GetCurrentAttackActiveSec(), 0.01f);
		const float recovery = (std::max)(enemy->GetCurrentAttackRecoverySec(), 0.01f);
		const float total = windup + active + recovery;
		float timeline = 0.0f;
		int activePhase = -1;
		if (enemy->GetState() == EnemyState::AttackWindup)
		{
			timeline = enemy->GetStateElapsedSec() / total;
			activePhase = 0;
		}
		else if (enemy->GetState() == EnemyState::AttackActive)
		{
			timeline = (windup + enemy->GetStateElapsedSec()) / total;
			activePhase = 1;
		}
		else if (enemy->GetState() == EnemyState::AttackRecovery)
		{
			timeline = (windup + active + enemy->GetStateElapsedSec()) / total;
			activePhase = 2;
		}
		const char* phaseNames[] = { "予備動作", "被弾", "硬直" };
		const float phaseDurations[] = { windup, active, recovery };
		DrawSegmentedTimeline(enemy->GetCurrentAttackTypeName(), phaseNames, phaseDurations, 3, std::clamp(timeline, 0.0f, 1.0f), activePhase);

		ImGui::SeparatorText("視覚・聴覚パラメーター");
		DrawFloatTool("視認できる距離", action.EnemyVisionDistance, actionDefaults.EnemyVisionDistance, 0.1f, 0.5f, 100.0f, "%.2f");
		DrawFloatTool("プレイヤー忘却距離", action.EnemyForgetPlayerDistance, actionDefaults.EnemyForgetPlayerDistance, 0.1f, 1.0f, 150.0f, "%.2f");
		action.EnemyForgetPlayerDistance = (std::max)(action.EnemyForgetPlayerDistance, action.EnemyVisionDistance + 0.5f);
		DrawFloatTool("視野角（全角）", action.EnemyVisionAngleDeg, actionDefaults.EnemyVisionAngleDeg, 0.5f, 1.0f, 179.0f, "%.1f 度");
		DrawFloatTool("目の高さ", action.EnemyEyeHeight, actionDefaults.EnemyEyeHeight, 0.02f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("視線の目標高さ", action.EnemyVisionTargetHeight, actionDefaults.EnemyVisionTargetHeight, 0.02f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("視線判定の前方補正", action.EnemyVisionRayStartForward, actionDefaults.EnemyVisionRayStartForward, 0.01f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("見失うまでの時間 [秒]", action.EnemyLoseSightSec, actionDefaults.EnemyLoseSightSec, 0.02f, 0.0f, 10.0f, "%.2f 秒");
		DrawFloatTool("音を聞ける距離", action.EnemyHearingRange, actionDefaults.EnemyHearingRange, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("耳の高さ", action.EnemyEarHeight, actionDefaults.EnemyEarHeight, 0.02f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("音の遮蔽を判定", action.EnemyHearingOcclusionEnabled, actionDefaults.EnemyHearingOcclusionEnabled, 1.0f, 0.0f, 1.0f, "%.0f");
		DrawFloatTool("音に反応するまで [秒]", action.EnemyHearingResponseSec, actionDefaults.EnemyHearingResponseSec, 0.01f, 0.0f, 2.0f, "%.2f 秒");
		DrawFloatTool("音を覚えている時間 [秒]", action.EnemyHearingMemorySec, actionDefaults.EnemyHearingMemorySec, 0.05f, 0.05f, 15.0f, "%.2f 秒");
		DrawFloatTool("調査時の停止距離", action.EnemyInvestigateStopDistance, actionDefaults.EnemyInvestigateStopDistance, 0.05f, 0.1f, 10.0f, "%.2f");
		ImGui::Text("最後の音を聞ける: %s / 遮蔽: %s",
			enemy->CanHearLastNoise() ? "YES" : "NO", enemy->WasLastNoiseOccluded() ? "YES" : "NO");
		ImGui::Text("反応まで: %.2f 秒 / 記憶の残り: %.2f 秒",
			enemy->GetHearingResponseRemainingSec(), enemy->GetHearingMemoryRemainingSec());
		DrawVector3Line("Last Heard", enemy->GetLastHeardPosition());
		const char* heardTypeName = "Custom";
		switch (enemy->GetLastNoiseType())
		{
		case EnemyNoiseType::Footstep: heardTypeName = "Run Footstep"; break;
		case EnemyNoiseType::Landing: heardTypeName = "Landing"; break;
		case EnemyNoiseType::Dodge: heardTypeName = "Dodge"; break;
		case EnemyNoiseType::Attack: heardTypeName = "Attack"; break;
		default: break;
		}
		ImGui::Text("最後に聞いた音: %s / 距離: %.2f", heardTypeName,
			(enemy->GetLastHeardPosition() - enemy->GetPosition()).Length());

		ImGui::SeparatorText("足音・Noise Event調整");
		DrawFloatTool("歩行中の左足接地位置", action.WalkLeftFootNormalizedTime, actionDefaults.WalkLeftFootNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		DrawFloatTool("歩行中の右足接地位置", action.WalkRightFootNormalizedTime, actionDefaults.WalkRightFootNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		DrawFloatTool("走行中の左足接地位置", action.RunLeftFootNormalizedTime, actionDefaults.RunLeftFootNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		DrawFloatTool("走行中の右足接地位置", action.RunRightFootNormalizedTime, actionDefaults.RunRightFootNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		DrawFloatTool("歩行の足音量", action.WalkFootstepVolume, actionDefaults.WalkFootstepVolume, 0.01f, 0.0f, 1.5f, "%.2f");
		DrawFloatTool("走行の足音量", action.RunFootstepVolume, actionDefaults.RunFootstepVolume, 0.01f, 0.0f, 1.5f, "%.2f");
		DrawFloatTool("足音の最低音高", action.FootstepPitchMin, actionDefaults.FootstepPitchMin, 0.005f, 0.5f, 2.0f, "%.3f");
		DrawFloatTool("足音の最高音高", action.FootstepPitchMax, actionDefaults.FootstepPitchMax, 0.005f, 0.5f, 2.0f, "%.3f");
		DrawFloatTool("走行音が届く距離", action.RunNoiseRadius, actionDefaults.RunNoiseRadius, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("回避音が届く距離", action.DodgeNoiseRadius, actionDefaults.DodgeNoiseRadius, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("攻撃音が届く距離", action.AttackNoiseRadius, actionDefaults.AttackNoiseRadius, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("音の強さ", action.NoiseIntensity, actionDefaults.NoiseIntensity, 0.02f, 0.0f, 3.0f, "%.2f");
		DrawFloatTool("回避音を出す位置", action.DodgeNoiseNormalizedTime, actionDefaults.DodgeNoiseNormalizedTime, 0.005f, 0.0f, 1.0f, "%.3f");
		if (Game::GetInstance())
		{
			const std::vector<Player*> players = Game::GetInstance()->GetObjects<Player>();
			if (!players.empty() && players.front())
			{
				ImGui::Text("モーション: %s @ %.3f / 速度 %.2f / %s / 接地 %s",
					players.front()->GetCurrentAnimationClipName(), players.front()->GetAnimationNormalizedTime(),
					players.front()->GetCurrentSpeed(), players.front()->IsRunInput() ? "Run" : "Walk",
					players.front()->IsGrounded() ? "YES" : "NO");
				ImGui::Text("足音の発生回数: %u / 最後の足: %s @ %.3f",
					players.front()->GetFootstepEventCount(), players.front()->GetLastFootContact(),
					players.front()->GetLastFootstepNormalizedTime());
			}
			if (Game::GetInstance()->HasLastNoiseEvent())
			{
				const EnemyNoiseEvent& noise = Game::GetInstance()->GetLastNoiseEvent();
				const char* typeName = "Custom";
				switch (noise.Type)
				{
				case EnemyNoiseType::Footstep: typeName = "Run Footstep"; break;
				case EnemyNoiseType::Landing: typeName = "Landing"; break;
				case EnemyNoiseType::Dodge: typeName = "Dodge"; break;
				case EnemyNoiseType::Attack: typeName = "Attack"; break;
				default: break;
				}
				ImGui::Text("最後の音 #%u: %s / 半径 %.2f / 強さ %.2f",
					Game::GetInstance()->GetNoiseEventCount(), typeName, noise.Radius, noise.Loudness);
				DrawVector3Line("Last Noise Position", noise.Position);
			}
		}

		ImGui::SeparatorText("接地パラメーター");
		DrawFloatTool("接地高さ補正", action.EnemyGroundOffset, actionDefaults.EnemyGroundOffset, 0.01f, -3.0f, 3.0f, "%.2f");
		DrawFloatTool("接地判定の長さ", action.EnemyGroundRayLength, actionDefaults.EnemyGroundRayLength, 0.05f, 0.1f, 50.0f, "%.2f");
		DrawFloatTool("地面へ合わせる最大距離", action.EnemyGroundSnapDistance, actionDefaults.EnemyGroundSnapDistance, 0.05f, 0.0f, 10.0f, "%.2f");
		DrawFloatTool("地面へ追従する速さ", action.EnemyGroundFollowSpeed, actionDefaults.EnemyGroundFollowSpeed, 0.1f, 0.0f, 50.0f, "%.2f");
		DrawFloatTool("最大接地補正量", action.EnemyMaxGroundCorrection, actionDefaults.EnemyMaxGroundCorrection, 0.01f, 0.01f, 5.0f, "%.2f");
		DrawFloatTool("接地できる最大斜度", action.EnemyMaxGroundSlopeDeg, actionDefaults.EnemyMaxGroundSlopeDeg, 0.5f, 0.0f, 89.0f, "%.1f 度");

		ImGui::SeparatorText("追跡・攻撃パラメーター");
		DrawFloatTool("歩き速度", action.EnemyWalkSpeed, actionDefaults.EnemyWalkSpeed, 0.05f, 0.0f, 30.0f, "%.2f m/s");
		DrawFloatTool("走り速度", action.EnemyMoveSpeed, actionDefaults.EnemyMoveSpeed, 0.05f, 0.0f, 30.0f, "%.2f m/s");
		DrawFloatTool("加速度", action.EnemyAcceleration, actionDefaults.EnemyAcceleration, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("減速度", action.EnemyDeceleration, actionDefaults.EnemyDeceleration, 0.1f, 0.0f, 100.0f, "%.2f");
		DrawFloatTool("旋回速度", action.EnemyTurnSpeed, actionDefaults.EnemyTurnSpeed, 0.05f, 0.0f, 20.0f, "%.2f");
		DrawFloatTool("停止距離", action.EnemyStopDistance, actionDefaults.EnemyStopDistance, 0.05f, 0.1f, 15.0f, "%.2f");
		ImGui::SeparatorText("戦闘中の間合い・回り込み");
		DrawFloatTool("戦闘中の理想距離", action.EnemyCombatPreferredDistance, actionDefaults.EnemyCombatPreferredDistance, 0.05f, 0.5f, 15.0f, "%.2f m");
		DrawFloatTool("後退を始める距離", action.EnemyCombatRetreatDistance, actionDefaults.EnemyCombatRetreatDistance, 0.05f, 0.1f, 15.0f, "%.2f m");
		DrawFloatTool("回り込み速度", action.EnemyCombatOrbitSpeed, actionDefaults.EnemyCombatOrbitSpeed, 0.05f, 0.0f, 15.0f, "%.2f m/s");
		DrawFloatTool("後退速度", action.EnemyCombatRetreatSpeed, actionDefaults.EnemyCombatRetreatSpeed, 0.05f, 0.0f, 15.0f, "%.2f m/s");
		DrawFloatTool("様子を見る時間 [秒]", action.EnemyCombatObserveSec, actionDefaults.EnemyCombatObserveSec, 0.02f, 0.0f, 5.0f, "%.2f 秒");
		DrawFloatTool("回り込む時間 [秒]", action.EnemyCombatOrbitSec, actionDefaults.EnemyCombatOrbitSec, 0.02f, 0.0f, 5.0f, "%.2f 秒");
		DrawFloatTool("攻撃後の間隔 [秒]", action.EnemyCombatPostAttackSec, actionDefaults.EnemyCombatPostAttackSec, 0.02f, 0.0f, 5.0f, "%.2f 秒");
		DrawFloatTool("回り込む確率", action.EnemyCombatOrbitChance, actionDefaults.EnemyCombatOrbitChance, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("横移動の選択倍率", action.EnemyCombatOrbitWeight, actionDefaults.EnemyCombatOrbitWeight, 0.05f, 0.0f, 2.0f, "%.2f 倍");
		DrawFloatTool("後退を早める距離", action.EnemyCombatRetreatExtraDistance, actionDefaults.EnemyCombatRetreatExtraDistance, 0.05f, 0.0f, 2.0f, "%.2f m");
		ImGui::TextWrapped("横移動の実確率は「回り込む確率 × 選択倍率」（最大1）。後退は設定した開始距離より、この追加距離だけ早く始めます。音から発見した直後はまず理想距離へ下がります。");
		int attackLimit = std::isfinite(action.EnemyMaxConcurrentAttackIntents) ?
			static_cast<int>(std::lround(std::clamp(action.EnemyMaxConcurrentAttackIntents, 0.0f, 4.0f))) : 1;
		const char* attackLimitNames[] = { "制限なし（従来動作）", "1体", "2体", "3体", "4体" };
		if (ImGui::Combo("同時に予兆・攻撃できる敵", &attackLimit, attackLimitNames, 5))
			action.EnemyMaxConcurrentAttackIntents = static_cast<float>(attackLimit);
		ImGui::TextUnformatted("予兆と攻撃中の敵を数えます。後隙に入った敵は枠を使いません。");
		DrawFloatTool("衝突半径", action.EnemyCollisionRadius, actionDefaults.EnemyCollisionRadius, 0.02f, 0.1f, 5.0f, "%.2f");
		DrawFloatTool("警戒時間 [秒]", action.EnemyAlertSec, actionDefaults.EnemyAlertSec, 0.01f, 0.0f, 3.0f, "%.2f 秒");
		DrawFloatTool("攻撃間隔 [秒]", action.EnemyAttackIntervalSec, actionDefaults.EnemyAttackIntervalSec, 0.02f, 0.0f, 10.0f, "%.2f 秒");
		DrawFloatTool("攻撃範囲", action.EnemyAttackRange, actionDefaults.EnemyAttackRange, 0.05f, 0.1f, 30.0f, "%.2f");
		DrawFloatTool("攻撃の予備動作 [秒]", action.EnemyAttackWindupSec, actionDefaults.EnemyAttackWindupSec, 0.01f, 0.05f, 3.0f, "%.2f 秒");
		DrawFloatTool("攻撃の振り [秒]", action.EnemyAttackActiveSec, actionDefaults.EnemyAttackActiveSec, 0.01f, 0.05f, 2.0f, "%.2f 秒");
		DrawFloatTool("命中受付の開始位置", action.EnemyAttackHitWindowStart, actionDefaults.EnemyAttackHitWindowStart, 0.01f, 0.0f, 0.99f, "%.2f");
		DrawFloatTool("命中受付の終了位置", action.EnemyAttackHitWindowEnd, actionDefaults.EnemyAttackHitWindowEnd, 0.01f, 0.01f, 1.0f, "%.2f");
		action.EnemyAttackHitWindowEnd = (std::max)(action.EnemyAttackHitWindowEnd, action.EnemyAttackHitWindowStart + 0.01f);
		DrawFloatTool("方向を固定する位置", action.EnemyAttackDirectionLockRate, actionDefaults.EnemyAttackDirectionLockRate, 0.01f, 0.0f, 1.0f, "%.2f");
		bool alignAttackDirection = action.EnemyAttackVisualDirectionAlignment >= 0.5f;
		if (ImGui::Checkbox("敵の判定方向を見た目に合わせる", &alignAttackDirection))
			action.EnemyAttackVisualDirectionAlignment = alignAttackDirection ? 1.0f : 0.0f;
		DrawFloatTool("攻撃後の硬直 [秒]", action.EnemyAttackRecoverySec, actionDefaults.EnemyAttackRecoverySec, 0.01f, 0.05f, 5.0f, "%.2f 秒");
		DrawFloatTool("攻撃の踏み込み距離", action.EnemyAttackLungeDistance, actionDefaults.EnemyAttackLungeDistance, 0.02f, 0.0f, 5.0f, "%.2f");
		DrawFloatTool("攻撃角度", action.EnemyAttackAngleDeg, actionDefaults.EnemyAttackAngleDeg, 0.5f, 1.0f, 179.0f, "%.1f 度");
		DrawFloatTool("モーション補間時間 [秒]", action.EnemyAnimationBlendSec, actionDefaults.EnemyAnimationBlendSec, 0.005f, 0.0f, 1.0f, "%.3f 秒");
		DrawFloatTool("移動モーションの基準速度", action.EnemyMoveAnimationReferenceSpeed, actionDefaults.EnemyMoveAnimationReferenceSpeed, 0.05f, 0.1f, 30.0f, "%.2f");

		ImGui::SeparatorText("敵攻撃バリエーション / A-B比較");
		bool contextualAttacks = action.EnemyAttackVariationEnabled >= 0.5f;
		if (ImGui::Checkbox("状況別5攻撃を使用（OFF=従来の単一攻撃）", &contextualAttacks))
			action.EnemyAttackVariationEnabled = contextualAttacks ? 1.0f : 0.0f;
		DrawFloatTool("同じ攻撃の連続倍率", action.EnemyAttackRepeatPenalty, actionDefaults.EnemyAttackRepeatPenalty, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("重み付き抽選率", action.EnemyAttackRandomness, actionDefaults.EnemyAttackRandomness, 0.01f, 0.0f, 1.0f, "%.2f");
		DrawFloatTool("横移動の基準速度", action.EnemyAttackLateralSpeedReference, actionDefaults.EnemyAttackLateralSpeedReference, 0.05f, 0.1f, 20.0f, "%.2f");
		DrawFloatTool("遠距離の基準", action.EnemyAttackFarDistanceReference, actionDefaults.EnemyAttackFarDistanceReference, 0.05f, 0.1f, 20.0f, "%.2f");
		DrawFloatTool("プレイヤー攻撃中の素早い攻撃の加点", action.EnemyAttackCommittedBonus, actionDefaults.EnemyAttackCommittedBonus, 0.02f, 0.0f, 5.0f, "%.2f");
		ImGui::TextWrapped("通常は基準、素早い攻撃は近距離・プレイヤー攻撃中、遅い攻撃は早い回避、接近攻撃は後退、薙ぎ払いは横移動に対応します。");
		const char* profileNames[] = { "Standard Attack", "Quick Attack", "Delayed Attack", "Gap Closer", "Sweep Attack" };
		for (int i = 0; i < 5; ++i)
			DrawEnemyAttackProfileTuning(profileNames[i], action.EnemyAttacks[i], actionDefaults.EnemyAttacks[i]);

		ImGui::SeparatorText("敵アニメーション区間");
		DrawAnimationPhaseTuning("Enemy Attack Phase", animation.EnemyAttackPhase, animationDefaults.EnemyAttackPhase);
		DrawAnimationPhaseTuning("Enemy Hit Phase", animation.EnemyHitPhase, animationDefaults.EnemyHitPhase);
		DrawAnimationPhaseTuning("Enemy Death Phase", animation.EnemyDeathPhase, animationDefaults.EnemyDeathPhase);
		if (ImGui::Button("敵AIを初期値へ##ResetEnemyAI"))
		{
			action.EnemyVisionDistance = actionDefaults.EnemyVisionDistance;
			action.EnemyForgetPlayerDistance = actionDefaults.EnemyForgetPlayerDistance;
			action.EnemyVisionAngleDeg = actionDefaults.EnemyVisionAngleDeg;
			action.EnemyEyeHeight = actionDefaults.EnemyEyeHeight;
			action.EnemyVisionTargetHeight = actionDefaults.EnemyVisionTargetHeight;
			action.EnemyVisionRayStartForward = actionDefaults.EnemyVisionRayStartForward;
			action.EnemyLoseSightSec = actionDefaults.EnemyLoseSightSec;
			action.EnemyHearingRange = actionDefaults.EnemyHearingRange;
			action.EnemyEarHeight = actionDefaults.EnemyEarHeight;
			action.EnemyHearingOcclusionEnabled = actionDefaults.EnemyHearingOcclusionEnabled;
			action.EnemyHearingResponseSec = actionDefaults.EnemyHearingResponseSec;
			action.EnemyHearingMemorySec = actionDefaults.EnemyHearingMemorySec;
			action.EnemyInvestigateStopDistance = actionDefaults.EnemyInvestigateStopDistance;
			action.WalkLeftFootNormalizedTime = actionDefaults.WalkLeftFootNormalizedTime;
			action.WalkRightFootNormalizedTime = actionDefaults.WalkRightFootNormalizedTime;
			action.RunLeftFootNormalizedTime = actionDefaults.RunLeftFootNormalizedTime;
			action.RunRightFootNormalizedTime = actionDefaults.RunRightFootNormalizedTime;
			action.WalkFootstepVolume = actionDefaults.WalkFootstepVolume;
			action.RunFootstepVolume = actionDefaults.RunFootstepVolume;
			action.FootstepPitchMin = actionDefaults.FootstepPitchMin;
			action.FootstepPitchMax = actionDefaults.FootstepPitchMax;
			action.RunNoiseRadius = actionDefaults.RunNoiseRadius;
			action.DodgeNoiseRadius = actionDefaults.DodgeNoiseRadius;
			action.AttackNoiseRadius = actionDefaults.AttackNoiseRadius;
			action.NoiseIntensity = actionDefaults.NoiseIntensity;
			action.DodgeNoiseNormalizedTime = actionDefaults.DodgeNoiseNormalizedTime;
			action.EnemyGroundOffset = actionDefaults.EnemyGroundOffset;
			action.EnemyGroundRayStartHeight = actionDefaults.EnemyGroundRayStartHeight;
			action.EnemyGroundRayLength = actionDefaults.EnemyGroundRayLength;
			action.EnemyGroundSnapDistance = actionDefaults.EnemyGroundSnapDistance;
			action.EnemyGroundFollowSpeed = actionDefaults.EnemyGroundFollowSpeed;
			action.EnemyMaxGroundCorrection = actionDefaults.EnemyMaxGroundCorrection;
			action.EnemyMaxGroundSlopeDeg = actionDefaults.EnemyMaxGroundSlopeDeg;
			action.EnemyMoveSpeed = actionDefaults.EnemyMoveSpeed;
			action.EnemyWalkSpeed = actionDefaults.EnemyWalkSpeed;
			action.EnemyAcceleration = actionDefaults.EnemyAcceleration;
			action.EnemyDeceleration = actionDefaults.EnemyDeceleration;
			action.EnemyTurnSpeed = actionDefaults.EnemyTurnSpeed;
			action.EnemyStopDistance = actionDefaults.EnemyStopDistance;
			action.EnemyCombatPreferredDistance = actionDefaults.EnemyCombatPreferredDistance;
			action.EnemyCombatRetreatDistance = actionDefaults.EnemyCombatRetreatDistance;
			action.EnemyCombatOrbitSpeed = actionDefaults.EnemyCombatOrbitSpeed;
			action.EnemyCombatRetreatSpeed = actionDefaults.EnemyCombatRetreatSpeed;
			action.EnemyCombatObserveSec = actionDefaults.EnemyCombatObserveSec;
			action.EnemyCombatOrbitSec = actionDefaults.EnemyCombatOrbitSec;
			action.EnemyCombatPostAttackSec = actionDefaults.EnemyCombatPostAttackSec;
			action.EnemyCombatOrbitChance = actionDefaults.EnemyCombatOrbitChance;
			action.EnemyCombatOrbitWeight = actionDefaults.EnemyCombatOrbitWeight;
			action.EnemyCombatRetreatExtraDistance = actionDefaults.EnemyCombatRetreatExtraDistance;
			action.EnemyMaxConcurrentAttackIntents = actionDefaults.EnemyMaxConcurrentAttackIntents;
			action.EnemyCollisionRadius = actionDefaults.EnemyCollisionRadius;
			action.EnemyAlertSec = actionDefaults.EnemyAlertSec;
			action.EnemyAttackIntervalSec = actionDefaults.EnemyAttackIntervalSec;
			action.EnemyAttackRange = actionDefaults.EnemyAttackRange;
			action.EnemyAttackWindupSec = actionDefaults.EnemyAttackWindupSec;
			action.EnemyAttackActiveSec = actionDefaults.EnemyAttackActiveSec;
			action.EnemyAttackHitRate = actionDefaults.EnemyAttackHitRate;
			action.EnemyAttackHitWindowStart = actionDefaults.EnemyAttackHitWindowStart;
			action.EnemyAttackHitWindowEnd = actionDefaults.EnemyAttackHitWindowEnd;
			action.EnemyAttackDirectionLockRate = actionDefaults.EnemyAttackDirectionLockRate;
			action.EnemyAttackVisualDirectionAlignment = actionDefaults.EnemyAttackVisualDirectionAlignment;
			action.EnemyAttackRecoverySec = actionDefaults.EnemyAttackRecoverySec;
			action.EnemyAttackLungeDistance = actionDefaults.EnemyAttackLungeDistance;
			action.EnemyAttackAngleDeg = actionDefaults.EnemyAttackAngleDeg;
			action.EnemyAttackVariationEnabled = actionDefaults.EnemyAttackVariationEnabled;
			action.EnemyAttackRepeatPenalty = actionDefaults.EnemyAttackRepeatPenalty;
			action.EnemyAttackRandomness = actionDefaults.EnemyAttackRandomness;
			action.EnemyAttackLateralSpeedReference = actionDefaults.EnemyAttackLateralSpeedReference;
			action.EnemyAttackFarDistanceReference = actionDefaults.EnemyAttackFarDistanceReference;
			action.EnemyAttackCommittedBonus = actionDefaults.EnemyAttackCommittedBonus;
			action.EnemyAttacks = actionDefaults.EnemyAttacks;
			action.EnemyAnimationBlendSec = actionDefaults.EnemyAnimationBlendSec;
			action.EnemyMoveAnimationReferenceSpeed = actionDefaults.EnemyMoveAnimationReferenceSpeed;
			animation.EnemyAttackPhase = animationDefaults.EnemyAttackPhase;
			animation.EnemyHitPhase = animationDefaults.EnemyHitPhase;
			animation.EnemyDeathPhase = animationDefaults.EnemyDeathPhase;
		}
	}

	void DrawRegisteredToolSection()
	{
		// RuntimeDebugToolRegistryに登録された簡易ツールの表示行をまとめて出す。
		// 個別ツールを増やしても、このUI本体を大きく変更しなくて済む。
		std::vector<std::wstring> lines;
		RuntimeDebugToolRegistry::AppendOverlayLines(lines);
		if (lines.empty()) return;

		if (!ImGui::CollapsingHeader("登録済みツール", ImGuiTreeNodeFlags_DefaultOpen)) return;
		for (const std::wstring& line : lines)
		{
			ImGui::TextWrapped("%ls", line.c_str());
		}
	}

	void DrawMcpBridgeSection()
	{
#if defined(_DEBUG)
		auto& bridge = CombatTuning::DebugBridge::Instance();
		if (!ImGui::CollapsingHeader("MCP・外部調整", ImGuiTreeNodeFlags_DefaultOpen)) return;
		ImGui::Text("MCPデバッグ接続: %s", bridge.IsRunning() ? "稼働中" : "停止中");
		ImGui::Text("ポート: %u（このPCからのみ）", static_cast<unsigned>(bridge.GetPort()));
		ImGui::Text("待機中の命令: %zu", bridge.GetQueuedCommandCount());
		ImGui::TextWrapped("最後の外部変更: %s", bridge.GetLastExternalChange().c_str());
		const auto metrics = bridge.GetCombatMetricsSnapshot();
		ImGui::SeparatorText("戦闘分析");
		ImGui::Text("戦闘記録: 動作中");
		ImGui::Text("分析セッション: %llu", static_cast<unsigned long long>(metrics.AnalysisSessionId));
		ImGui::Text("記録したイベント: %zu / %zu", metrics.RecordedEventCount, metrics.EventCapacity);
		ImGui::Text("戦闘時間: %.2f 秒", metrics.CombatDuration);
		ImGui::Text("受けた・与えたダメージ: %.1f / %.1f", metrics.PlayerDamageTaken, metrics.PlayerDamageDealt);
		ImGui::Text("プレイヤーの命中率: %.1f%%", metrics.PlayerHitRate * 100.0f);
		ImGui::Text("敵との平均距離: %.2f", metrics.AverageEnemyDistance);
		ImGui::Text("敵の攻撃範囲外にいた割合: %.1f%%", metrics.TimeOutsideEnemyAttackRangeRatio * 100.0f);
		ImGui::Text("ガード / パリィ / 無敵回避 / 防御失敗: %u / %u / %u / %u",
			metrics.GuardCount, metrics.ParryCount, metrics.InvincibleAvoidCount, metrics.DefenseFailureCount);
		if (ImGui::TreeNode("直近の防御結果と失敗理由"))
		{
			const auto resultLabel = [](PlayerDefense::Result result) {
				switch (result) {
				case PlayerDefense::Result::Blocked: return "ガード";
				case PlayerDefense::Result::Deflected: return "パリィ";
				case PlayerDefense::Result::Evaded: return "無敵回避";
				default: return "被弾";
				}
			};
			const auto reasonLabel = [](PlayerDefense::Reason reason) {
				switch (reason) {
				case PlayerDefense::Reason::Invincible: return "無敵中";
				case PlayerDefense::Reason::GuardUnavailable: return "ガード不可";
				case PlayerDefense::Reason::GuardInactive: return "ガード未入力";
				case PlayerDefense::Reason::OutsideGuardAngle: return "ガード角度外";
				case PlayerDefense::Reason::InsufficientStamina: return "スタミナ不足";
				case PlayerDefense::Reason::Guarded: return "正面防御";
				case PlayerDefense::Reason::Parried: return "受付内";
				case PlayerDefense::Reason::LethalChip: return "削りで死亡";
				default: return "理由なし";
				}
			};
			const auto events = bridge.CopyCombatEvents(0, 64);
			int shown = 0;
			for (auto it = events.rbegin(); it != events.rend() && shown < 8; ++it)
			{
				if (it->Type != CombatTuning::CombatEventType::DefenseResolved) continue;
				ImGui::Text("%.2f秒 敵%d %s / %s 被害%.1f スタミナ%.1f",
					it->Timestamp, it->EnemyId, resultLabel(it->DefenseResult),
					reasonLabel(it->DefenseReason), it->Damage, it->Stamina);
				++shown;
			}
			if (!shown) ImGui::TextUnformatted("防御結果の記録はまだありません。");
			ImGui::TreePop();
		}
		if (ImGui::Button("分析データをリセット##ResetCombatAnalysis")) bridge.QueueCombatMetricsReset();
#endif
	}
}

bool DebugTuningOverlay::Init(ID3D11Device* device, ID3D11DeviceContext* context)
{
	// DirectXデバイスがない状態ではImGuiを作れないので失敗扱いにする。
	if (!device || !context) return false;
	if (g_Initialized) return true;

	// ImGui本体のコンテキストを作成する。
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();

	// キーボード/ゲームパッド操作も受けられるようにしておく。
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;

	// 暗めのゲーム画面に合わせて、ImGui標準のダークテーマを使う。
	ImGui::StyleColorsDark();
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
	io.MouseDrawCursor = false; // Application owns the OS cursor; never draw a second cursor.

	// 日本語UI用にWindows標準のメイリオを使う。配布物へ外部フォントを同梱しない。
	// 読み込みに失敗したPCでもImGui自体は起動できるよう標準フォントへ戻す。
	io.Fonts->Clear();
	ImFontConfig config;
	config.OversampleH = 2;
	config.OversampleV = 1;
	ImFont* japaneseFont = nullptr;
	// GetGlyphRangesJapaneseだけではDualSense説明に使う幾何学記号が含まれない。
	// Meiryoが持つ○・□と、攻撃/決定表示の×を明示的にFont Atlasへ追加する。
	ImVector<ImWchar> japaneseAndControllerGlyphRanges;
	ImFontGlyphRangesBuilder glyphRangeBuilder;
	glyphRangeBuilder.AddRanges(io.Fonts->GetGlyphRangesJapanese());
	glyphRangeBuilder.AddChar(0x25CB); // ○ Circle
	glyphRangeBuilder.AddChar(0x25A1); // □ Square
	glyphRangeBuilder.AddChar(0x00D7); // × Cross
	glyphRangeBuilder.AddText("鎧");
#if defined(_DEBUG)
    for(const auto& field:PlannerTuning::Fields()){
        glyphRangeBuilder.AddText(field.Label.c_str());glyphRangeBuilder.AddText(field.Help.c_str());
        glyphRangeBuilder.AddText(field.Unit.c_str());glyphRangeBuilder.AddText(field.Disabled.c_str());
        glyphRangeBuilder.AddText(field.Target.c_str());glyphRangeBuilder.AddText(field.Timing.c_str());
        glyphRangeBuilder.AddText(field.OnEffect.c_str());glyphRangeBuilder.AddText(field.OffEffect.c_str());
    }
    for(const auto& field:PbrTuning::SceneFields()){glyphRangeBuilder.AddText(field.Label);glyphRangeBuilder.AddText(field.Help);}
    for(const auto& field:PbrTuning::MaterialFields()){glyphRangeBuilder.AddText(field.Label);glyphRangeBuilder.AddText(field.Help);}
    glyphRangeBuilder.AddText("輪郭光 輝度 遮蔽 露出 描画 即時反映 適用先 本編 専用照明 保存 再読込 初期値 診断 完成画面 補助光 環境光 範囲 倍率 色調 絞り込み");
    glyphRangeBuilder.AddText("設定一覧 オンオフ 現在の設定 強調色 横 変更不可 詳細 切替 過去 復元 対象 条件");
    glyphRangeBuilder.AddText("Codexが選んだ調整項目 依頼 提案 選定 理由 通常検索に戻る 提案を見る 受け取りました 適用しません");
    for(const auto* label:StageSurfacePanel::Labels)glyphRangeBuilder.AddText(label);
    for(const auto* label:StageSurfacePanel::StrengthLabels)glyphRangeBuilder.AddText(label);
    glyphRangeBuilder.AddText(StageSurfacePanel::StrengthHelp);glyphRangeBuilder.AddText("強さを初期値へ 法線マップをONにすると調整できます 描画の拡張設定をONにすると調整できます 変更は即時反映されます");
    glyphRangeBuilder.AddText(StageSurfacePanel::Help);glyphRangeBuilder.AddText(StageSurfacePanel::Scope);
#endif
	glyphRangeBuilder.AddText(GameplayControlsText(false));
	glyphRangeBuilder.AddText("マウス移動：視点　左クリック：パリィ　ポーズ中 F：FPS 表示切替");
	glyphRangeBuilder.AddText(GameplayControlsText(true));
	glyphRangeBuilder.AddText(TitleControlsText(false));
	glyphRangeBuilder.AddText(TitleControlsText(true));
	glyphRangeBuilder.AddText(GameplayControlsNote);
	glyphRangeBuilder.AddText(GameplayControlsBackHint);
	glyphRangeBuilder.AddText("門番 背後からの奇襲");
	glyphRangeBuilder.AddText(StageLoadingLabel);
	glyphRangeBuilder.AddText(StageLoadingFailureLabel);
	glyphRangeBuilder.AddText(StageLoadingBackLabel);
	glyphRangeBuilder.AddText(RandomDungeonStatusFormat);
	glyphRangeBuilder.AddText(BossRoomClosedText);
	glyphRangeBuilder.AddText(BossRoomOpenText);
	glyphRangeBuilder.AddText("敵を5体倒してボス部屋を開けよう ボス部屋が開いた！ ボスを倒そう");
	for (const char* text : AuthoredStageStartLabel) glyphRangeBuilder.AddText(text);
	for (const char* text : RandomDungeonStartLabel) glyphRangeBuilder.AddText(text);
#if defined(_DEBUG)
	glyphRangeBuilder.AddText("シードを固定 次回のシード 通路の最小長さ 向き直るまでの待機 変更はタイトルから次に反映 条件を満たせず生成に失敗");
#endif
	glyphRangeBuilder.AddText(ApproachGuideText);
	for (const char* text : CombatGuideText) glyphRangeBuilder.AddText(text);
	for (const char* text : LockedCombatGuideText) glyphRangeBuilder.AddText(text);
	glyphRangeBuilder.AddText("ポーズ ゲームを続ける リトライ 操作方法を確認する タイトルに戻る 上下キー 左スティック 選択 決定 再開 ポーズ画面に戻る");
	glyphRangeBuilder.AddText("探索を始める 制作ステージで試す ボスと戦う 操作方法 終了 探索完了 パリィ成功回数 ダメージを受けた回数 クリア時間 再挑戦 タイトルへ 左スティック 十字キー 戻る ↑ ↓");
	glyphRangeBuilder.AddText("仮演出を保存 保存値を再読込 既定値に戻す 保存しました 保存できませんでした 再読込しました 設定ファイルがありません 既定値へ戻しました 未保存");
	glyphRangeBuilder.AddText("見た目の技術を個別に比較 統合で追加・変更された描画 地形の追加描画 その他の現在の描画 画面空間の環境遮蔽 境界保持フィルタ 従来の8点方式 法線マップ 壁 床 天井 リムライト 輪郭光 画面空間反射 カラーグレーディング 露出 トーンマップ フォグ 距離の霧 IBL 環境マップ照明 反射 ブルーム 光のにじみ 白色スタジオ 暖色の洞窟 技術名ごとに今の画面で比較します 診断表示中 完成画面へ戻してください 戦闘通知 所有管理 血の反射");
	glyphRangeBuilder.AddText("技術名ごとに今の画面でON/OFFを比較します。値はすぐ反映。保存は下の描画設定を保存。本編とタイトルは上の適用先で切り替えます。面の細かな凹凸を光へ反映します。壁・床・天井を個別に切り替え、下の強さで差を確認できます。プレイヤー・敵・剣の縁に光を加えます。画面に映る不透明物を反射に使います。露出・色調補正を適用します。遠景を霧色に寄せます。環境マップの拡散光と反射を外します。選んだ環境で鎧・剣の光沢と暗部の明るさが変わります。明るい部分のにじみを加えます。既存設定に従う場合は松明の設定も確認してください。単独の技術スイッチはありません。");
	glyphRangeBuilder.AddText("比較一覧 同じ場所でON/OFFを切り替え、背後のゲーム画面を比較できます。照明条件やカメラ位置を揃えてご覧ください。壁・床・天井の法線マップは表の下にあります。法線マップの比較（壁・床・天井）各面の法線マップだけを切り替えます。描画の拡張設定がOFFなら凹凸は表示されません。材質設定は本編・タイトルで共通です。技術・適用先 凹凸の強さ 全体PBRがOFFのため非表示 描画設定に未保存の変更あり 描画設定は保存済み 細かな凹凸を照明と付着した血の反射へ反映します。平らな面の法線で照らします。他の面は変えません。プレイヤー・敵・剣も従来のライトによる描画へ切り替えます。");
	glyphRangeBuilder.AddText("左スティックの倒し具合は方向と歩き・走りの選択に使います。移動速度とモーションの速さはキーボードと同じ二段階です。");
	glyphRangeBuilder.BuildRanges(&japaneseAndControllerGlyphRanges);
	const char* japaneseFontPath = "C:\\Windows\\Fonts\\meiryo.ttc";
	std::error_code fontPathError;
	if (std::filesystem::exists(japaneseFontPath, fontPathError) && !fontPathError)
	{
		japaneseFont = io.Fonts->AddFontFromFileTTF(
			japaneseFontPath,
			18.0f,
			&config,
			japaneseAndControllerGlyphRanges.Data);
	}
	if (!japaneseFont)
	{
		io.Fonts->AddFontDefault();
	}
	// Latin glyphs only keep the atlas small while rendering the large death title sharply.
	const char* gameOverFontPath = "C:\\Windows\\Fonts\\georgiab.ttf";
	std::error_code gameOverFontError;
	g_GameOverFont = std::filesystem::exists(gameOverFontPath, gameOverFontError) && !gameOverFontError
		? io.Fonts->AddFontFromFileTTF(gameOverFontPath, 82.0f, nullptr, io.Fonts->GetGlyphRangesDefault())
		: nullptr;
	io.Fonts->Build();

	// Win32入力とDirectX11描画へImGuiを接続する。
	if (!ImGui_ImplWin32_Init(Application::GetWindow()))
	{
		ImGui::DestroyContext();
		return false;
	}
	if (!ImGui_ImplDX11_Init(device, context))
	{
		ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();
		return false;
	}

	// プレイヤーHUD用の画像をassets/textureから読み込む。
	// 失敗してもDrawTextureGauge側で矩形バーに戻るので、素材差し替え中でもゲームは止まらない。
	g_HpGaugeTextureLoaded = g_HpGaugeTexture.Load("assets/texture/Hp.png");
	g_StaminaGaugeTextureLoaded = g_StaminaGaugeTexture.Load("assets/texture/Sutamina.png");
	g_HitBurstTextureLoaded = g_HitBurstTexture.Load("assets/texture/CC0/Kenney_ParticlePack/hit_burst_256.png");
	g_TitleWordmarkTextureLoaded = g_TitleWordmarkTexture.Load("assets/Generated/UI/Title/GLOAMHOLD_Wordmark.png");
	g_ControlsGuideTextureLoaded = g_ControlsGuideTexture.Load("assets/Generated/UI/Controls/Controls_Gothic.png");
	g_TitleBackgroundTextureAttempted = !PresentationTrial::Current().Title;
	if (g_TitleBackgroundTextureAttempted)
		g_TitleBackgroundTextureLoaded = g_TitleBackgroundTexture.Load("assets/Generated/UI/Title/Title_Background.png");
	const bool loadingFrameLoaded =
		g_LoadingBarFrameTexture.Load("assets/Generated/UI/Loading/LoadingBar_Frame.png");
	const bool loadingBackgroundLoaded =
		g_LoadingBarBackgroundTexture.Load("assets/Generated/UI/Loading/LoadingBar_Background.png");
	const bool loadingFillLoaded =
		g_LoadingBarFillTexture.Load("assets/Generated/UI/Loading/LoadingBar_Fill.png");
	g_LoadingBarTexturesLoaded = loadingFrameLoaded && loadingBackgroundLoaded && loadingFillLoaded;

	g_Initialized = true;
	// This registry also supplies saved stage/light placement in gameplay builds.
	StageObjectEditor::Initialize();
	return true;
}

void DebugTuningOverlay::Draw()
{
	// 初期化前は何も描かない。
	if (!g_Initialized) return;
#if defined(_DEBUG)
	struct PlannerFrame{
        bool Active;PlannerTuning::Snapshot Before;
        PlannerFrame():Active(GameTuning::IsOverlayVisible() && Game::GetInstance()->GetCurrentSceneName()!=ANIMATION_EDITOR){
            (void)PlannerTuning::Saved();if(Active)Before=PlannerTuning::Capture();
        }
        ~PlannerFrame(){if(Active)PlannerTuning::Edits().Observe(Before,ImGui::IsAnyItemActive());}
    } plannerFrame;
	PrepareAttackAnimationEditorFrame();
#endif

	// ImGuiの1フレームを開始する。
#if defined(_DEBUG)
    if(PlannerSuggestion::PrepareGlyphs())ImGui_ImplDX11_InvalidateDeviceObjects();
#endif
	ImGui_ImplDX11_NewFrame();
	ImGui_ImplWin32_NewFrame();
	SubmitGamepadNavigationInput();
#if defined(_DEBUG)
	WorkshopSwordFrameTestInput::FeedAfterPlatformPolling();
#endif
	ImGui::NewFrame();
#if defined(_DEBUG)
	UpdateControllerDebugShortcuts();
#endif
    // Workshop navigation focus must not swallow H/Enter after returning to
    // gameplay/title. Only clear focus when changing scenes, not while editing.
    if(auto* game=Game::GetInstance())
    {
        static int previousScene=-1;
        const int scene=static_cast<int>(game->GetCurrentSceneName());
        if(scene!=previousScene){ImGui::SetWindowFocus(nullptr);previousScene=scene;}
    }

#if defined(_DEBUG)
	if (Game::GetInstance() && Game::GetInstance()->GetCurrentSceneName() == ANIMATION_EDITOR)
	{
		if (auto* editor = dynamic_cast<AnimationEditorScene*>(Game::GetInstance()->GetCurrentScene()))
			editor->DrawEditorUI();
		ImGui::Render();
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		return;
	}
#endif
	if (Game::GetInstance() && Game::GetInstance()->GetCurrentSceneName() == LOADING)
	{
		if (LoadingScene* loading = dynamic_cast<LoadingScene*>(Game::GetInstance()->GetCurrentScene()))
		{
			ImDrawList* drawList = ImGui::GetForegroundDrawList();
			const ImVec2 display = ImGui::GetIO().DisplaySize;
			if (loading->HasFailed())
			{
				ImFont* font = ImGui::GetFont();
				constexpr float fontSize = 18.0f;
				const float panelWidth = (std::min)(760.0f, (std::max)(display.x - 32.0f, 1.0f));
				const float wrap = (std::max)(panelWidth - 40.0f, 1.0f);
				const char* reason = loading->GetCurrentTask().c_str();
				const ImVec2 reasonSize = font->CalcTextSizeA(fontSize, FLT_MAX, wrap, reason);
				const float panelHeight = 114.0f + reasonSize.y;
				const ImVec2 top((display.x - panelWidth) * 0.5f, (display.y - panelHeight) * 0.5f);
				const ImVec2 bottom(top.x + panelWidth, top.y + panelHeight);
				drawList->AddRectFilled(top, bottom, HudPanelColor, 8.0f);
				drawList->AddRect(top, bottom, HudFrameColor, 8.0f);
				DrawCenteredText(drawList, StageLoadingFailureLabel, top.y + 17.0f, 22.0f, IM_COL32(255, 195, 165, 255));
				drawList->AddText(font, fontSize, ImVec2(top.x + 20.0f, top.y + 54.0f), HudTextColor, reason, nullptr, wrap);
				DrawCenteredText(drawList, StageLoadingBackLabel, bottom.y - 35.0f, 18.0f, HudTextColor);
				ImGui::Render();
				ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
				return;
			}
			const int percent = static_cast<int>(loading->GetDisplayedProgress() * 100.0f);
			char progressText[32]{};
			std::snprintf(progressText, sizeof(progressText), "%d%%", percent);
			const ImVec2 progressSize = ImGui::CalcTextSize(progressText);
			const ImVec2 taskSize = ImGui::CalcTextSize(StageLoadingLabel);
			const float phase = static_cast<float>(ImGui::GetTime()) * 4.0f;
			for (int dot = 0; dot < 12; ++dot)
			{
				const float angle = phase + dot * DirectX::XM_2PI / 12.0f;
				drawList->AddCircleFilled(ImVec2(display.x * 0.5f + std::cos(angle) * 14.0f,
					display.y * 0.58f + std::sin(angle) * 14.0f), 2.0f,
					IM_COL32(235, 177, 91, 30 + dot * 18));
			}
			const float frameWidth = (std::min)(display.x * 0.78f, 1000.0f);
			const float frameHeight = frameWidth * 0.125f;
			// Leave extra room below the bar. On high-DPI Windows displays the logical
			// ImGui height can be larger than the client framebuffer height.
			const ImVec2 frameMin((display.x - frameWidth) * 0.5f, display.y * 0.63f);
			const ImVec2 frameMax(frameMin.x + frameWidth, frameMin.y + frameHeight);
			const float insetX = frameWidth * 0.065f;
			const float insetY = frameHeight * 0.30f;
			const ImVec2 barMin(frameMin.x + insetX, frameMin.y + insetY);
			const ImVec2 barMax(frameMax.x - insetX, frameMax.y - insetY);
			// Keep the progress readable even over a dark floor in the background image.
			drawList->AddRectFilled(frameMin, frameMax, IM_COL32(0, 0, 0, 205), 8.0f);
			if (g_LoadingBarTexturesLoaded)
			{
				drawList->AddImage(
					reinterpret_cast<ImTextureID>(g_LoadingBarBackgroundTexture.GetShaderResourceView()),
					barMin,
					barMax);
				if (loading->GetDisplayedProgress() > 0.0f)
				{
					const ImVec2 fillMax(barMin.x + (barMax.x - barMin.x) * loading->GetDisplayedProgress(), barMax.y);
					drawList->AddImage(reinterpret_cast<ImTextureID>(g_LoadingBarFillTexture.GetShaderResourceView()), barMin, fillMax,
						ImVec2(0.0f, 0.0f), ImVec2(loading->GetDisplayedProgress(), 1.0f));
				}
				drawList->AddImage(
					reinterpret_cast<ImTextureID>(g_LoadingBarFrameTexture.GetShaderResourceView()),
					frameMin,
					frameMax);
			}
			else
			{
				drawList->AddRectFilled(barMin, barMax, IM_COL32(24, 21, 24, 255));
				const ImVec2 fillMax(barMin.x + (barMax.x - barMin.x) * loading->GetDisplayedProgress(), barMax.y);
				drawList->AddRectFilled(barMin, fillMax, IM_COL32(145, 24, 20, 255));
			}
			drawList->AddRect(frameMin, frameMax, IM_COL32(165, 135, 82, 255), 8.0f, 0, 2.0f);
			drawList->AddText(ImVec2((display.x - taskSize.x) * 0.5f, display.y * 0.54f), IM_COL32(225, 215, 190, 255), StageLoadingLabel);
			drawList->AddText(ImVec2((display.x - progressSize.x) * 0.5f, display.y * 0.58f), IM_COL32(245, 230, 195, 255), progressText);
		}
		ImGui::Render();
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		return;
	}

	DrawGameplayHud();
	DrawGameFlowOverlay();
	if (auto* game = Game::GetInstance(); game && game->GetCurrentSceneName() == STAGE1 &&
		game->IsGameplayFpsVisible() && !game->IsControlsHelpVisible())
	{
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		const float fps = ImGui::GetIO().Framerate;
		char label[64];
		std::snprintf(label, sizeof(label), "FPS %.1f  (%.1f ms)", fps, fps > 0.0f ? 1000.0f / fps : 0.0f);
		ImDrawList* draw = ImGui::GetForegroundDrawList();
		const ImVec2 size = ImGui::CalcTextSize(label);
		const ImVec2 min((display.x - size.x) * .5f - 12.0f, 8.0f);
		draw->AddRectFilled(min, ImVec2(min.x + size.x + 24.0f, min.y + size.y + 10.0f), IM_COL32(8, 9, 12, 205), 5.0f);
		draw->AddText(ImVec2(min.x + 12.0f, min.y + 5.0f), IM_COL32(240, 225, 190, 255), label);
	}

#if defined(_DEBUG)
	if (GameTuning::IsOverlayVisible())
	{
		ImGuiIO& io = ImGui::GetIO();
		constexpr float windowMargin = 8.0f;
		const ImVec2 maxWindowSize((std::max)(1.0f, io.DisplaySize.x - windowMargin * 2.0f),
			(std::max)(1.0f, io.DisplaySize.y - windowMargin * 2.0f));
		ImGui::SetNextWindowPos(ImVec2((std::max)(8.f, io.DisplaySize.x-576.f), 32.f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(560.f, (std::min)(760.f,io.DisplaySize.y-48.f)), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), maxWindowSize);
		ImGui::Begin("GLOAMHOLD / 調整パネル###GameplayTuningV2");
        if(!ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl){
            if(ImGui::IsKeyPressed(ImGuiKey_Z,false)){if(ImGui::GetIO().KeyShift)PlannerTuning::Edits().Forward();else PlannerTuning::Edits().Back();}
            if(ImGui::IsKeyPressed(ImGuiKey_Y,false))PlannerTuning::Edits().Forward();
        }
		// Fit saved window positions after switching to a smaller display size.
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			const ImVec2 position = ImGui::GetWindowPos();
			const ImVec2 size = ImGui::GetWindowSize();
			const ImVec2 visiblePosition(
				std::clamp(position.x, windowMargin, (std::max)(windowMargin, io.DisplaySize.x - size.x - windowMargin)),
				std::clamp(position.y, windowMargin, (std::max)(windowMargin, io.DisplaySize.y - size.y - windowMargin)));
			if (visiblePosition.x != position.x || visiblePosition.y != position.y)
				ImGui::SetWindowPos(visiblePosition);
		}

        g_TuningPanelMin=ImGui::GetWindowPos();
        const auto panelSize=ImGui::GetWindowSize();
        g_TuningPanelMax=ImVec2(g_TuningPanelMin.x+panelSize.x,g_TuningPanelMin.y+panelSize.y);
        static const char* saveAllStatus="";
        if(ImGui::Button("保存##QuickSave")){
            const auto base=EditorPersistence::SaveAll();const bool pbr=GameTuning::SavePbrTuning(),title=PresentationTrial::Save();
            if(base.Tuning)PlannerTuning::MarkSaved(0);if(pbr)PlannerTuning::MarkSaved(1);if(title)PlannerTuning::MarkSaved(2);
            saveAllStatus=base.Succeeded() && pbr && title?"設定・配置・描画・タイトルを保存しました。":"一部を保存できませんでした。各設定の保存先を確認してください。";
        }
        ImGui::SameLine();if(ImGui::Button("読込##QuickLoad")){
            const auto base=EditorPersistence::LoadAll();const bool pbr=GameTuning::LoadPbrTuning(),title=PresentationTrial::Load();
            if(base.Tuning)PlannerTuning::MarkSaved(0);if(pbr)PlannerTuning::MarkSaved(1);if(title)PlannerTuning::MarkSaved(2);
            saveAllStatus=base.Succeeded() && pbr && title?"保存値を再読込しました。":"一部を再読込できませんでした。";
        }
        ImGui::SameLine();ImGui::Checkbox("パッドでUI操作",&g_GamepadUiNavigation);
        ImGui::SameLine();ImGui::Checkbox("補助線",&g_DebugDrawEnabled);
        ImGui::TextWrapped("F1:閉じる / パネル外:視点・攻撃 / 数値入力中だけキーボードを停止");
        if(*saveAllStatus)ImGui::TextWrapped("%s",saveAllStatus);
        if(ImGui::CollapsingHeader("FPS・処理時間の詳細")){
		static float performanceWindowSec=0.0f, performanceMaxFrameSec=0.0f;
		static int performanceFrames=0;
		static float measuredAverageFps=60.0f, measuredMinimumFps=60.0f, measuredAverageFrameMs=16.67f;
		const float measuredFrameSec=(std::max)(Application::GetRawFrameTime(),0.000001f);
		performanceWindowSec+=measuredFrameSec; performanceMaxFrameSec=(std::max)(performanceMaxFrameSec,measuredFrameSec); ++performanceFrames;
		if(performanceWindowSec>=1.0f) {
			measuredAverageFps=static_cast<float>(performanceFrames)/performanceWindowSec;
			measuredAverageFrameMs=performanceWindowSec*1000.0f/static_cast<float>(performanceFrames);
			measuredMinimumFps=1.0f/(std::max)(performanceMaxFrameSec,0.000001f);
			performanceWindowSec=0.0f; performanceMaxFrameSec=0.0f; performanceFrames=0;
		}
		ImGui::SeparatorText("パフォーマンス（直近1秒）");
		ImGui::Text("FPS: %.1f  平均FPS: %.1f  最低FPS: %.1f",1.0f/measuredFrameSec,measuredAverageFps,measuredMinimumFps);
		ImGui::Text("フレーム時間: %.2f ms  平均: %.2f ms",measuredFrameSec*1000.0f,measuredAverageFrameMs);
		const auto& componentStats = PerformanceProfiler::GetStats();
		static constexpr const char* componentNames[] = { "入力", "Debugツール", "Scene", "Player", "Collision", "Player Animation", "Animation Pose", "Skinning", "Vertex Upload", "Enemy AI", "Enemy Animation", "松明", "その他Update", "Camera", "Shadow", "Render", "Bloom", "Present" };
		if (ImGui::TreeNode("処理別フレーム時間"))
		{
			for (size_t i = 0; i < componentStats.size(); ++i)
			{
				const auto& stats = componentStats[i];
				ImGui::Text("%-18s 現在 %7.2f ms / 平均 %7.2f ms / 最大 %7.2f ms", componentNames[i], stats.LastMs,
					stats.Frames ? stats.TotalMs / stats.Frames : 0.0, stats.MaxMs);
			}
			ImGui::TreePop();
		}
		ImGui::Text("現在アクション: %s", Application::GetCurrentPerformanceActionName());
		if (ImGui::TreeNode("アクション別計測"))
		{
			if (ImGui::Button("計測をリセット")) Application::ResetActionPerformanceStats();
			if (ImGui::BeginTable("ActionPerformanceTable", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
			{
				ImGui::TableSetupColumn("状態"); ImGui::TableSetupColumn("平均FPS"); ImGui::TableSetupColumn("最低FPS");
				ImGui::TableSetupColumn("更新 ms"); ImGui::TableSetupColumn("描画 ms"); ImGui::TableSetupColumn("最大ms");
				ImGui::TableHeadersRow();
				for (const ActionPerformanceStats& stats : Application::GetActionPerformanceStats())
				{
					if (stats.FrameCount == 0) continue;
					ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(stats.Name);
					ImGui::TableSetColumnIndex(1); ImGui::Text("%.1f", stats.FrameCount / stats.TotalFrameSeconds);
					ImGui::TableSetColumnIndex(2); ImGui::Text("%.1f", 1000.0 / stats.MaxFrameMs);
					ImGui::TableSetColumnIndex(3); ImGui::Text("%.2f", stats.TotalUpdateMs / stats.FrameCount);
					ImGui::TableSetColumnIndex(4); ImGui::Text("%.2f", stats.TotalDrawMs / stats.FrameCount);
					ImGui::TableSetColumnIndex(5); ImGui::Text("%.2f", stats.MaxWorkMs);
				}
				ImGui::EndTable();
			}
			ImGui::TreePop();
		}
		ImGui::Separator();

        }
        if(ImGui::CollapsingHeader("保存先・画面表示・外部ツール")){
		DrawDisplaySection();
		GameVersionComparison::DrawEntry(GameTuning::GetTuningFilePath());
		DrawFileSection();
		DrawMcpBridgeSection();
        }
        static int selectedDebugTab=-1;
        if(PlannerSuggestion::Current().OpenRequested){selectedDebugTab=-1;PlannerSuggestion::Current().OpenRequested=false;}

        static const char* fullTabNames[]={"すぐ調整（検索）","全体・プレイヤー","移動・カメラ","攻撃調整","攻撃タイムライン","コントローラー","アニメーション","敵AI","戦闘・ライト","シャドウ","描画・照明",
#if defined(_DEBUG)
            "オブジェクト編集",
#endif
            "ツール","タイトル・リザルト"};
        const auto revealTitleModel=[](){if(auto* game=Game::GetInstance();game && game->GetCurrentSceneName()==TITLE)ImGui::SetWindowPos(ImVec2(8,32));};
        if(ImGui::Button("描画・照明へ")){selectedDebugTab=9;revealTitleModel();}
        ImGui::SameLine();if(ImGui::Button("タイトル編集へ")){selectedDebugTab=12;revealTitleModel();}
        int tabChoice=selectedDebugTab+1;
        if(ImGui::Combo("調整したい内容",&tabChoice,fullTabNames,IM_ARRAYSIZE(fullTabNames)))selectedDebugTab=tabChoice-1;

		if(selectedDebugTab<0)DrawQuickTuningPanel();
        if(selectedDebugTab>=0)
		{
			if(selectedDebugTab==0)
			{
                selectedDebugTab=0;
				DrawRandomDungeonSection();
				DrawPlayerSection();

			}
			if(selectedDebugTab==1)
			{
                selectedDebugTab=1;
				DrawQuickMovementSection();
				DrawCameraRelativeMovementSection();
				DrawCameraSection();

			}
			if(selectedDebugTab==2)
			{
                selectedDebugTab=2;
                ImGui::TextWrapped("攻撃の時間・接続・入力は工房に統合しました。モデルと動作を選び、本編と同じ時間で確認できます。");
                if(ImGui::Button("攻撃をアニメーション工房で調整")){AnimationEditorScene::RequestPlannerMotion("Attack1");Game::GetInstance()->RequestSceneChange(ANIMATION_EDITOR);}
                DrawPlannerValues("Attack01",static_cast<int>(GameTuning::Player().UseTemporaryPlayerModel),[]{});
                if(ImGui::CollapsingHeader("開発用の旧攻撃プレビュー（詳細）"))DrawAttackAnimationEditor();

			}
			if(selectedDebugTab==3)
			{
                selectedDebugTab=3;
				DrawTimelineSection();

			}
			if(selectedDebugTab==4)
			{
                selectedDebugTab=4;
				DrawControllerSection();

			}
			if(selectedDebugTab==5)
			{
                selectedDebugTab=5;
                ImGui::TextWrapped("アニメーションの編集は工房にまとめました。本編の同じ設定を下の共通部品でも編集できます。");
                if(ImGui::Button("アニメーション工房を開く"))Game::GetInstance()->RequestSceneChange(ANIMATION_EDITOR);
                DrawPlannerValues("Idle",static_cast<int>(GameTuning::Player().UseTemporaryPlayerModel),[]{});
                if(ImGui::CollapsingHeader("開発用の旧アニメーション詳細"))DrawAnimationTuningTab();

			}
			if(selectedDebugTab==6)
			{
                selectedDebugTab=6;
				DrawEnemyStatusSection();
				DrawEnemyAiSection();

			}
			if(selectedDebugTab==7)
			{
                selectedDebugTab=7;
                DrawPlayerSurroundLightSection();
                if (ImGui::CollapsingHeader("戦闘エフェクトの発火・表示時間", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    auto& action = GameTuning::Action();
                    const PlayerActionTuning defaults{};
                    auto& contact = WeaponContact::Settings();
                    auto& blood = GameTuning::BloodImpact();
                    ImGui::TextDisabled("発火までの秒数は接触・命中確定から計測。0なら従来どおり即時です。");
                    ImGui::SeparatorText("剣の火花");
                    ImGui::SliderFloat("壁接触 [秒]##EffectWall", &contact.WallSparkDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("通常ガード [秒]##EffectGuard", &contact.GuardSparkDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("パリィ成功 [秒]##EffectParry", &contact.ParrySparkDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("パリィ追撃 [秒]##EffectFollowUp", &contact.FollowUpSparkDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("火花の表示時間倍率##EffectSparkLife", &contact.SparkLifeScale, .1f, 3.f, "%.2f");
                    ImGui::SeparatorText("命中・溜め演出");
                    ImGui::SliderFloat("敵への命中から画面演出まで [秒]##EffectHit", &action.EnemyHitEffectDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("敵の命中演出の表示時間 [秒]##EffectHitLife", &action.EnemyHitEffectSec, .03f, 1.f, "%.3f");
                    ImGui::SliderFloat("最大溜め成立から演出まで [秒]##EffectCharge", &action.FullChargeEffectDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("最大溜め演出の表示時間 [秒]##EffectChargeLife", &action.FullChargeEffectDurationSec, .05f, 1.f, "%.3f");
                    ImGui::SliderFloat("剣・身体の残像の表示時間 [秒]##EffectBlur", &action.AttackMotionBlurDurationSec, .025f, .15f, "%.3f");
                    ImGui::SliderFloat("敵の溜め斬り残光の表示時間 [秒]##EffectEnemyTrail", &contact.EnemyChargedBladeTrailSec, .02f, .5f, "%.3f");
                    ImGui::SliderFloat("敵の溜め光の出始め [予備動作比]##EffectEnemyHaloStart", &contact.EnemyChargeHaloStartRate, 0.f, .95f, "%.2f");
                    ImGui::SliderFloat("敵の溜め光が最大になる位置 [予備動作比]##EffectEnemyHaloFull", &contact.EnemyChargeHaloFullRate, .01f, 1.f, "%.2f");
                    ImGui::SeparatorText("血しぶき");
                    ImGui::SliderFloat("命中から血滴まで [秒]##EffectBlood", &blood.HitDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("敵撃破から血滴まで [秒]##EffectDeathBlood", &blood.DeathDelaySec, 0, .5f, "%.3f");
                    ImGui::SliderFloat("血滴の表示時間倍率##EffectDropLife", &blood.DropLifeScale, .1f, 3.f, "%.2f");
                    ImGui::TextDisabled("血痕は命中時に付きます。攻撃判定、ダメージ、パリィ判定は変更しません。");
                    if (ImGui::Button("発火・表示時間を初期値へ##ResetEffectTiming"))
                    {
                        contact.WallSparkDelaySec=contact.GuardSparkDelaySec=contact.ParrySparkDelaySec=contact.FollowUpSparkDelaySec=0.f;
                        contact.SparkLifeScale=1.f;contact.EnemyChargedBladeTrailSec=.10f;
                        contact.EnemyChargeHaloStartRate=.06f;contact.EnemyChargeHaloFullRate=.78f;
                        action.EnemyHitEffectDelaySec=defaults.EnemyHitEffectDelaySec;
                        action.EnemyHitEffectSec=defaults.EnemyHitEffectSec;
                        action.FullChargeEffectDelaySec=defaults.FullChargeEffectDelaySec;
                        action.FullChargeEffectDurationSec=defaults.FullChargeEffectDurationSec;
                        action.AttackMotionBlurDurationSec=defaults.AttackMotionBlurDurationSec;
                        blood.HitDelaySec=blood.DeathDelaySec=0.f;blood.DropLifeScale=1.f;
                    }
                }
                if (ImGui::CollapsingHeader("攻撃モーションブラー", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    auto& action = GameTuning::Action();
                    const PlayerActionTuning defaults{};
                    bool attackMotionBlur = action.AttackMotionBlurEnabled >= 0.5f;
                    if (ImGui::Checkbox("残像を有効にする", &attackMotionBlur))
                        action.AttackMotionBlurEnabled = attackMotionBlur ? 1.0f : 0.0f;
                    DrawFloatTool("剣の残像の強さ", action.AttackMotionBlurSwordStrength, defaults.AttackMotionBlurSwordStrength, 0.01f, 0.0f, 1.0f, "%.2f");
                    DrawFloatTool("プレイヤーの残像の強さ", action.AttackMotionBlurBodyStrength, defaults.AttackMotionBlurBodyStrength, 0.01f, 0.0f, 1.0f, "%.2f");
                    DrawFloatTool("残像の持続時間", action.AttackMotionBlurDurationSec, defaults.AttackMotionBlurDurationSec, 0.005f, 0.025f, 0.15f, "%.3f 秒");
                }
                if(ImGui::CollapsingHeader("命中時の血しぶき")) {
                    if(auto* blood=Game::GetInstance()->GetFirstObject<BloodEffect>()) blood->DrawControls(Game::GetInstance()->GetCamera());
                    else ImGui::TextUnformatted("本編シーンで調整できます。");
                }
				DrawAudioSection();
                if (ImGui::CollapsingHeader("シーン遷移")) {
                    auto& tuning = GameTuning::Transition();
                    bool enabled = tuning.Enabled >= 0.5f;
                    if (ImGui::Checkbox("フェード有効", &enabled)) tuning.Enabled = enabled ? 1.0f : 0.0f;
                    ImGui::SliderFloat("フェードアウト時間", &tuning.FadeOutSeconds, 0, 2, "%.2f s");
                    ImGui::SliderFloat("フェードイン時間", &tuning.FadeInSeconds, 0, 2, "%.2f s");
                    ImGui::TextUnformatted("設定は次の遷移から反映。保存・読込は共通項目を使用。");
                    if (auto* game = Game::GetInstance()) {
                        const auto& fade = game->GetTransition();
                        const char* names[] = {"Title", "Loading", "Stage1", "Result", "Animation editor"};
                        ImGui::Text("%s / Alpha %.3f", fade.Name(), fade.DrawAlpha());
                        ImGui::Text("%s -> %s", names[game->GetCurrentSceneName()], names[game->GetTransitionTarget()]);
                        ImGui::Text("準備・描画待ち: %s", fade.State == SceneTransition::Phase::DestinationDraw ? "yes" : "no");
                    }
                }
				if (ImGui::CollapsingHeader("身体接触（移動用）")) {
                    auto& body=GameTuning::BodyContact();
                    ImGui::SliderFloat("プレイヤー半径",&body.PlayerRadius,.25f,2,"%.2f");
                    ImGui::SliderFloat("敵の半径",&body.EnemyRadius,.25f,2,"%.2f");
                    ImGui::SliderFloat("身体の高さ",&body.Height,1,6,"%.2f");
                    bool draw=body.DebugDraw>=.5f;
                    if(ImGui::Checkbox("身体コライダーを表示",&draw))body.DebugDraw=draw?1.0f:0.0f;
                    ImGui::TextUnformatted("足元中心。攻撃・被弾判定とは別。死体は接触対象外。");
                }
                DrawActionSection();
				DrawLightSection();
				DrawAnimationSection();

			}
			if(selectedDebugTab==8)
			{
                selectedDebugTab=8;
				DrawShadowSection();

			}
			if(selectedDebugTab==9)
			{
				selectedDebugTab = 9;
				#if defined(_DEBUG)
				DrawPbrTuningPanel();
                if(ImGui::CollapsingHeader("プレイヤーの補助光（本編）"))DrawPlayerSurroundLightSection();
                if(ImGui::CollapsingHeader("基本のライト（本編・拡張ライト上書きが無効のとき）"))DrawLightSection();
				if (ImGui::CollapsingHeader("従来の3対象の調整 (Legacy PBR)")) DrawModelPbrSection();
				#endif

			}
			#if defined(_DEBUG)
			if(selectedDebugTab==10)
			{
                selectedDebugTab=10;
				StageObjectEditor::DrawImGui(Game::GetInstance() ? Game::GetInstance()->GetCamera() : nullptr);

			}
			#endif
#if defined(_DEBUG)
            constexpr int toolsTab=11;
#else
            constexpr int toolsTab=10;
#endif
			if(selectedDebugTab==toolsTab)
			{
                selectedDebugTab=toolsTab;
				DrawRegisteredToolSection();

			}
			if(selectedDebugTab==toolsTab+1)
			{
				selectedDebugTab=toolsTab+1;
				auto& trial=PresentationTrial::Current();
				static const char* trialStatus="";
				ImGui::TextWrapped("適用先：タイトル専用。本編の照明は変えません。3D表示・ライトはタイトルで即時反映します。");
				ImGui::Checkbox("3Dタイトルを表示（即時反映）",&trial.Title);
                if(!trial.Title)ImGui::TextWrapped("現在は背景画像です。画像にライトは反映されません。3Dタイトルを有効にするとモデルと背景を照らせます。");
				ImGui::Checkbox("リザルト仮演出",&trial.Result);
				ImGui::SeparatorText("タイトルの30秒自動演出");
				ImGui::Checkbox("自動演出を再生",&trial.CinematicEnabled);
				if(auto* game=Game::GetInstance())
					if(auto* title=dynamic_cast<TitleScene*>(game->GetCurrentScene()))
						if(auto* cinematic=title->GetCinematic())
						{
							ImGui::Text("区間: %s / %.1f / 30秒",cinematic->GetSegmentName(),cinematic->GetTime());
							if(ImGui::Button(cinematic->IsPaused()?"再開##TitleCinematic":"一時停止##TitleCinematic"))
								cinematic->SetPaused(!cinematic->IsPaused());
							ImGui::SameLine();
							if(ImGui::Button("最初から再生##TitleCinematic") && title->GetPreviewMesh())
								cinematic->Restart(*title->GetPreviewMesh());
						}
				ImGui::TextWrapped("プレイヤー位置・専用カメラ・タイトル照明は下の既存項目を使用します。変更は現在のタイトルに反映され、保存後は再起動しても維持されます。");
				ImGui::SeparatorText("タイトル専用");
				ImGui::DragFloat3("モデル位置",trial.ModelPosition.data(),.05f,-256.f,256.f);
				ImGui::SliderFloat("モデル向き [度]",&trial.ModelYawDeg,-180.f,180.f);
				ImGui::DragFloat3("専用カメラ位置",trial.TitleEye.data(),.05f,-256.f,256.f);
				ImGui::DragFloat3("専用カメラ注視点",trial.TitleFocus.data(),.05f,-256.f,256.f);
				ImGui::SliderFloat("画角 [度]",&trial.TitleFovDeg,25.f,75.f);
				ImGui::SliderFloat("カメラ移動時間 [秒]",&trial.CameraMoveSec,.05f,2.f);
				ImGui::SliderFloat("メニューフェード時間 [秒]",&trial.FadeSec,.05f,2.f);
                ImGui::BeginDisabled(!trial.Title);
				ImGui::ColorEdit3("専用照明の色 [RGB 0～1]",trial.LightColor.data(),ImGuiColorEditFlags_Float);
				ImGui::SliderFloat("専用照明の強さ [倍率]",&trial.LightIntensity,0.f,5.f);
                ImGui::DragFloat3("モデルからの照明位置 [距離]",trial.LightOffset.data(),.05f,-50.f,50.f);
                ImGui::DragFloat("モデル照明の範囲 [距離]",&trial.LightRange,.1f,.5f,50.f);
                ImGui::TextWrapped("モデル位置に上の相対位置を足して照らします。色・強さは背景の松明にも反映。環境光・輪郭光・露出は「描画・照明へ」で適用先をタイトルにしてください。");
                if(ImGui::Button("タイトル照明を初期値へ")){
                    const PresentationTrial::Settings defaults;trial.LightColor=defaults.LightColor;trial.LightIntensity=defaults.LightIntensity;
                    trial.LightOffset=defaults.LightOffset;trial.LightRange=defaults.LightRange;PbrTuning::Scene(true)=PbrTuning::SceneDefaults(true);
                }
                ImGui::EndDisabled();
				ImGui::SeparatorText("リザルト専用");
				ImGui::SliderFloat("完了表示まで [秒]",&trial.CompleteLabelSec,0.f,3.f);
				ImGui::SliderFloat("記録表示まで [秒]",&trial.StatsSec,0.f,5.f);
				ImGui::SliderFloat("カメラの寄り [距離]",&trial.ResultCameraApproach,0.f,2.f);
				ImGui::SliderFloat("演出音量",&trial.CueVolume,0.f,1.f);
				if(ImGui::Button("仮演出を保存")){const bool ok=PresentationTrial::Save();if(ok)PlannerTuning::MarkSaved(2);trialStatus=ok?"保存しました":"保存できませんでした";}
				ImGui::SameLine();if(ImGui::Button("保存値を再読込")){const bool ok=PresentationTrial::Load();if(ok)PlannerTuning::MarkSaved(2);trialStatus=ok?"再読込しました":"設定を読めませんでした（現在値を保持）";}
				ImGui::SameLine();if(ImGui::Button("既定値に戻す")){PresentationTrial::Defaults();trialStatus="既定値へ戻しました（未保存）";}
				ImGui::TextUnformatted(trialStatus);
                const auto titlePath=PresentationTrial::FilePath().generic_u8string();
                ImGui::TextWrapped("保存先：%s",reinterpret_cast<const char*>(titlePath.c_str()));
				ImGui::TextWrapped("3D表示をOFFにすると以前の背景画像へ戻ります。保存すると再起動後も維持します。");

			}

		}

		ImGui::End();
	}
	FinalizeAttackAnimationEditorFrame(FindDebugPlayer());
#endif

	// 作ったUIをDirectX11で描画する。
	ImGui::Render();
	ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void DebugTuningOverlay::Uninit()
{
	// 終了時にImGuiバックエンドとコンテキストを破棄する。
	if (!g_Initialized) return;

#if defined(_DEBUG)
	ShutdownAttackAnimationEditor();
#endif
	ImGui_ImplDX11_Shutdown();
	ImGui_ImplWin32_Shutdown();
	StageObjectEditor::Shutdown();
	ImGui::DestroyContext();
	g_GameOverFont = nullptr;
	g_EnemyHpBarStates.clear();
	g_Initialized = false;
}

void DebugTuningOverlay::SetLegacyGameplayHud(bool legacy)
{
	g_LegacyGameplayHud = legacy;
}

bool DebugTuningOverlay::HandleWindowMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	// ImGuiにマウス/キーボード入力を渡す。処理済みならゲーム側へ回さない。
	if (!g_Initialized) return false;
	return ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam) != 0;
}



bool DebugTuningOverlay::WantsMouseCapture()
{
	// UI上でドラッグ中なら、カメラの左ドラッグ回転を止める。
	if (!g_Initialized) return false;
    // Game updates before ImGui::NewFrame. Test the current OS cursor against
    // the last drawn panel so its first click cannot rotate/attack for one frame.
    POINT cursor{};
    if(GameTuning::IsOverlayVisible() && GetCursorPos(&cursor) && ScreenToClient(Application::GetWindow(),&cursor) &&
       cursor.x>=g_TuningPanelMin.x && cursor.x<g_TuningPanelMax.x &&
       cursor.y>=g_TuningPanelMin.y && cursor.y<g_TuningPanelMax.y)return true;
    return ImGui::GetIO().WantCaptureMouse &&
        (ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow|ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) ||
         ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel));
}

bool DebugTuningOverlay::WantsKeyboardCapture()
{
	// 数値入力中なら、GameTuningのキーボードショートカットを止める。
	if (!g_Initialized) return false;
    // Merely focusing the tuning window must not disable WASD/guard. Text entry
    // and an actively manipulated keyboard widget still own their keys.
    return ImGui::GetIO().WantTextInput || (ImGui::IsAnyItemActive() && ImGui::GetIO().WantCaptureKeyboard);
}

bool DebugTuningOverlay::WantsGamepadCapture()
{
    if(!g_Initialized)return false;
#if defined(_DEBUG)
    if(auto* game=Game::GetInstance();game && game->GetCurrentSceneName()==ANIMATION_EDITOR)return true;
#endif
    return GameTuning::IsOverlayVisible() && g_GamepadUiNavigation;
}





bool DebugTuningOverlay::DrawPlannerSettings(const char* motion,int model,const std::function<void()>& remember,bool bodyAvailable)
{
#if defined(_DEBUG)
    return DrawPlannerValues(motion,model,remember,bodyAvailable);
#else
    return false;
#endif
}
