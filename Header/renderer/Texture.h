#pragma once

#include	<d3d11.h>
#include	<string>
#include	<wrl/client.h> // ComPtrの定義を含むヘッダファイル
#include	<filesystem>
#include <memory>

using Microsoft::WRL::ComPtr;

//-----------------------------------------------------------------------------
//Textureクラス
//-----------------------------------------------------------------------------
class Texture
{
	std::string m_texname{}; // ファイル名
	ComPtr<ID3D11ShaderResourceView> m_srv{}; // シェーダーリソースビュー

	std::shared_ptr<unsigned char> m_cpuPixels;
	int m_width=0; // 幅
	int m_height=0; // 高さ
	int m_bpp=0; // BPP
	bool m_generateMipmaps=false;
public:
	Texture();
	~Texture();

	bool Load(const std::string& filename,bool generateMipmaps=false);
	bool LoadFromFemory(const unsigned char* data,int len);

	void Upload();
	void SetGPU();

	// ImGuiなど、通常の3D描画以外で画像を使いたい時にSRVを渡すための取得関数。
	ID3D11ShaderResourceView* GetShaderResourceView() const { return m_srv.Get(); }

	// 読み込んだ画像の元サイズ。HUD調整時に画像比率を確認したい時に使う。
	int GetWidth() const { return m_width; }
	int GetHeight() const { return m_height; }
};
