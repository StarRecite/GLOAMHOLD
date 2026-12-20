#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <thread>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include "Application.h"
#include "DebugTuningOverlay.h"
#include "Game.h"
#include "HunterPlayer.h"
#include "input.h"
#include "GameTuning.h"
#include "development/PerformanceProfiler.h"
#include "development/DebugBridge.h"

namespace
{
    constexpr const char* PerformanceActionNames[Application::ActionPerformanceCategoryCount] = {
        "Idle", "Walk", "Run", "ReverseTurn", "Attack1", "Attack2",
        "Attack3", "Charge", "Dodge", "LockOn", "Hit", "Dead"
    };
    std::array<ActionPerformanceStats, Application::ActionPerformanceCategoryCount> g_ActionPerformance{};
    size_t g_CurrentPerformanceAction = 0;
    bool g_Fullscreen = false;
    bool g_RequestedFullscreen = false;
    bool g_GameCursorConfined = false;
    bool g_WindowInteraction = false;
    bool g_ClosingDialog = false;
    WINDOWPLACEMENT g_WindowedPlacement{sizeof(WINDOWPLACEMENT)};
    LONG_PTR g_WindowedStyle = 0;
    LONG_PTR g_WindowedExStyle = 0;

    void ReleaseGameCursor()
    {
        if (g_GameCursorConfined) ClipCursor(nullptr);
        g_GameCursorConfined = false;
    }

    size_t ClassifyPerformanceAction(const Player& player)
    {
        if (player.IsChargingAttack()) return 7;
        switch (player.GetActionState())
        {
        case PlayerActionState::Attack1Anticipation:
        case PlayerActionState::Attack1Active:
        case PlayerActionState::Attack1Recovery: return 4;
        case PlayerActionState::Attack2Anticipation:
        case PlayerActionState::Attack2Active:
        case PlayerActionState::Attack2Recovery: return 5;
        case PlayerActionState::Attack3Anticipation:
        case PlayerActionState::Attack3Active:
        case PlayerActionState::Attack3Recovery: return 6;
        case PlayerActionState::DodgeRecovery: return 8;
        case PlayerActionState::HitReaction: return 10;
        case PlayerActionState::Dead: return 11;
        default: break;
        }
        if (player.IsReverseTurn()) return 3;
        if (player.IsTargetLocked() && player.GetCurrentSpeed() <= 0.05f) return 9;
        if (player.GetCurrentSpeed() <= 0.05f) return 0;
        return player.IsRunInput() ? 2 : 1;
    }

	const char* PerformanceSceneName(SceneName scene)
	{
		switch (scene)
		{
		case TITLE: return "Title";
		case LOADING: return "Loading";
		case STAGE1: return "Stage";
		case RESULT: return "Result";
		case ANIMATION_EDITOR: return "AnimationWorkshop";
		default: return "Unknown";
		}
	}
}

constexpr const wchar_t* ClassName = L"DarkFantasyActionWindow";
constexpr const wchar_t* WindowName = L"GLOAMHOLD";

HINSTANCE  Application::m_hInst;   // インスタンスハンドル
HWND       Application::m_hWnd;    // ウィンドウハンドル
uint32_t   Application::m_Width;   // ウィンドウの横幅
uint32_t   Application::m_Height;  // ウィンドウの縦幅
float      Application::m_DeltaTime = 1.0f / 60.0f; // 60FPS基準の初期deltaTime
float      Application::m_RawFrameTime = 1.0f / 60.0f;

const std::array<ActionPerformanceStats, Application::ActionPerformanceCategoryCount>& Application::GetActionPerformanceStats()
{
    return g_ActionPerformance;
}

const char* Application::GetCurrentPerformanceActionName()
{
    return PerformanceActionNames[g_CurrentPerformanceAction];
}

