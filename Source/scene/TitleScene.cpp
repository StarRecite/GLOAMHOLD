#include "TitleScene.h"
#include "Application.h"
#include "Game.h"
#include "Input.h"
#include "DebugTuningOverlay.h"
#include "GameTuning.h"
#include "PlayerModelAssets.h"
#include "FieldGround.h"
#include "FlameTorch.h"
#include "TitleCinematic.h"
#include "StageResourceCache.h"
#include "PresentationTrial.h"
#include "PointLighting.h"
#include "Renderer.h"
#include "PbrTuning.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <iostream>
#include <string>

using namespace DirectX::SimpleMath;

TitleScene::TitleScene() { Init(); }
TitleScene::~TitleScene() { Uninit(); }

void TitleScene::Init()
{
	m_Trial = PresentationTrial::Current().Title;
    m_RequestedTrial=m_Trial;
	if (m_Trial)
	{
		// Decode only the three authored-stage textures alongside the existing Idle/model load.
		// GPU uploads and stage geometry creation remain on the render thread.
		auto stageTextures = std::async(std::launch::async, []
		{
			for (const char* surface : {"Wall", "Floor", "Ceiling"})
			{
				const std::string path = std::string("assets/Generated/Environment/") + surface + "/" + surface + "_BaseColor.png";
				StageResourceCache::Decode(path);
			}
		});
		constexpr const char* clips[] = {"Idle", "JustGuardDeflect", "Attack01"};
		m_Trial = PlayerModelAssets::Load(m_PreviewMesh, 0, clips) && m_PreviewMesh.HasAnimationClip("Idle");
		if (m_Trial)
		{
			stageTextures.get();
			// The authored entrance and first passage use the same stage geometry/materials,
			// without constructing the whole level, enemies, or gameplay objects.
			m_PreviewGround = std::make_unique<FieldGround>(nullptr, true);
			m_PreviewGround->Init();
			for (int i = 0; i < 2; ++i)
			{
				m_PreviewTorches[i] = std::make_unique<FlameTorch>(i, nullptr);
				m_PreviewTorches[i]->Init();
			}
			m_PreviewMesh.LoadPlayerPoseEdits(0,
				PlayerModelAssets::UsesMainMotionProfile(m_PreviewMesh,0),false);
			m_PreviewWeapon.Load(0);
			m_PreviewWeapon.ConfigureGrip(m_PreviewMesh);
			m_PreviewMesh.Play("Idle", true, GameTuning::Animation().IdleSpeed);
			m_PreviewMesh.Update(0.0f, static_cast<int>(GameTuning::Player().SkinningMatrixMode));
			try {
				m_Cinematic = std::make_unique<TitleCinematic>();
				m_Cinematic->Init(m_PreviewMesh, m_PreviewGround.get());
			} catch (const std::exception& error) {
				std::cerr << "[TitleCinematic] Initialization failed: " << error.what() << '\n';
				m_Cinematic.reset();
			}
		}
	}
	// The existing title image is drawn by the UI overlay, without a scene object.
}

