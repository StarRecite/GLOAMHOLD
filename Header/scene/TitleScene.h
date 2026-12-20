#pragma once

#include "Object.h"
#include "Scene.h"
#include "CpuSkinnedMesh.h"
#include "PlayerWeaponVisual.h"

#include <vector>
#include <memory>
#include <array>

class FieldGround;
class FlameTorch;
class TitleCinematic;

class TitleScene final : public Scene
{
private:
	std::vector<Object*> m_MySceneObjects;
	CpuSkinnedMesh m_PreviewMesh;
	PlayerWeaponVisual m_PreviewWeapon;
	std::unique_ptr<FieldGround> m_PreviewGround;
	std::array<std::unique_ptr<FlameTorch>, 2> m_PreviewTorches;
	std::unique_ptr<TitleCinematic> m_Cinematic;
	bool m_CinematicWasEnabled = false;
	bool m_Trial = false, m_Controls = false, m_Starting = false;
    bool m_RequestedTrial=false;
	bool m_StickNavHeld = false;
	int m_Selected = 0;
	float m_StartElapsed = 0.0f;
	void Init();
	void Uninit();

public:
	TitleScene();
	~TitleScene() override;
	void Update() override;
	void Draw(Camera*) override;
	void DrawCinematicShadows();
	bool DrawsWorldObjects() const override { return !m_Trial; }
	bool IsTrial() const { return m_Trial; }
	bool ShowsControls() const { return m_Controls; }
	bool IsStarting() const { return m_Starting; }
	float GetStartElapsed() const { return m_StartElapsed; }
	TitleCinematic* GetCinematic() const { return m_Cinematic.get(); }
	CpuSkinnedMesh* GetPreviewMesh() { return &m_PreviewMesh; }
	int GetSelected() const { return m_Selected; }
	int GetMenuCount() const;
	const char* GetMenuLabel(int index) const;
};