void Application::ResetActionPerformanceStats()
{
    for (size_t i = 0; i < g_ActionPerformance.size(); ++i)
    {
        g_ActionPerformance[i] = {};
        g_ActionPerformance[i].Name = PerformanceActionNames[i];
    }
    g_CurrentPerformanceAction = 0;
}

//-----------------------------------------------------------------------------
// コンストラクタ
//-----------------------------------------------------------------------------
Application::Application(uint32_t width, uint32_t height)
{ 
    // 起動時に指定されたサイズを保持し、ウィンドウ作成と射影行列計算に使う。
    m_Height = height;
    m_Width = width;

    timeBeginPeriod(1); //タイマー精度を1ミリ秒に設定
}

//-----------------------------------------------------------------------------
// デストラクタ
//-----------------------------------------------------------------------------
Application::~Application()
{ 
    timeEndPeriod(1); // タイマー精度を元に戻す
}

//-----------------------------------------------------------------------------
// 実行
//-----------------------------------------------------------------------------
int Application::Run()
{
    // Win32ウィンドウを作成できた場合だけゲームループに入る。
    const int exitCode = InitApp() ? MainLoop() : EXIT_FAILURE;
    UninitApp();
    return exitCode;
}

//-----------------------------------------------------------------------------
// 初期化処理
//-----------------------------------------------------------------------------
bool Application::InitApp()
{
    // インスタンスハンドルを取得
    auto hInst = GetModuleHandle(nullptr);
    if (hInst == nullptr)
    {
        return false;
    }

    // ウィンドウの設定。WndProcを登録して、Win32メッセージをApplicationで受け取る。
    // x64 keeps some legacy MBCS code, but ImGui/IME must receive UTF-16.
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hIcon = LoadIcon(hInst, IDI_APPLICATION);
    wc.hCursor = LoadCursor(hInst, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BACKGROUND);
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = ClassName;
    wc.hIconSm = LoadIcon(hInst, IDI_APPLICATION);

    // ウィンドウクラスをOSへ登録する。失敗したら起動を中止する。
    if (!RegisterClassExW(&wc))
    {
        return false;
    }

    // インスタンスハンドル設定
    m_hInst = hInst;

    // クライアント領域が指定サイズになるよう、枠を含めた実ウィンドウサイズを計算する。
    RECT rc = {};
    rc.right = static_cast<LONG>(m_Width);
    rc.bottom = static_cast<LONG>(m_Height);

    // ウィンドウサイズを調整
    auto style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, style, FALSE);

    // 実際のウィンドウを生成する。ここで得たm_hWndをRendererやImGuiが使う。
    m_hWnd = CreateWindowExW(
        0,
        //        WS_EX_TOPMOST,
        ClassName,
        WindowName,
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rc.right - rc.left,
        rc.bottom - rc.top,
        nullptr,
        nullptr,
        m_hInst,
        nullptr);

    if (m_hWnd == nullptr)
    {
        return false;
    }

    // 作成したウィンドウを表示し、入力フォーカスを与える。
    ShowWindow(m_hWnd, SW_SHOWNORMAL);

    // ウィンドウを更新
    UpdateWindow(m_hWnd);

    // ウィンドウにフォーカスを設定
    SetFocus(m_hWnd);

    // 正常終了
    return true;

}

//-----------------------------------------------------------------------------
// 終了処理
//-----------------------------------------------------------------------------
void Application::UninitApp()
{
    ReleaseGameCursor();
    if (m_hWnd && IsWindow(m_hWnd)) DestroyWindow(m_hWnd);
    // 登録したウィンドウクラスを解除する。
    if (m_hInst != nullptr)
    {
        UnregisterClassW(ClassName, m_hInst);
    }

    m_hInst = nullptr;
    m_hWnd = nullptr;
}