void TitleScene::Update()
{
    if(m_RequestedTrial!=PresentationTrial::Current().Title){Uninit();Init();m_Starting=false;m_StartElapsed=0;}
	if (m_Trial) for (auto& torch : m_PreviewTorches) if (torch) torch->Update();
	auto* game = Game::GetInstance();
	if (m_Trial)
	{
		if (m_Cinematic && PresentationTrial::Current().CinematicEnabled)
		{
			if (!m_CinematicWasEnabled) m_Cinematic->Restart(m_PreviewMesh);
			m_CinematicWasEnabled = true;
			m_Cinematic->Update(m_PreviewMesh, m_PreviewWeapon, Application::GetDeltaTime(), m_Starting);
		}
		else
		{
			if (m_CinematicWasEnabled)
				m_PreviewMesh.Play("Idle", true, GameTuning::Animation().IdleSpeed, true);
			m_CinematicWasEnabled = false;
			m_PreviewMesh.Update(Application::GetDeltaTime(), static_cast<int>(GameTuning::Player().SkinningMatrixMode));
		}
		if (DebugTuningOverlay::WantsKeyboardCapture()) return;
		const bool mouseClick=Input::GetMouseLeftTrigger() && !DebugTuningOverlay::WantsMouseCapture();
		if (m_Starting)
		{
			m_StartElapsed += Application::GetDeltaTime();
			const auto& trial = PresentationTrial::Current();
			if (Input::IsConfirmPressed() || mouseClick || m_StartElapsed >= (std::max)(trial.FadeSec,trial.CameraMoveSec))
			{
#if defined(_DEBUG)
				if (m_Selected == 1) game->StartAuthoredStage();
				else game->StartRandomDungeon();
#else
				if (m_Selected == 1) game->StartBossEncounter();
				else game->StartRandomDungeon();
#endif
			}
			return;
		}
		if (m_Controls)
		{
			if (Input::IsCancelPressed() || Input::IsConfirmPressed() || mouseClick) m_Controls = false;
			return;
		}
		const float stickY = Input::GetLeftAnalogStick().y;
		const bool stickNav = std::abs(stickY) > .55f;
		const int direction = Input::GetKeyTrigger(VK_UP) || Input::GetKeyTrigger(VK_W) ||
			Input::GetButtonTrigger(XINPUT_UP) || (stickNav && !m_StickNavHeld && stickY > 0) ? -1 :
			Input::GetKeyTrigger(VK_DOWN) || Input::GetKeyTrigger(VK_S) ||
			Input::GetButtonTrigger(XINPUT_DOWN) || (stickNav && !m_StickNavHeld && stickY < 0) ? 1 : 0;
		m_StickNavHeld = stickNav;
		if (direction) m_Selected = (m_Selected + direction + GetMenuCount()) % GetMenuCount();
		bool mouseSelected=false;
		if (mouseClick)
		{
			const ImVec2 pos=ImGui::GetIO().MousePos;
			const float width=(std::min)(ImGui::GetIO().DisplaySize.x*.43f,650.f);
			for(int i=0;i<GetMenuCount();++i)
			{
				const float left=ImGui::GetIO().DisplaySize.x*.075f;
				const float top=ImGui::GetIO().DisplaySize.y*(.46f+.073f*i)-8.f;
				if(pos.x>=left-15.f && pos.x<=left+width*.79f && pos.y>=top && pos.y<=top+46.f)
				{m_Selected=i;mouseSelected=true;break;}
			}
		}
		if (Input::IsConfirmPressed() || mouseSelected)
		{
#if defined(_DEBUG)
			constexpr int controls = 2, exit = 3;
#else
			constexpr int controls = 2, exit = 3;
#endif
			if (m_Selected == controls) m_Controls = true;
			else if (m_Selected == exit) PostQuitMessage(0);
			else { m_Starting = true; m_StartElapsed = 0.0f; game->PlayPresentationCue(); }
		}
		return;
	}
	if (DebugTuningOverlay::WantsKeyboardCapture()) return;
	bool anyKey = false;
	for (int key = 0x08; key < 0xFF; ++key)
		if (key!=VK_F1 && Input::GetKeyTrigger(key) && !DebugTuningOverlay::WantsMouseCapture() && !GameTuning::IsOverlayVisible()) { anyKey = true; break; }
	constexpr WORD buttons[] = { XINPUT_A, XINPUT_B, XINPUT_X, XINPUT_Y,
		XINPUT_UP, XINPUT_DOWN, XINPUT_LEFT, XINPUT_RIGHT, XINPUT_START,
		XINPUT_BACK, XINPUT_LEFT_THUMB, XINPUT_RIGHT_THUMB,
		XINPUT_LEFT_SHOULDER, XINPUT_RIGHT_SHOULDER };
	bool anyButton = false;
	for (WORD button : buttons)
		if (button!=XINPUT_BACK && Input::GetButtonTrigger(button) && !GameTuning::IsOverlayVisible()) { anyButton = true; break; }
#if defined(_DEBUG)
	if (Input::GetKeyTrigger(VK_R) || Input::GetButtonTrigger(XINPUT_Y))
		game->StartRandomDungeon();
	else if (anyKey || anyButton)
		game->StartAuthoredStage();
#else
	if (anyKey || anyButton)
		game->StartRandomDungeon();
#endif
}

