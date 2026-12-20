# GLOAMHOLD

DirectX 11 を使った Windows 向け 3D アクションゲームのソースコードです。作品動画: [YouTube](https://youtu.be/r8YDiWlHy3o)

## 開発環境

- Windows、Visual Studio 2022、MSVC v143、Windows SDK 10.0.22621.0
- C++、HLSL、DirectX 11
- 外部依存: Assimp、DirectXTK、Dear ImGui

## 技術的なこだわり

プレイヤーの移動・攻撃・防御の状態遷移、敵との接触判定、ダンジョンの描画と照明を C++ で実装しています。HLSL で PBR、影、炎、ブルームなどの描画処理を構成しています。開発時には ImGui によるパラメーター調整を使用しています。

## フォルダ構成

- `Source/`: ゲーム、描画、入力、開発用 UI の実装
- `Header/`: 宣言と共通処理
- `Shader/`: HLSL シェーダー
- `Syusyokusakuhinn.vcxproj` / `.filters`: Visual Studio プロジェクト

## ビルド方法

1. Visual Studio 2022 に C++ デスクトップ開発と Windows SDK 10.0.22621.0 を導入します。
2. Assimp、DirectXTK、Dear ImGui を各ライセンスに従って別途入手し、元のプロジェクトで参照される `third_party/assimp`、`third_party/directxtk`、`Header/imgui/imgui`、`Source/imgui/imgui` に配置します。必要なライブラリと DLL も各自で用意してください。
3. `Syusyokusakuhinn.vcxproj` を開き、`x64` の `Debug` または `Release` でビルドします。

このリポジトリはコード閲覧用です。ゲーム内のキャラクター、アニメーション、音声、テクスチャなどの素材は再配布権限を確認できないものを含むため収録していません。ビルド後の実行には別途これらの素材が必要です。
