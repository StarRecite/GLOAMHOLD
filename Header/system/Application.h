#pragma once

#include    <Windows.h>
#include    <array>
#include    <cstddef>
#include    <cstdint>

struct ActionPerformanceStats
{
    const char* Name = "";
    uint64_t FrameCount = 0;
    double TotalFrameSeconds = 0.0;
    double TotalUpdateMs = 0.0;
    double TotalDrawMs = 0.0;
    double TotalWorkMs = 0.0;
    double MaxFrameMs = 0.0;
    double MaxWorkMs = 0.0;
};

//-----------------------------------------------------------------------------
// Applicationクラス
// Win32ウィンドウの作成、メインループ、ウィンドウメッセージ処理を担当する。
// ゲーム内容そのものはGameクラスへ任せ、ここはアプリの外枠だけを管理する。
//-----------------------------------------------------------------------------
class Application
{
public:
    static constexpr size_t ActionPerformanceCategoryCount = 12;
    Application(uint32_t width, uint32_t height);
    ~Application();

    // ウィンドウ作成からゲームループ、終了処理までを実行する。
    int Run();

    // ウィンドウの横幅を返す。Rendererの射影行列やリサイズ処理で使う。
    static uint32_t GetWidth() {
        return m_Width;
    }

    // ウィンドウの縦幅を返す。Rendererの射影行列やリサイズ処理で使う。
    static uint32_t GetHeight() {
        return m_Height;
    }

    // Win32のウィンドウハンドルを返す。ImGui初期化やDirectX初期化で使う。
    static bool IsGameWindowActive();
    static bool ShouldHideGameCursor();
    static void UpdateGameCursor();
    static bool IsGameCursorConfined();
    // Borderless on the current monitor. Restores the exact previous window placement.
    static bool IsFullscreen();
    // Queued so ImGui can request a switch during drawing without resizing live targets.
    static bool SetFullscreen(bool fullscreen);

    static HWND GetWindow() {
        return m_hWnd;
    }

    // 直前フレームの経過時間を秒で返す。
    // 移動や旋回をフレーム数ではなく時間基準にするために使う。
    static float GetDeltaTime() {
        return m_DeltaTime;
    }
	static float GetRawFrameTime() { return m_RawFrameTime; }

    static const std::array<ActionPerformanceStats, ActionPerformanceCategoryCount>& GetActionPerformanceStats();
    static const char* GetCurrentPerformanceActionName();
    static void ResetActionPerformanceStats();

private:
    static HINSTANCE   m_hInst;        // インスタンスハンドル
    static HWND        m_hWnd;         // ウィンドウハンドル
    static uint32_t    m_Width;        // ウィンドウの横幅
    static uint32_t    m_Height;       // ウィンドウの縦幅
    static float       m_DeltaTime;     // 直前フレームの経過時間（秒）
    friend struct ParryRegressionReview;
    friend struct DungeonSurfaceReview;
	static float       m_RawFrameTime;  // 丸めていない実フレーム時間（秒）。計測表示専用。

    static bool InitApp(); // Win32ウィンドウを作成する初期化処理。
    static bool ApplyFullscreen(bool fullscreen);
    static void ApplyPendingWindowChanges();
    static void UninitApp(); // Win32ウィンドウクラスを解除する終了処理。
    static int MainLoop(); // 60FPS目安でGame::Update/Drawを呼ぶメインループ。

    // Win32から届く入力やリサイズなどのメッセージを処理する。
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp);
};