int TitleScene::GetMenuCount() const
{
#if defined(_DEBUG)
	return 4;
#else
	return 4;
#endif
}

const char* TitleScene::GetMenuLabel(int index) const
{
#if defined(_DEBUG)
	static constexpr const char* labels[] = {"探索を始める", "制作ステージで試す", "操作方法", "終了"};
#else
	static constexpr const char* labels[] = {"探索を始める", "ボスと戦う", "操作方法", "終了"};
#endif
	return index >= 0 && index < GetMenuCount() ? labels[index] : "";
}

void TitleScene::DrawCinematicShadows()
{
	if (m_Trial && m_Cinematic && PresentationTrial::Current().CinematicEnabled &&
		m_Cinematic->IsReady() && m_PreviewMesh.IsLastPoseDrawable())
		m_Cinematic->DrawShadows(m_PreviewMesh, m_PreviewWeapon);
}

void TitleScene::Draw(Camera*)
{
	if (!m_Trial || !m_PreviewMesh.IsLastPoseDrawable()) return;
    // This pass follows a fullscreen composite/UI pass, which disables depth.
    Renderer::SetDepthEnable(true);Renderer::SetBlendState(BS_NONE);
	const auto& s = PresentationTrial::Current();
	const Vector3 model(s.ModelPosition[0],s.ModelPosition[1],s.ModelPosition[2]);
	const Vector3 front(s.TitleEye[0],s.TitleEye[1],s.TitleEye[2]);
	const Vector3 focus(s.TitleFocus[0],s.TitleFocus[1],s.TitleFocus[2]);
	const float progress = m_Starting ? std::clamp(m_StartElapsed / (std::max)(s.CameraMoveSec,.05f),0.f,1.f) : 0.f;
	const Vector3 rear = model + Vector3(0,3.3f,9.0f);
	Vector3 eye = Vector3::Lerp(front,rear,progress*progress*(3.f-2.f*progress));
	Matrix world = Matrix::CreateScale(GameTuning::Player().AnimatedModelScale) *
		Matrix::CreateFromYawPitchRoll(DirectX::XMConvertToRadians(GameTuning::Player().AnimatedModelYawOffsetDeg + s.ModelYawDeg),
		DirectX::XMConvertToRadians(GameTuning::Player().AnimatedModelPitchOffsetDeg),
		DirectX::XMConvertToRadians(GameTuning::Player().AnimatedModelRollOffsetDeg)) * Matrix::CreateTranslation(model);
	Matrix view = DirectX::XMMatrixLookAtLH(eye,focus,Vector3::UnitY);
	Matrix projection = DirectX::XMMatrixPerspectiveFovLH(DirectX::XMConvertToRadians(std::clamp(s.TitleFovDeg,25.f,75.f)),
		static_cast<float>(Application::GetWidth())/(std::max)(1.f,static_cast<float>(Application::GetHeight())),.05f,1000.f);
	const bool cinematic = m_Cinematic && s.CinematicEnabled && m_Cinematic->IsReady();
	if (cinematic)
	{
		const Camera* titleCamera = m_Cinematic->PrepareCamera(m_Starting, m_StartElapsed);
		eye = titleCamera->GetPosition();
		view = titleCamera->GetViewMatrix();
		projection = titleCamera->GetProjectionMatrix();
		world = m_Cinematic->PlayerWorld();
	}
	Renderer::SetWorldMatrix(&world); Renderer::SetViewMatrix(&view); Renderer::SetProjectionMatrix(&projection);
	LIGHT light{}; light.Enable=TRUE;light.Direction=Vector4(-.3f,-.8f,.4f,0);
	light.Diffuse=Color(.45f,.47f,.53f,1);light.Ambient=Color(.24f,.25f,.29f,1);
    const auto& rendering=PbrTuning::Scene();
    if(rendering.Options.x>=.5f && rendering.Lighting.x>=.5f){
        Vector3 direction(rendering.Direction.x,rendering.Direction.y,rendering.Direction.z);
        if(direction.LengthSquared()<.0001f)direction={-.3f,-.8f,.4f};direction.Normalize();
        light.Direction={direction.x,direction.y,direction.z,0};
        light.Diffuse=Color(rendering.DirectionalColor.x*rendering.DirectionalColor.w,rendering.DirectionalColor.y*rendering.DirectionalColor.w,rendering.DirectionalColor.z*rendering.DirectionalColor.w,1);
        light.Ambient=Color(rendering.Ambient.x*rendering.Ambient.w,rendering.Ambient.y*rendering.Ambient.w,rendering.Ambient.z*rendering.Ambient.w,1);
    }
	if (cinematic)
	{
		// Keep the stage's authored color and highlights while leaving more darkness
		// between the title torches. Only the title render path uses this light.
		light.Diffuse.x *= .65f; light.Diffuse.y *= .65f; light.Diffuse.z *= .65f;
		light.Ambient.x *= .5f; light.Ambient.y *= .5f; light.Ambient.z *= .5f;
	}
	Renderer::SetLight(light);
	PointLighting::Constants points{};points.Count=3;
    const float intensity=s.LightIntensity*(rendering.Options.x>=.5f && rendering.Lighting.x>=.5f?rendering.Lighting.y:1.f);
	points.Lights[0].PositionRange={model.x+s.LightOffset[0],model.y+s.LightOffset[1],model.z+s.LightOffset[2],s.LightRange};
	points.Lights[0].ColorIntensity={s.LightColor[0],s.LightColor[1],s.LightColor[2],intensity};
	for (int i=0;i<2;++i)
	{
		const auto& torch = PointLighting::Positions[i];
		points.Lights[i+1].PositionRange={torch.x,torch.y,torch.z,12.f};
		points.Lights[i+1].ColorIntensity={s.LightColor[0],s.LightColor[1],s.LightColor[2],intensity};
	}
	Renderer::SetPointLights(points);
#if defined(_DEBUG)
    static std::ofstream lightingTrace("TitleLightingTrace.csv");
    static std::array<float,6> previous{-1,-1,-1,-1,-1,-1};
    const std::array<float,6> applied{points.Lights[0].PositionRange.x,points.Lights[0].PositionRange.y,points.Lights[0].PositionRange.z,s.LightRange,intensity,rendering.Grade.x};
    if(previous!=applied){previous=applied;lightingTrace<<"title_key_light,"<<applied[0]<<','<<applied[1]<<','<<applied[2]<<','<<applied[3]<<','<<applied[4]<<",exposure_ev,"<<applied[5]<<'\n'<<std::flush;}
#endif
	if (m_PreviewGround) m_PreviewGround->DrawTitlePreview(view, projection);
	if (!cinematic) for (auto& torch : m_PreviewTorches) if (torch) torch->DrawTitlePreview(view, projection, eye);
	// Stage drawing binds its own material. Restore the dedicated title light for the actor.
	Renderer::SetBlendState(BS_NONE);
	Renderer::SetPointLights(points);
	Renderer::SetWorldMatrix(&world);
	if (cinematic)
	{
		m_Cinematic->DrawActors(m_PreviewMesh, m_PreviewWeapon);
		m_Cinematic->DrawEffects(m_Starting, m_PreviewTorches);
	}
	else
	{
		const PbrTuning::ObjectScope pbrScope("Player");
		m_PreviewMesh.Draw(ModelPbrTarget::PlayerArmor);
		m_PreviewWeapon.Draw(m_PreviewMesh,world,GameTuning::Player().ShowSwordModel>=.5f);
	}
}

void TitleScene::Uninit()
{
	m_CinematicWasEnabled = false;
	m_Cinematic.reset();
	for (auto& torch : m_PreviewTorches) { if (torch) { torch->Uninit(); torch.reset(); } }
	m_PreviewWeapon.Reset();
	m_PreviewMesh.Uninit();
	if (m_PreviewGround) { m_PreviewGround->Uninit(); m_PreviewGround.reset(); }
	for (Object* object : m_MySceneObjects) Game::GetInstance()->DeleteObject(object);
	m_MySceneObjects.clear();
}
