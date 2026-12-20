#pragma once

#include <d3d11.h>
#include <functional>

// ImGuiで作る実行中調整パネル。
// 新しい調整項目を増やす時は、DebugTuningOverlay.cppにDrawXxxSectionを追加する。
// 状態表示だけの小さなツールを増やす時はRuntimeDebugToolRegistryへ登録する。
// ゲーム処理側がImGuiを直接知らないようにし、UI依存をここへ閉じ込める。
class DebugTuningOverlay
{
public:
	// ImGui本体とDirectX11/Win32バックエンドを初期化する。
	static bool Init(ID3D11Device* device, ID3D11DeviceContext* context);

	// 1フレーム分のデバッグUIを描画する。
	static void Draw();
    // Shared planner controls. The workshop supplies its existing undo transaction.
    static bool DrawPlannerSettings(const char* motion,int model,const std::function<void()>& remember,bool bodyAvailable=true);

	// 同じゲーム画面で戦闘HUDの新旧を比較する。
	static void SetLegacyGameplayHud(bool legacy);

	// ImGui関連リソースを解放する。
	static void Uninit();

	// Win32メッセージをImGuiへ先に渡す。
	// 数値入力欄やボタンが、ゲーム側の入力処理とぶつからないようにするため。
	static bool HandleWindowMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

	// ImGuiがマウスを使っているかどうか。カメラ回転を止める判定に使う。
	static bool WantsMouseCapture();

	// ImGuiがキーボードを使っているかどうか。ショートカット調整を止める判定に使う。
	static bool WantsKeyboardCapture();
    static bool WantsGamepadCapture();
};

