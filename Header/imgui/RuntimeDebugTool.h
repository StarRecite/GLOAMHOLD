#pragma once

#include <memory>
#include <string>
#include <vector>

// 実行中デバッグツールを増やすための小さな土台。
// 新しいツールはIDebugToolを継承して作り、RuntimeDebugToolRegistryへ登録する。
// Gameが毎フレームUpdateし、DebugTuningOverlayが表示用テキストを集める流れにする。
class IDebugTool
{
public:
	virtual ~IDebugTool() = default;

	// Game::Updateから毎フレーム呼ばれる。
	// ツール独自の入力処理や軽い値更新をここに書く。
	virtual void Update() = 0;

	// DebugTuningOverlayへ表示する説明行を追加する。
	// 複数ツールを同じ画面に並べるため、短い文章にしておく。
	virtual void AppendOverlayLines(std::vector<std::wstring>& lines) const = 0;
};

// 登録されたIDebugToolをまとめて管理するクラス。
// Game本体は個別ツールの型を知らず、このRegistryだけを呼べばよい。
class RuntimeDebugToolRegistry
{
public:
	// 新しいツールを登録する。unique_ptrで受け取り、Registryが寿命を管理する。
	static void RegisterTool(std::unique_ptr<IDebugTool> tool);

	// 登録済みツールをすべて更新する。
	static void UpdateTools();

	// 登録済みツールから表示行を集める。
	static void AppendOverlayLines(std::vector<std::wstring>& lines);

	// 終了時やシーン切り替え時に全ツールを破棄する。
	static void ClearTools();

private:
	// staticローカルでツール一覧を持つ。初期化順問題を避けるため関数内に隠す。
	static std::vector<std::unique_ptr<IDebugTool>>& Tools();
};
