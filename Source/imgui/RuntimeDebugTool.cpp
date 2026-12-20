#include "RuntimeDebugTool.h"

std::vector<std::unique_ptr<IDebugTool>>& RuntimeDebugToolRegistry::Tools()
{
	// 関数内staticにして、他のグローバル変数との初期化順依存を避ける。
	static std::vector<std::unique_ptr<IDebugTool>> tools;
	return tools;
}

void RuntimeDebugToolRegistry::RegisterTool(std::unique_ptr<IDebugTool> tool)
{
	// nullptr登録は無視して、呼び出し側のミスで落ちないようにする。
	if (!tool) return;
	Tools().emplace_back(std::move(tool));
}

void RuntimeDebugToolRegistry::UpdateTools()
{
	// 登録されたツールを型に依存せずまとめて更新する。
	for (std::unique_ptr<IDebugTool>& tool : Tools())
	{
		tool->Update();
	}
}

void RuntimeDebugToolRegistry::AppendOverlayLines(std::vector<std::wstring>& lines)
{
	// 各ツールの状態表示を1つのリストに集める。
	for (const std::unique_ptr<IDebugTool>& tool : Tools())
	{
		tool->AppendOverlayLines(lines);
	}
}

void RuntimeDebugToolRegistry::ClearTools()
{
	// unique_ptrなのでclearだけで各ツールのデストラクタが呼ばれる。
	Tools().clear();
}