//-----------------------------------------------------------------------------
// メインループ
//-----------------------------------------------------------------------------
int Application::MainLoop()
{
    MSG msg = {};

    // Renderer、Input、Sceneなどゲーム側の初期化を行う。
    HRESULT startupResult = E_FAIL;
    try
    {
        startupResult = Game::Init();
    }
    catch (const std::exception& error)
    {
        std::cerr << "[Startup] " << error.what() << '\n';
    }
    if (FAILED(startupResult))
    {
        std::cerr << "[Startup] Game initialization failed (0x"
            << std::hex << static_cast<unsigned long>(startupResult) << std::dec << ")\n";
        if (Game::GetInstance()) Game::Uninit();
        return EXIT_FAILURE;
    }
    Input::RegisterRawGamepad(m_hWnd);
    ResetActionPerformanceStats();
    
    // FPS計測用変数
   int fpsCounter = 0;
   long long oldTick = GetTickCount64(); // 前回計測時の時間
   long long nowTick = oldTick; // 今回計測時の時間

   // FPS固定用変数。QueryPerformanceCounterで高精度に時間を測る。
   LARGE_INTEGER liWork; // workがつく変数は作業用変数
   long long frequency;// どれくらい細かく時間をカウントできるか
   QueryPerformanceFrequency(&liWork);
   frequency = liWork.QuadPart;
   // 時間（単位：カウント）取得
   QueryPerformanceCounter(&liWork);
   long long oldCount = liWork.QuadPart;// 前回計測時の時間
   long long nowCount = oldCount;// 今回計測時の時間

	// 明示的な検証フラグがある時だけ、実フレーム間隔とUpdate/Draw/Present所要時間を記録する。
	// 通常起動ではファイルアクセスも集計処理も行わない。
	const bool performanceLogging=std::filesystem::exists("performance-validation.enabled");
	#if defined(_DEBUG)
	PerformanceProfiler::SetEnabled(true);
	#else
	PerformanceProfiler::SetEnabled(performanceLogging);
	#endif
	PerformanceProfiler::Reset();
	std::ofstream performanceLog;
	if(performanceLogging) performanceLog.open("performance-validation.log",std::ios::trunc);
	double sampleSeconds=0.0, sampleWorkMs=0.0, sampleMaxFrameMs=0.0, sampleMaxWorkMs=0.0;
	int sampleFrames=0, sampleScene=-1;


   // ゲームループ。メッセージ処理がない時だけUpdate/Drawを進める。
   while (1)
   {
       // 新たにメッセージがあれば
       if (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
       {
           // ウィンドウプロシージャにメッセージを送る
           TranslateMessage(&msg);
           DispatchMessageW(&msg);

           // 「WM_QUIT」メッセージを受け取ったらループを抜ける
           if (msg.message == WM_QUIT) {
               break;
           }
       }
        else
       {
           QueryPerformanceCounter(&liWork);// 現在時間を取得
           nowCount = liWork.QuadPart;
           // 1/60秒が経過した時だけゲームを1フレーム進める。
           int frameRate = 60;
#if defined(_DEBUG)
           static const bool polish30 = std::filesystem::exists("attack-polish-review.enabled") &&
               std::filesystem::exists("attack-polish-30fps.enabled");
           static const bool motionPauseReview = std::filesystem::exists("motion-pause-review-20261105.enabled");
           static const bool motionPauseFixed30 = motionPauseReview && std::filesystem::exists("motion-pause-fixed30.enabled");
           static const bool motionPauseFixed60 = motionPauseReview && std::filesystem::exists("motion-pause-fixed60.enabled");
           if (polish30 || motionPauseFixed30) frameRate = 30;
           static const bool twoEnemyRateReview = std::filesystem::exists("feedback-sprint-review.enabled") &&
               std::filesystem::exists("two-enemy-combat-review.enabled");
           if (twoEnemyRateReview && std::filesystem::exists("combat-review-30fps.enabled")) frameRate = 30;
           if (twoEnemyRateReview && std::filesystem::exists("combat-review-120fps.enabled")) frameRate = 120;
#endif
           if (nowCount >= oldCount + frequency / frameRate) {

               // 実際に経過した秒数を保存する。
               // ウィンドウ操作などで一瞬止まった時に値が大きくなりすぎないよう上限を付ける。
               const double elapsedSec =
                   static_cast<double>(nowCount - oldCount) / static_cast<double>(frequency);
			   m_RawFrameTime = static_cast<float>(elapsedSec);
               m_DeltaTime = static_cast<float>((std::min)(elapsedSec, 0.1));
               // Deterministic pose/input review only, never enabled in ordinary play.
               static const bool hunterMotionReview = std::filesystem::exists("hunter-motion-validation.enabled");
               if (hunterMotionReview) m_DeltaTime = 1.0f / 60.0f;
#if defined(CODEX_RELEASE_COMBAT_QA)
               // Dedicated live-AI recorder; do not enable the legacy hunter scenario.
               static const bool liveAIReview = std::filesystem::exists("live-ai-validation.enabled");
               if (liveAIReview) m_DeltaTime = 1.0f / 60.0f;
               static const bool cameraFixed60 = std::filesystem::exists("camera-motion-review-20261031.enabled") && std::filesystem::exists("camera-motion-fixed60.enabled");
               if(cameraFixed60)m_DeltaTime=1.0f/60.0f;
#endif
#if defined(_DEBUG)
               static const bool playerFillReview = std::filesystem::exists("player-fill-review.enabled");
               if (playerFillReview) m_DeltaTime = 1.0f / 60.0f;
               static const bool movementTurningReview = std::filesystem::exists("movement-turning-review.enabled");
               if (movementTurningReview) m_DeltaTime = 1.0f / 60.0f;
               static const bool feedbackSprintReview = std::filesystem::exists("feedback-sprint-review.enabled");
               if (feedbackSprintReview) m_DeltaTime = 1.0f / (twoEnemyRateReview ? static_cast<float>(frameRate) : 60.0f);
               static const bool attack12Review = std::filesystem::exists("attack12-review-20261101.enabled");
               if (attack12Review) m_DeltaTime = 1.0f / 60.0f;
               if (frameRate == 30 && motionPauseReview) m_DeltaTime = 1.0f / 30.0f;
               else if (motionPauseReview && motionPauseFixed60) m_DeltaTime = 1.0f / 60.0f;
#endif

			   LARGE_INTEGER workBegin{}, updateEnd{}, drawEnd{}; QueryPerformanceCounter(&workBegin);
               PerformanceProfiler::BeginFrame();

               ApplyPendingWindowChanges();
               // 入力、シーン、オブジェクト、カメラ、ライトなどを更新する。
               Game::Update();
               UpdateGameCursor();
			   QueryPerformanceCounter(&updateEnd);

               // 3Dとデバッグツールを描画する。
               Game::Draw();
			   QueryPerformanceCounter(&drawEnd);
			   PerformanceProfiler::EndFrame();

			   const double updateMs=static_cast<double>(updateEnd.QuadPart-workBegin.QuadPart)*1000.0/static_cast<double>(frequency);
			   const double drawMs=static_cast<double>(drawEnd.QuadPart-updateEnd.QuadPart)*1000.0/static_cast<double>(frequency);
			   const double workMs=updateMs+drawMs;
			   if(Game::GetInstance()->GetCurrentSceneName()==STAGE1) {
				   if(Player* player=Game::GetInstance()->GetFirstObject<Player>()) {
					   g_CurrentPerformanceAction=ClassifyPerformanceAction(*player);
					   ActionPerformanceStats& stats=g_ActionPerformance[g_CurrentPerformanceAction];
					   stats.Name=PerformanceActionNames[g_CurrentPerformanceAction]; ++stats.FrameCount;
					   stats.TotalFrameSeconds+=elapsedSec; stats.TotalUpdateMs+=updateMs; stats.TotalDrawMs+=drawMs; stats.TotalWorkMs+=workMs;
					   stats.MaxFrameMs=(std::max)(stats.MaxFrameMs,elapsedSec*1000.0); stats.MaxWorkMs=(std::max)(stats.MaxWorkMs,workMs);
				   }
			   }
			   #if defined(_DEBUG)
			   const auto currentScene = Game::GetInstance()->GetCurrentSceneName();
			   CombatTuning::DebugBridge::Instance().CapturePerformanceOnGameThread(
				   static_cast<int>(currentScene), PerformanceSceneName(currentScene),
				   currentScene == STAGE1 ? GetCurrentPerformanceActionName() : "None",
				   frameRate, elapsedSec * 1000.0, updateMs, drawMs);
			   #endif

			   if(performanceLogging) {
				   const double frameMs=elapsedSec*1000.0;
				   const int scene=static_cast<int>(Game::GetInstance()->GetCurrentSceneName());
				   if(sampleScene<0) sampleScene=scene;
				   if(scene!=sampleScene) { sampleSeconds=sampleWorkMs=sampleMaxFrameMs=sampleMaxWorkMs=0.0; sampleFrames=0; sampleScene=scene; }
				   sampleSeconds+=elapsedSec; sampleWorkMs+=workMs; sampleMaxFrameMs=(std::max)(sampleMaxFrameMs,frameMs); sampleMaxWorkMs=(std::max)(sampleMaxWorkMs,workMs); ++sampleFrames;
				   if(sampleSeconds>=1.0) {
					   performanceLog<<std::fixed<<std::setprecision(2)<<"scene="<<sampleScene<<" action="<<GetCurrentPerformanceActionName()<<" avgFps="<<(sampleFrames/sampleSeconds)
						   <<" avgFrameMs="<<(sampleSeconds*1000.0/sampleFrames)<<" minFps="<<(1000.0/sampleMaxFrameMs)
						   <<" updateMs="<<updateMs<<" drawMs="<<drawMs
						   <<" avgWorkMs="<<(sampleWorkMs/sampleFrames)<<" maxWorkMs="<<sampleMaxWorkMs<<'\n'<<std::flush;
					   sampleSeconds=sampleWorkMs=sampleMaxFrameMs=sampleMaxWorkMs=0.0; sampleFrames=0;
				   }
			   }

               fpsCounter++; // ゲーム処理を実行したら＋１する
               oldCount = nowCount;
           }
        }
    }

   if(performanceLogging) {
       performanceLog<<"ACTION_SUMMARY\n";
       for(const ActionPerformanceStats& stats:g_ActionPerformance) {
           if(stats.FrameCount==0) continue;
           performanceLog<<std::fixed<<std::setprecision(2)<<"action="<<stats.Name<<" frames="<<stats.FrameCount
               <<" avgFps="<<(stats.FrameCount/stats.TotalFrameSeconds)<<" avgFrameMs="<<(stats.TotalFrameSeconds*1000.0/stats.FrameCount)
               <<" minFps="<<(1000.0/stats.MaxFrameMs)<<" avgUpdateMs="<<(stats.TotalUpdateMs/stats.FrameCount)
               <<" avgDrawMs="<<(stats.TotalDrawMs/stats.FrameCount)<<" avgWorkMs="<<(stats.TotalWorkMs/stats.FrameCount)
               <<" maxWorkMs="<<stats.MaxWorkMs<<'\n';
       }
	   static constexpr const char* sectionNames[] = { "Input", "DebugTools", "Scene", "Player", "Collision", "PlayerAnimation", "AnimationPose", "Skinning", "VertexUpload", "Enemy", "EnemyAnimation", "Torch", "OtherUpdate", "Camera", "Shadow", "Render", "Bloom", "Present" };
	   performanceLog<<"COMPONENT_SUMMARY\n";
	   const auto& componentStats=PerformanceProfiler::GetStats();
	   for(size_t i=0;i<componentStats.size();++i) {
		   const auto& stats=componentStats[i]; if(stats.Frames==0) continue;
		   performanceLog<<std::fixed<<std::setprecision(3)<<"component="<<sectionNames[i]
			   <<" avgMs="<<(stats.TotalMs/stats.Frames)<<" maxMs="<<stats.MaxMs<<'\n';
	   }
   }

   // ループ終了後、ゲーム側のリソースを解放する。
   Game::Uninit();
   return static_cast<int>(msg.wParam);
}

//-----------------------------------------------------------------------------
// ウィンドウプロシージャ
//-----------------------------------------------------------------------------
bool Application::IsGameWindowActive()
{
    return m_hWnd && GetForegroundWindow() == m_hWnd && !IsIconic(m_hWnd);
}

bool Application::ShouldHideGameCursor()
{
    const auto* game = Game::GetInstance();
    const auto* stage = game ? dynamic_cast<const Stage1Scene*>(game->GetCurrentScene()) : nullptr;
    return IsGameWindowActive() && stage && stage->GetGameState() == StageGameState::Playing &&
        !game->IsWorldPaused() && !game->GetTransition().Active() && !GameTuning::IsOverlayVisible() &&
        !DebugTuningOverlay::WantsMouseCapture() && !DebugTuningOverlay::WantsKeyboardCapture() &&
        !g_WindowInteraction && !g_ClosingDialog;
}

void Application::UpdateGameCursor()
{
    if (ShouldHideGameCursor())
    {
        RECT client{};
        if (GetClientRect(m_hWnd, &client) && client.right > 0 && client.bottom > 0)
        {
            POINT corners[2]{{client.left, client.top}, {client.right, client.bottom}};
            MapWindowPoints(m_hWnd, nullptr, corners, 2);
            const RECT screenClient{corners[0].x, corners[0].y, corners[1].x, corners[1].y};
            if (ClipCursor(&screenClient))
            {
                g_GameCursorConfined = true;
                // Input consumes movement before this call. Recenter afterwards so
                // camera rotation can continue at the edge without a synthetic delta.
                SetCursorPos((screenClient.left + screenClient.right) / 2,
                    (screenClient.top + screenClient.bottom) / 2);
                Input::ResetMousePosition();
                SetCursor(nullptr);
                return;
            }
        }
    }
    ReleaseGameCursor();
    if (!IsGameWindowActive()) return;
    POINT point{}; GetCursorPos(&point);
    const bool overGameWindow = WindowFromPoint(point) == m_hWnd;
    ScreenToClient(m_hWnd, &point);
    RECT client{}; GetClientRect(m_hWnd, &client);
    if (overGameWindow && PtInRect(&client, point)) {
        SetCursor(ShouldHideGameCursor() ? nullptr : LoadCursor(nullptr, IDC_ARROW));
    } else if (GetCapture() == m_hWnd) {
        // During a drag Windows can keep delivering mouse events to our window
        // outside the client area. Restore the cursor there as well.
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
}

bool Application::IsGameCursorConfined() { return g_GameCursorConfined; }
bool Application::IsFullscreen() { return g_Fullscreen; }

bool Application::SetFullscreen(bool fullscreen)
{
    if (!m_hWnd) return false;
    g_RequestedFullscreen = fullscreen;
    return true;
}

void Application::ApplyPendingWindowChanges()
{
    if (g_RequestedFullscreen != g_Fullscreen && !ApplyFullscreen(g_RequestedFullscreen))
        g_RequestedFullscreen = g_Fullscreen;
}

bool Application::ApplyFullscreen(bool fullscreen)
{
    if (!m_hWnd) return false;
    if (fullscreen == g_Fullscreen) return true;
    ReleaseGameCursor();
    Input::ResetMousePosition();
    if (fullscreen)
    {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfo(MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTONEAREST), &monitor) ||
            !GetWindowPlacement(m_hWnd, &g_WindowedPlacement)) return false;
        g_WindowedStyle = GetWindowLongPtr(m_hWnd, GWL_STYLE);
        g_WindowedExStyle = GetWindowLongPtr(m_hWnd, GWL_EXSTYLE);
        SetWindowLongPtr(m_hWnd, GWL_STYLE,
            (g_WindowedStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        SetWindowLongPtr(m_hWnd, GWL_EXSTYLE,
            g_WindowedExStyle & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME));
        const RECT& bounds = monitor.rcMonitor;
        if (!SetWindowPos(m_hWnd, HWND_TOP, bounds.left, bounds.top,
            bounds.right - bounds.left, bounds.bottom - bounds.top,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER))
        {
            SetWindowLongPtr(m_hWnd, GWL_STYLE, g_WindowedStyle);
            SetWindowLongPtr(m_hWnd, GWL_EXSTYLE, g_WindowedExStyle);
            SetWindowPlacement(m_hWnd, &g_WindowedPlacement);
            return false;
        }
    }
    else
    {
        SetWindowLongPtr(m_hWnd, GWL_STYLE, g_WindowedStyle);
        SetWindowLongPtr(m_hWnd, GWL_EXSTYLE, g_WindowedExStyle);
        SetWindowPlacement(m_hWnd, &g_WindowedPlacement);
        if (!SetWindowPos(m_hWnd, nullptr, 0, 0, 0, 0,
            SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER)) return false;
    }
    g_Fullscreen = fullscreen;
    Input::ResetMousePosition();
    UpdateGameCursor();
    return true;
}

LRESULT CALLBACK Application::WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (uMsg == WM_INPUT)
    {
        Input::RecordRawGamepad(reinterpret_cast<HRAWINPUT>(lParam));
        return DefWindowProcW(hWnd, uMsg, wParam, lParam);
    }
    if (uMsg == WM_INPUT_DEVICE_CHANGE)
    {
        if (wParam == GIDC_REMOVAL) Input::RemoveRawGamepad(reinterpret_cast<HANDLE>(lParam));
        return 0;
    }
    // Consume display shortcuts before ImGui and DXGI. Holding a key must not
    // repeatedly toggle; Alt+Enter belongs to our borderless implementation.
    const bool fullscreenKey = uMsg == WM_KEYDOWN && wParam == VK_F11;
    const bool fullscreenAltEnter = uMsg == WM_SYSKEYDOWN && wParam == VK_RETURN &&
        (lParam & (1LL << 29)) != 0;
    if (fullscreenKey || fullscreenAltEnter)
    {
        if ((lParam & (1LL << 30)) == 0) SetFullscreen(!g_RequestedFullscreen);
        return 0;
    }
    if (uMsg == WM_SYSCHAR && wParam == VK_RETURN) return 0;

    if (uMsg == WM_ENTERSIZEMOVE || uMsg == WM_ENTERMENULOOP)
    {
        g_WindowInteraction = true;
        ReleaseGameCursor();
        Input::ResetMousePosition();
    }
    if (uMsg == WM_EXITSIZEMOVE || uMsg == WM_EXITMENULOOP)
    {
        g_WindowInteraction = false;
        Input::ResetMousePosition();
        UpdateGameCursor();
    }
    // Own only our client cursor. Non-client/other windows keep their normal cursor.
    if (uMsg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
        POINT point{}; GetCursorPos(&point); ScreenToClient(hWnd, &point);
        RECT client{}; GetClientRect(hWnd, &client);
        SetCursor(ShouldHideGameCursor() && PtInRect(&client, point) ? nullptr : LoadCursor(nullptr, IDC_ARROW));
        return TRUE;
    }
    if (uMsg == WM_ACTIVATE || uMsg == WM_KILLFOCUS || uMsg == WM_DESTROY) {
        Input::ResetAfterFocusChange();
        if (uMsg != WM_ACTIVATE || LOWORD(wParam) == WA_INACTIVE)
        {
            ReleaseGameCursor();
            if (GetCapture() == hWnd) ReleaseCapture();
        }
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
    if (uMsg==WM_KEYDOWN || uMsg==WM_SYSKEYDOWN)
        Input::RecordKeyEvent(static_cast<int>(wParam),true,(lParam & (1LL<<30))!=0);
    if (uMsg==WM_KEYUP || uMsg==WM_SYSKEYUP)
        Input::RecordKeyEvent(static_cast<int>(wParam),false);
    if (uMsg==WM_LBUTTONDOWN || uMsg==WM_LBUTTONUP)
        Input::RecordKeyEvent(VK_LBUTTON,uMsg==WM_LBUTTONDOWN);
    if (uMsg==WM_RBUTTONDOWN || uMsg==WM_RBUTTONUP)
        Input::RecordKeyEvent(VK_RBUTTON,uMsg==WM_RBUTTONDOWN);
    // ImGuiの数値入力やボタン操作を先に処理する。
    // ここで処理済みなら、ゲーム側のESC/F11/カメラ入力へ流さない。
    const bool imguiHandled = DebugTuningOverlay::HandleWindowMessage(hWnd, uMsg, wParam, lParam);
    if (imguiHandled && uMsg != WM_MOUSEWHEEL)
    {
        return true;
    }

    switch (uMsg)
    {
    case WM_DESTROY:// ウィンドウ破棄のメッセージ
        PostQuitMessage(0);// 「WM_QUIT」メッセージを送る　→　アプリ終了
        break;

    case WM_CLOSE:  // 「x」ボタンが押されたら
    {
        // 誤って閉じないよう、終了前に確認ダイアログを出す。
		g_ClosingDialog = true;
		ReleaseGameCursor();
		SetCursor(LoadCursor(nullptr, IDC_ARROW));
		const int res = MessageBoxW(
			hWnd,
			L"ゲームを終了しますか？",
			L"終了確認",
			MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
        g_ClosingDialog = false;
        if (res == IDOK) {
            DestroyWindow(hWnd);  // 「WM_DESTROY」メッセージを送る
        }
        else { Input::ResetAfterFocusChange(); UpdateGameCursor(); }
    }
    break;

    case WM_KEYDOWN: //キー入力があったメッセージ
        // EscはScene側でTitle復帰に使う。ここからWM_CLOSEへ直結させない。
        // 右上の×やAlt+F4は従来どおりWM_CLOSEを通るため、通常終了機能は維持される。
        break;

    case WM_ACTIVATE:
        // 標準挙動を実行
        return DefWindowProcW(hWnd, uMsg, wParam, lParam);

    case WM_SIZE: //ウィンドウサイズに変更があったメッセージ

        if (wParam != SIZE_MINIMIZED && LOWORD(lParam) > 0 && HIWORD(lParam) > 0)
        {
            // ウィンドウサイズ変更時にDirectXの描画先も同じサイズへリサイズする。
            int width = LOWORD(lParam); //横幅
            int height = HIWORD(lParam); //縦幅
            if (SUCCEEDED(Renderer::ResizeWindow(width, height)))
            {
                m_Width = static_cast<uint32_t>(width);
                m_Height = static_cast<uint32_t>(height);
            }
            Input::ResetMousePosition();
            UpdateGameCursor();
        }
        else ReleaseGameCursor();
        break;

    case WM_MOVE:
        UpdateGameCursor();
        break;

    case WM_MOUSEWHEEL:
        // マウスホイールはGetKeyboardStateでは取れないため、Win32メッセージからInputへ渡す。
        // デバッグツールがマウスを使っている時は、数値入力のスクロールが回避に化けないようにする。
        if (!GameTuning::IsOverlayVisible() && !DebugTuningOverlay::WantsMouseCapture() && IsGameWindowActive())
        {
            Input::AddMouseWheelDelta(GET_WHEEL_DELTA_WPARAM(wParam));
        }
        break;

    default:
        // 受け取ったメッセージに対してデフォルトの処理を実行
        return DefWindowProcW(hWnd, uMsg, wParam, lParam);
        break;
    }

    return 0;
}



