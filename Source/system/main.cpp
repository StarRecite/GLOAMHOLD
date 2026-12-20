#include    "main.h"
#include    "Application.h"
#include    "development/GameVersionComparison.h"

namespace
{
	void HideOwnedConsoleWindow()
	{
		// FreeConsole can race DLL_THREAD_ATTACH console initialization on worker threads.
		// Keep the connection alive until process exit, hiding only our own console.
		// A console shared with a terminal/debugger must stay visible to its other users.
		DWORD processes[2] = {};
		if (GetConsoleProcessList(processes, 2) == 1 && processes[0] == GetCurrentProcessId())
		{
			if (const HWND console = GetConsoleWindow()) ShowWindow(console, SW_HIDE);
		}
	}

	// exeを別フォルダやショートカットから起動しても、assets/Shaderをexe横から読めるようにする。
	// DirectXのシェーダー読み込みは相対パスを使っているため、起動直後に作業フォルダを固定する。
	void SetWorkingDirectoryToExeFolder()
	{
		char exePath[MAX_PATH] = {};
		const DWORD length = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
		if (length == 0 || length >= MAX_PATH)
		{
			return;
		}

		std::string folderPath = exePath;
		const std::size_t slashPosition = folderPath.find_last_of("\\/");
		if (slashPosition == std::string::npos)
		{
			return;
		}

		folderPath = folderPath.substr(0, slashPosition);
		SetCurrentDirectoryA(folderPath.c_str());
	}
}

//=======================================
//エントリーポイント
//=======================================
int main(void)
{
    int comparisonExitCode = 0;
    if (GameVersionComparison::TryRunPanel(comparisonExitCode)) return comparisonExitCode;
#if defined(DEBUG) || defined(_DEBUG)
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif//defined(DEBUG) || defined(_DEBUG)

#if !defined(_DEBUG)
	// Release提出版ではモデル読み込みログ用Consoleを隠し、ゲーム画面だけを表示する。
	HideOwnedConsoleWindow();
#endif

	SetWorkingDirectoryToExeFolder();

	// アプリケーション実行
	Application app(SCREEN_WIDTH, SCREEN_HEIGHT);
	return app.Run();
}
