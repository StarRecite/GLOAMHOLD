#include "development/GameVersionComparison.h"

#if !defined(_DEBUG)
// The comparison launcher is a developer ImGui tool, including its command-line entry.
namespace GameVersionComparison
{
    bool TryRunPanel(int&) { return false; }
    void DrawEntry(const char*) {}
}
#else
#include "development/VersionComparisonProcess.h"
#include "imgui/imgui.h"
#include "imgui/imgui_impl_dx11.h"
#include "imgui/imgui_impl_win32.h"
#include <d3d11.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <cstdlib>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "shell32.lib")
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace GameVersionComparison
{
    namespace
    {
        constexpr wchar_t PanelClass[] = L"GloamholdVersionComparison";
        UINT resizeWidth = 0, resizeHeight = 0;
        bool closeRequested = false;
        std::string entryMessage;

        std::filesystem::path FromUtf8(const char* text)
        {
            const std::string value = text ? text : "";
            return std::filesystem::path(std::u8string(value.begin(), value.end()));
        }

        std::filesystem::path HistoricalExecutable(const char* tuningFilePath)
        {
            const auto project = FromUtf8(tuningFilePath).parent_path().parent_path().parent_path();
#if defined(_DEBUG)
            return project / ".codex_work/version-comparison/2026-10-10/Debug/Syusyokusakuhinn.exe";
#else
            return project / ".codex_work/version-comparison/2026-10-10/Release/Syusyokusakuhinn.exe";
#endif
        }

        LRESULT CALLBACK PanelWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
        {
            if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam)) return TRUE;
            if (message == WM_SIZE && wParam != SIZE_MINIMIZED)
            {
                resizeWidth = LOWORD(lParam);
                resizeHeight = HIWORD(lParam);
                return 0;
            }
            if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
            if (message == WM_CLOSE) { closeRequested = true; return 0; }
            if (message == WM_SYSCOMMAND && (wParam & 0xfff0) == SC_KEYMENU) return 0;
            return DefWindowProcW(window, message, wParam, lParam);
        }

        int RunPanel(const std::filesystem::path& historical, const std::filesystem::path& latest,
                     DWORD parentPid, bool startHistorical)
        {
            Session session(historical, latest);
            closeRequested = false;
            if (parentPid && !session.AdoptLatest(parentPid)) return 2;

            WNDCLASSW windowClass{};
            windowClass.lpfnWndProc = PanelWndProc;
            windowClass.hInstance = GetModuleHandleW(nullptr);
            windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
            windowClass.lpszClassName = PanelClass;
            if (!RegisterClassW(&windowClass)) return 3;
            RECT bounds{ 0, 0, 480, 270 };
            AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, FALSE);
            HWND window = CreateWindowExW(WS_EX_TOPMOST, PanelClass, L"GLOAMHOLD / 10月10日・最新版の比較",
                WS_OVERLAPPEDWINDOW, 30, 30, bounds.right - bounds.left, bounds.bottom - bounds.top,
                nullptr, nullptr, windowClass.hInstance, nullptr);
            if (!window) { UnregisterClassW(PanelClass, windowClass.hInstance); return 3; }

            using Microsoft::WRL::ComPtr;
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> context;
            ComPtr<IDXGISwapChain> swapChain;
            ComPtr<ID3D11RenderTargetView> renderTarget;
            DXGI_SWAP_CHAIN_DESC swap{};
            swap.BufferCount = 2;
            swap.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            swap.OutputWindow = window;
            swap.SampleDesc.Count = 1;
            swap.Windowed = TRUE;
            swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            D3D_FEATURE_LEVEL level{};
            const auto createDevice = [&](D3D_DRIVER_TYPE driver) {
                return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                    &swap, swapChain.ReleaseAndGetAddressOf(), device.ReleaseAndGetAddressOf(),
                    &level, context.ReleaseAndGetAddressOf());
            };
            if (FAILED(createDevice(D3D_DRIVER_TYPE_HARDWARE)) && FAILED(createDevice(D3D_DRIVER_TYPE_WARP)))
            {
                DestroyWindow(window);
                UnregisterClassW(PanelClass, windowClass.hInstance);
                return 4;
            }
            const auto createTarget = [&]() {
                ComPtr<ID3D11Texture2D> buffer;
                return SUCCEEDED(swapChain->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()))) &&
                    SUCCEEDED(device->CreateRenderTargetView(buffer.Get(), nullptr, renderTarget.ReleaseAndGetAddressOf()));
            };
            if (!createTarget()) { DestroyWindow(window); UnregisterClassW(PanelClass, windowClass.hInstance); return 4; }

            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            std::error_code fontError;
            if (std::filesystem::exists(L"C:\\Windows\\Fonts\\meiryo.ttc", fontError))
                io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\meiryo.ttc", 18.0f, nullptr, io.Fonts->GetGlyphRangesJapanese());
            ImGui::StyleColorsDark();
            ImGui_ImplWin32_Init(window);
            ImGui_ImplDX11_Init(device.Get(), context.Get());
            ShowWindow(window, SW_SHOWNORMAL);
            UpdateWindow(window);
            if (startHistorical) session.Request(Version::Historical);
            else if (!parentPid) session.Request(Version::Latest);

            bool running = true, topmost = true;
            int exitCode = 0;
            while (running)
            {
                MSG message{};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                    if (message.message == WM_QUIT) running = false;
                }
                if (!running) break;
                session.Update();
                // Complete a queued handover before closing the controller, so a
                // close click cannot strand the user after the old game exited.
                if (closeRequested && !session.IsSwitching()) break;
                if (IsIconic(window)) { MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT); continue; }
                if (resizeWidth && resizeHeight)
                {
                    context->OMSetRenderTargets(0, nullptr, nullptr);
                    renderTarget.Reset();
                    const auto result = swapChain->ResizeBuffers(0, resizeWidth, resizeHeight, DXGI_FORMAT_UNKNOWN, 0);
                    resizeWidth = resizeHeight = 0;
                    if (FAILED(result) || !createTarget()) { exitCode = 4; break; }
                }
                ImGui_ImplDX11_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(io.DisplaySize);
                ImGui::Begin("版の比較", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                ImGui::TextUnformatted("ゲーム全体の比較");
                const auto current = session.Current();
                ImGui::Text("現在：%s", !current ? "ゲーム停止中" : *current == Version::Historical ? "10月10日版" : "最新版");
                ImGui::Separator();
                ImGui::BeginDisabled(session.IsSwitching());
                if (ImGui::RadioButton("10月10日版", current == Version::Historical)) session.Request(Version::Historical);
                ImGui::SameLine(230);
                if (ImGui::RadioButton("最新版", current == Version::Latest)) session.Request(Version::Latest);
                if (ImGui::Button("選択中の版をタイトルからやり直す") && current) session.Request(*current, true);
                ImGui::EndDisabled();
                ImGui::TextWrapped("切替時はタイトルから再起動します。未保存の調整値は、ゲームのF1画面で保存してから切り替えてください。");
                ImGui::TextWrapped("10月10日版は当日の保存済みEXE・設定・配置を使用します。");
                if (!session.Message().empty()) ImGui::TextWrapped("%s", session.Message().c_str());
                if (ImGui::Checkbox("比較パネルを手前に表示", &topmost))
                    SetWindowPos(window, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                ImGui::TextUnformatted("このパネルを閉じても、起動中のゲームは続きます。");
                ImGui::End();
                ImGui::Render();
                ID3D11RenderTargetView* target = renderTarget.Get();
                context->OMSetRenderTargets(1, &target, nullptr);
                const float clear[] = { 0.08f, 0.08f, 0.09f, 1.0f };
                context->ClearRenderTargetView(target, clear);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                if (FAILED(swapChain->Present(1, 0))) { exitCode = 4; break; }
            }
            ImGui_ImplDX11_Shutdown();
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
            if (IsWindow(window)) DestroyWindow(window);
            UnregisterClassW(PanelClass, windowClass.hInstance);
            return exitCode;
        }

        void OpenPanel(const std::filesystem::path& historical, bool startHistorical)
        {
            if (HWND existing = FindWindowW(PanelClass, nullptr))
            {
                ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
                entryMessage = "比較パネルは開いています。そこで版を選択してください。";
                return;
            }
            const auto latest = ExecutablePath();
            std::wstring arguments = L"--version-comparison-panel --historical-exe " + QuoteArgument(historical.wstring()) +
                L" --latest-exe " + QuoteArgument(latest.wstring()) + L" --parent-pid " + std::to_wstring(GetCurrentProcessId());
            if (startHistorical) arguments += L" --start-historical";
            PROCESS_INFORMATION process{};
            if (!StartProcess(latest, arguments, process))
            {
                entryMessage = "比較パネルを開けませんでした（Windowsエラー " + std::to_string(GetLastError()) + "）。";
                return;
            }
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            entryMessage = "比較パネルを開きました。";
        }
    }

    bool TryRunPanel(int& exitCode)
    {
        int count = 0;
        wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!arguments) return false;
        bool panel = false, startHistorical = false;
        DWORD parent = 0;
        std::filesystem::path historical, latest;
        for (int i = 1; i < count; ++i)
        {
            const std::wstring argument = arguments[i];
            if (argument == L"--version-comparison-panel") panel = true;
            else if (argument == L"--start-historical") startHistorical = true;
            else if (argument == L"--historical-exe" && i + 1 < count) historical = arguments[++i];
            else if (argument == L"--latest-exe" && i + 1 < count) latest = arguments[++i];
            else if (argument == L"--parent-pid" && i + 1 < count) parent = wcstoul(arguments[++i], nullptr, 10);
        }
        LocalFree(arguments);
        if (!panel) return false;
        std::error_code error;
        if (!std::filesystem::is_regular_file(historical, error) || !std::filesystem::is_regular_file(latest, error))
        {
            MessageBoxW(nullptr, L"比較する版の実行ファイルが見つかりません。比較用データを準備してください。", L"バージョン比較", MB_OK | MB_ICONERROR);
            exitCode = 1;
            return true;
        }
        exitCode = RunPanel(historical, latest, parent, startHistorical);
        return true;
    }

    void DrawEntry(const char* tuningFilePathUtf8)
    {
        if (!ImGui::CollapsingHeader("10月10日版 / 最新版の比較", ImGuiTreeNodeFlags_DefaultOpen)) return;
        const auto historical = HistoricalExecutable(tuningFilePathUtf8);
        std::error_code error;
        const bool prepared = std::filesystem::is_regular_file(historical, error);
        ImGui::TextUnformatted("現在のゲーム：最新版");
        ImGui::TextWrapped("ゲーム全体を比較します。切り替えるとタイトルから再起動します。");
        ImGui::BeginDisabled(!prepared);
        if (ImGui::Button("10月10日版に切り替える")) OpenPanel(historical, true);
        ImGui::SameLine();
        if (ImGui::Button("比較パネルを開く")) OpenPanel(historical, false);
        ImGui::EndDisabled();
        if (!prepared) ImGui::TextWrapped("比較用データ未準備：Tools/Build/Prepare-VersionComparison.ps1 を実行してください。");
        if (!entryMessage.empty()) ImGui::TextWrapped("%s", entryMessage.c_str());
    }
}
#endif
