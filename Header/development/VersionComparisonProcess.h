#pragma once
#include <Windows.h>
#include <array>
#include <filesystem>
#include <optional>
#include <string>

namespace GameVersionComparison
{
    enum class Version { Historical, Latest };

    inline std::filesystem::path ExecutablePath()
    {
        std::array<wchar_t, 32768> buffer{};
        const DWORD count = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        return count && count < buffer.size() ? std::filesystem::path(buffer.data()) : std::filesystem::path{};
    }

    // CreateProcess receives an explicit executable; arguments never go through a shell.
    inline std::wstring QuoteArgument(const std::wstring& value)
    {
        std::wstring result = L"\"";
        size_t slashes = 0;
        for (wchar_t c : value)
        {
            if (c == L'\\') { ++slashes; continue; }
            result.append(c == L'\"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            result += c;
        }
        result.append(slashes * 2, L'\\');
        return result + L'\"';
    }

    inline bool StartProcess(const std::filesystem::path& exe, const std::wstring& arguments,
                             PROCESS_INFORMATION& process)
    {
        std::wstring command = QuoteArgument(exe.wstring());
        if (!arguments.empty()) command += L" " + arguments;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_SHOWNORMAL;
        const auto workingDirectory = exe.parent_path().wstring();
        return CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                              nullptr, workingDirectory.c_str(), &startup, &process) != FALSE;
    }

    class Session
    {
    public:
        Session(std::filesystem::path historical, std::filesystem::path latest,
                std::wstring childArguments = {})
            : m_Historical(std::move(historical)), m_Latest(std::move(latest)),
              m_ChildArguments(std::move(childArguments)) {}
        ~Session() { ReleaseHandle(); }
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        bool AdoptLatest(DWORD pid)
        {
            if (!pid || pid == GetCurrentProcessId()) return Fail("現在のゲームを確認できません。");
            HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!handle) return Fail("現在のゲームに接続できません。");
            std::array<wchar_t, 32768> path{};
            DWORD size = static_cast<DWORD>(path.size());
            const bool matches = QueryFullProcessImageNameW(handle, 0, path.data(), &size) &&
                _wcsicmp(std::filesystem::path(path.data()).lexically_normal().c_str(),
                         m_Latest.lexically_normal().c_str()) == 0;
            if (!matches) { CloseHandle(handle); return Fail("指定したプロセスは最新版のゲームではありません。"); }
            ReleaseHandle();
            m_Process = handle;
            m_ProcessId = pid;
            m_Current = Version::Latest;
            return true;
        }

        bool IsRunning() const { return m_Process && WaitForSingleObject(m_Process, 0) == WAIT_TIMEOUT; }
        bool IsSwitching() const { return m_Pending.has_value(); }
        std::optional<Version> Current() const { return IsRunning() ? m_Current : std::nullopt; }
        DWORD ProcessId() const { return m_ProcessId; }
        const std::string& Message() const { return m_Message; }

        bool Request(Version version, bool restart = false)
        {
            if (m_Pending) return false;
            const auto& executable = Path(version);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(executable, ec))
                return Fail("選択した版の実行ファイルが見つかりません。比較用データを準備してください。");
            if (IsRunning())
            {
                if (!restart && m_Current == version) return true;
                WindowSearch search{ m_ProcessId };
                EnumWindows(FindGameWindow, reinterpret_cast<LPARAM>(&search));
                if (!search.Thread) return Fail("ゲームの起動完了を待ってから、もう一度選択してください。");
                // Both game versions handle WM_QUIT with their normal Game::Uninit path.
                // Never terminate a process or use the game's confirmation-dialog path.
                if (!PostThreadMessageW(search.Thread, WM_QUIT, 0, 0))
                    return Fail("ゲームを終了できませんでした。現在の版を維持します。");
                m_Message = "切替中：現在のゲームの終了を待っています…";
            }
            m_Pending = version;
            Update();
            return true;
        }

        void Update()
        {
            if (!m_Pending || IsRunning()) return;
            const auto version = *m_Pending;
            m_Pending.reset();
            ReleaseHandle();
            PROCESS_INFORMATION process{};
            if (!StartProcess(Path(version), m_ChildArguments, process))
            {
                const auto error = GetLastError();
                Fail("ゲームを起動できませんでした（Windowsエラー " + std::to_string(error) + "）。");
                return;
            }
            CloseHandle(process.hThread);
            m_Process = process.hProcess;
            m_ProcessId = process.dwProcessId;
            m_Current = version;
            m_Message = version == Version::Historical ? "10月10日版を起動しました。" : "最新版を起動しました。";
        }

    private:
        struct WindowSearch { DWORD Process; DWORD Thread = 0; };
        static BOOL CALLBACK FindGameWindow(HWND window, LPARAM data)
        {
            auto& search = *reinterpret_cast<WindowSearch*>(data);
            DWORD processId = 0;
            const DWORD thread = GetWindowThreadProcessId(window, &processId);
            if (processId != search.Process || !IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
            wchar_t name[128]{};
            GetClassNameW(window, name, 128);
            if (_wcsicmp(name, L"ConsoleWindowClass") == 0 || _wcsicmp(name, L"GloamholdVersionComparison") == 0) return TRUE;
            search.Thread = thread;
            return FALSE;
        }
        const std::filesystem::path& Path(Version version) const { return version == Version::Historical ? m_Historical : m_Latest; }
        bool Fail(std::string text) { m_Message = std::move(text); return false; }
        void ReleaseHandle()
        {
            if (m_Process) CloseHandle(m_Process);
            m_Process = nullptr;
            m_ProcessId = 0;
            m_Current.reset();
        }
        std::filesystem::path m_Historical, m_Latest;
        std::wstring m_ChildArguments;
        HANDLE m_Process = nullptr;
        DWORD m_ProcessId = 0;
        std::optional<Version> m_Current, m_Pending;
        std::string m_Message;
    };
}
