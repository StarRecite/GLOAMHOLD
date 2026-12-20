#include "ResultScene.h"
#include "Application.h"
#include "Game.h"
#include "Input.h"
#include "Texture2D.h"
#include "PresentationTrial.h"

ResultScene::ResultScene() { Init(); }
ResultScene::~ResultScene() { Uninit(); }

void ResultScene::Init()
{
	Texture2D* background = Game::GetInstance()->AddObject<Texture2D>();
	background->SetTexture("assets/Generated/UI/Result/Result_Background.png");
	background->SetScreenSizeEnabled(true);
	background->SetScale(
		static_cast<float>(Application::GetWidth()),
		static_cast<float>(Application::GetHeight()), 1.0f);
	m_MySceneObjects.emplace_back(background);
}

void ResultScene::Update()
{
	m_ElapsedSec += Application::GetDeltaTime();
	if (m_ElapsedSec >= PresentationTrial::Current().StatsSec + 0.2f && Input::IsConfirmPressed())
		Game::GetInstance()->ChangeScene(TITLE);
}

void ResultScene::Uninit()
{
	for (Object* object : m_MySceneObjects) Game::GetInstance()->DeleteObject(object);
	m_MySceneObjects.clear();
}

void ResultScene::SetScore(int score)
{
	(void)score;
}
