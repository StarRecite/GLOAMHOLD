#include "development/FeedbackValidation.h"
#if defined(_DEBUG)
#include "Game.h"
#include "HunterPlayer.h"
#include "Enemy.h"
#include "LoadingScene.h"
#include "GameTuning.h"
#include "Input.h"
#include "Application.h"
#include "FlameTorch.h"
#include "PointLighting.h"
#include <filesystem>
#include <chrono>
namespace FeedbackValidation {
using DirectX::SimpleMath::Vector3;
namespace {
bool RunAttackAnimationPreviewValidation()
{
	static bool checked = false, enabled = false, requested = false, initialized = false, finished = false;
	static int frame = 0;
	static float elapsed = 0.0f, startHp = 0.0f, startStamina = 0.0f;
	static Vector3 startPosition = Vector3::Zero;
	static float minSample[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
	static float maxSample[4]{};
	static std::ofstream log;
	if (!checked)
	{
		checked = true;
		enabled = std::filesystem::exists("attack-animation-preview-validation.enabled");
		if (enabled) log.open("attack-animation-preview-validation.log", std::ios::trunc);
	}
	if (!enabled) return false;
	if (finished) return true;
	++frame;
	Game* game = Game::GetInstance();
	if (game->GetCurrentSceneName() == TITLE)
	{
		if (frame > 30 && !requested) { requested = true; game->ChangeScene(LOADING); }
		return true;
	}
	if (game->GetCurrentSceneName() == LOADING) return true;
	if (game->GetCurrentSceneName() != STAGE1) return true;
	auto players = game->GetObjects<Player>();
	if (players.empty()) { log << "FAIL missing player\n"; finished = true; return true; }
	Player* player = players.front();
	if (!initialized)
	{
		initialized = true;
		startPosition = player->GetPosition();
		startHp = player->GetHp();
		startStamina = player->GetStamina();
		log << "preview begin\n";
	}
	elapsed += Application::GetDeltaTime();
	const int slot = std::clamp(static_cast<int>(elapsed), 0, 3);
	const int step = slot == 0 || slot == 3 ? 1 : slot + 1;
	const bool charged = slot == 3;
	const PlayerActionTuning& action = GameTuning::Action();
	const float startup = charged ? action.Attack1ChargeSec :
		step == 1 ? action.Attack1RaiseSec :
		step == 2 ? action.Attack2AnticipationSec : action.Attack3AnticipationSec;
	const float active = step == 1 ? action.AttackActiveSec :
		step == 2 ? action.Attack2ActiveSec : action.Attack3ActiveSec;
	const float recovery = step == 1 ? action.AttackRecoverySec :
		step == 2 ? action.Attack2RecoverySec : action.Attack3RecoverySec;
	const float total = (std::max)(startup + active + recovery, 0.001f);
	const float localElapsed = std::fmod(elapsed, 1.0f) * total;
	player->SetAttackAnimationPreview(true, step, charged, localElapsed, startup);
	const float sample = player->GetAnimationNormalizedTime();
	minSample[slot] = (std::min)(minSample[slot], sample);
	maxSample[slot] = (std::max)(maxSample[slot], sample);
	if (elapsed >= 4.25f)
	{
		const Vector3 positionDelta = player->GetPosition() - startPosition;
		bool pass = positionDelta.LengthSquared() < 0.0001f &&
			std::fabs(player->GetHp() - startHp) < 0.0001f &&
			std::fabs(player->GetStamina() - startStamina) < 0.0001f &&
			!player->IsAttackHitWindowActive();
		for (int i = 0; i < 4; ++i)
		{
			const float range = maxSample[i] - minSample[i];
			pass = pass && std::isfinite(minSample[i]) && std::isfinite(maxSample[i]) && range > 0.10f;
			log << "slot=" << i << " min=" << minSample[i] << " max=" << maxSample[i] << " range=" << range << "\n";
		}
		log << "positionDelta=" << positionDelta.Length() << " hp=" << player->GetHp()
			<< " stamina=" << player->GetStamina() << " hitWindow=" << player->IsAttackHitWindowActive() << "\n";
		log << (pass ? "PASS" : "FAIL") << " attack animation preview has no gameplay side effects\n" << std::flush;
		player->SetAttackAnimationPreview(false);
		finished = true;
		DestroyWindow(Application::GetWindow());
	}
	return true;
}

bool RunFlameValidation()
{
    static bool checked=false, enabled=false, beforeOnly=false, requested=false, initialized=false, finished=false, resultsWritten=false, afterMarker=false;
    static int frame=0, phase=-1;
    static float elapsed=0.0f, phaseMaxWind=0.0f, phaseMaxTip=0.0f;
    static float maxWind[6]{}, maxTip[6]{};
    static std::ofstream log;
    if(!checked) { checked=true; enabled=std::filesystem::exists("flame-validation.enabled"); beforeOnly=std::filesystem::exists("flame-before.enabled"); if(enabled) log.open("flame-validation.log",std::ios::trunc); }
    if(!enabled) return false;
    if(finished) return true;
    ++frame;
    Game* game=Game::GetInstance();
    if(game->GetCurrentSceneName()==TITLE) { if(frame>30 && !requested) { requested=true; game->ChangeScene(LOADING); } return true; }
    if(game->GetCurrentSceneName()==LOADING) return true;
    if(game->GetCurrentSceneName()!=STAGE1) return true;
    auto players=game->GetObjects<Player>(); if(players.empty()) { log<<"FAIL missing player\n"; finished=true; return true; }
    Player* player=players.front();
	if(beforeOnly) {
		PointLighting::Count=0;
		player->SetDebugPosition(Vector3(PointLighting::Positions[0].x-3.0f,0.0f,PointLighting::Positions[0].z+5.0f));
		if(!initialized) { initialized=true; game->GetCamera()->SetDebugAngles(DirectX::XM_PI,DirectX::XMConvertToRadians(-10.0f)); log<<"READY_BEFORE_ONLY\n"<<std::flush; }
		return true;
	}
    if(!initialized) { initialized=true; PointLighting::Count=10; game->GetCamera()->SetDebugAngles(DirectX::XM_PI,DirectX::XMConvertToRadians(-10.0f)); log<<"stage entered with 10 torches\n"<<std::flush; }
    elapsed+=Application::GetDeltaTime();
	if(resultsWritten) {
		player->SetDebugPosition(Vector3(PointLighting::Positions[0].x-3.0f,0.0f,PointLighting::Positions[0].z+5.0f));
		if(elapsed<20.85f) PointLighting::Count=0;
		else if(elapsed<23.85f) { PointLighting::Count=10; if(!afterMarker) { afterMarker=true; log<<"CAPTURE_AFTER\n"<<std::flush; } }
		else finished=true;
		return true;
	}
    const float boundaries[7]{0.0f,1.5f,3.5f,4.5f,4.85f,5.85f,7.85f};
    int nextPhase=5; for(int i=0;i<6;++i) if(elapsed<boundaries[i+1]) { nextPhase=i; break; }
    if(nextPhase!=phase) { if(phase>=0) { maxWind[phase]=phaseMaxWind; maxTip[phase]=phaseMaxTip; log<<"phase="<<phase<<" maxWind="<<phaseMaxWind<<" maxTip="<<phaseMaxTip<<"\n"<<std::flush; } phase=nextPhase; phaseMaxWind=phaseMaxTip=0.0f; }
    const Vector3 torch=PointLighting::Positions[0];
    Vector3 position(torch.x,0.0f,torch.z+2.0f);
    if(phase==1) { const float t=(elapsed-boundaries[1])/2.0f; position.x=torch.x-6.0f+12.0f*t; position.z=torch.z; }
    else if(phase==2) { const float t=elapsed-boundaries[2]; position.x=torch.x+6.0f-12.0f*t; position.z=torch.z; }
    else if(phase==3) { const float t=(elapsed-boundaries[3])/0.35f; position.x=torch.x; position.z=torch.z-4.0f+8.0f*t; }
    else if(phase==4) position=Vector3(torch.x+20.0f,0.0f,torch.z);
    else if(phase==5) position=Vector3(torch.x,0.0f,torch.z+4.0f);
    player->SetDebugPosition(position);
	const Vector3 wind=FlameTorch::GetWind(0);
	Vector3 lateralTip=FlameTorch::GetTipOffset(0); lateralTip.y=0.0f;
	// 区間切替時の検証用テレポートを計測へ混ぜず、定速移動へ入った後だけ採取する。
	if(elapsed-boundaries[phase]>0.20f) {
		phaseMaxWind=(std::max)(phaseMaxWind,wind.Length()); phaseMaxTip=(std::max)(phaseMaxTip,lateralTip.Length());
	}
    if(elapsed>=boundaries[6]) {
        maxWind[phase]=phaseMaxWind; maxTip[phase]=phaseMaxTip;
        log<<"phase="<<phase<<" maxWind="<<phaseMaxWind<<" maxTip="<<phaseMaxTip<<"\n";
        const bool pass=maxWind[0]<0.05f && maxWind[1]>0.5f && maxWind[2]>maxWind[1]*1.4f && maxWind[3]>maxWind[2]*1.25f && maxWind[4]<0.05f && maxTip[5]>0.02f;
        log<<(pass?"PASS":"FAIL")<<" idle/walk/run/dodge/outside/rebound; wind follows actual displacement velocity\n"<<std::flush;
		log<<"CAPTURE_BEFORE\n"<<std::flush;
		PointLighting::Count=0;
		resultsWritten=true;
    }
    return true;
}
}

void Tick() {
	if (RunAttackAnimationPreviewValidation()) return;
    if(RunFlameValidation()) return;
    static bool checked = false, done = false;
    static float elapsed = 0, maxLoadFrame = 0, previousProgress = 0, previousDisplayedProgress = 0;
    static int displayedProgressAdvanceFrames = 0;
    static int lastScenario = -2, comboQueued = 0, stages = 0;
    static ChargeAttackPhase lastChargePhase = ChargeAttackPhase::None;
    static bool started = false, previousLoading = false;
    static int failureFrame=0;
    static double lightMs[4]{}, lightMaxMs[4]{}, torchUpdateMs[4]{}, torchDrawMs[4]{}; static int lightFrames[4]{};
    static double lastTorchUpdate=0, lastTorchDraw=0; static bool torchSampleStarted=false;
    static PlayerActionTuning original;
    static auto lastTick = std::chrono::steady_clock::now();
    if (!checked) {
        checked = true;
        Enabled = std::filesystem::exists("feedback-validation.enabled");
        if (Enabled) {
            Log.open("feedback-validation.log",std::ios::trunc);
            original = GameTuning::Action();
            GameTuning::Action().EnemyMaxHp = 10000;
            GameTuning::Action().EnemyAttackDamage = 0;
            for(auto& attack : GameTuning::Action().EnemyAttacks) attack.Damage=0;
        }
    }
    if(!Enabled || done) return;
    ++Frame;
    auto now = std::chrono::steady_clock::now();
    const float wallMs = std::chrono::duration<float,std::milli>(now-lastTick).count();
    lastTick = now;
    auto* game = Game::GetInstance();
    if(game->GetCurrentSceneName() == TITLE) {
        Input::SetValidationButtons(false,false);
        if(failureFrame) {
            GameTuning::Action()=original; done=true;
            Log << "PASS load failure returned to title without stage entry" << std::endl;
            return;
        }
        if (Frame > 45) game->ChangeScene(LOADING);
        return;
    }
    if(auto* loading = dynamic_cast<LoadingScene*>(game->GetCurrentScene())) {
        if(!previousLoading) { previousProgress=0; previousDisplayedProgress=0; displayedProgressAdvanceFrames=0; maxLoadFrame=0; previousLoading=true; }
        maxLoadFrame = (std::max)(maxLoadFrame,wallMs);
        float progress=loading->GetActualProgress();
        const float displayedProgress=loading->GetDisplayedProgress();
        if(progress<previousProgress) Log << "FAIL nonmonotonic progress" << std::endl;
        if(displayedProgress<previousDisplayedProgress) Log << "FAIL nonmonotonic displayed progress" << std::endl;
        if(displayedProgress>progress+0.0001f) Log << "FAIL displayed progress exceeded actual progress" << std::endl;
        if(displayedProgress>previousDisplayedProgress+0.0001f) ++displayedProgressAdvanceFrames;
        if(progress != previousProgress) Log << "loading frame=" << Frame << " progress=" << progress << " frameMs=" << wallMs << std::endl;
        previousProgress=progress;
        previousDisplayedProgress=displayedProgress;
        if(loading->HasFailed()) {
            if(!failureFrame) { failureFrame=Frame; Log << "LOAD_FAILED " << loading->GetCurrentTask() << std::endl; }
            if(Frame-failureFrame>120) game->ChangeScene(TITLE);
        }
        return;
    }
    if(game->GetCurrentSceneName()!=STAGE1) return;
    if(previousLoading) {
        ++stages; previousLoading=false;
        Log << "stage=" << stages << " finalProgress=" << previousProgress << " displayedAdvanceFrames=" << displayedProgressAdvanceFrames << " maxLoadFrameMs=" << maxLoadFrame << std::endl;
        if(previousProgress != 1.0f) Log << "FAIL stage entered before 100%" << std::endl;
        if(displayedProgressAdvanceFrames<8) Log << "FAIL displayed progress did not animate smoothly" << std::endl;
    }
    auto players=game->GetObjects<Player>();
    auto enemies=game->GetObjects<Enemy>();
    if(players.empty() || enemies.size()!=2) { Log << "FAIL missing actors" << std::endl; done=true; return; }
    auto* player=players[0]; auto* enemy=enemies[1];
    if(Scenario<0) Scenario=0;
    if(lastScenario!=Scenario) {
        lastScenario=Scenario; elapsed=0; started=false; comboQueued=0; lastChargePhase=ChargeAttackPhase::None;
        player->SetDebugPosition({-16,0,-132.5f});
        enemy->SetSpawnTransform({-16,0,Scenario==4 ? -155.0f : -137.0f},0);
        game->GetCamera()->SetDebugAngles(DirectX::XM_PI,DirectX::XMConvertToRadians(-12.0f));
        Log << "begin scenario=" << Scenario << std::endl;
    }
    elapsed += Application::GetDeltaTime();
    // Lock-on is injected once with the attack state below.
    bool attack=false;
    if(elapsed>0.8f && !started) { started=true; attack=true; }
    const bool charged=Scenario==1 || Scenario==3;
    if(charged && elapsed>0.8f && elapsed<2.8f) attack=true;
    if(!charged && Scenario!=4 && !game->IsHitStopActive() && player->GetNextComboAttack()!=0 &&
        comboQueued<player->GetComboStage() &&
        player->GetActionNormalizedTime()>=player->GetCurrentComboAcceptStartRate() &&
        player->GetActionNormalizedTime()<=player->GetCurrentComboAcceptEndRate()) {
        attack=true; comboQueued=player->GetComboStage();
    }
    Input::SetValidationButtons(attack,elapsed>0.60f && elapsed<0.64f && (Scenario==2 || Scenario==3));
    const ChargeAttackPhase chargePhase = player->GetChargeAttackPhase();
    if(chargePhase!=lastChargePhase) {
        Log << "chargePhase=" << player->GetChargeAttackPhaseName()
            << " chargeSec=" << player->GetCurrentChargeTimeSec()
            << " scenario=" << Scenario << std::endl;
        lastChargePhase=chargePhase;
    }
    if(elapsed>3.0f && elapsed<3.04f) Log << "lock=" << player->IsTargetLocked() << " playerHp=" << player->GetHp() << std::endl;
    if(Scenario==4 && elapsed>2.0f && elapsed<6.0f) {
		const int test=std::clamp(static_cast<int>(elapsed-2.0f),0,3);
		const int counts[4]{0,1,5,10};
		PointLighting::Count=counts[test];
		if(!torchSampleStarted) { lastTorchUpdate=FlameTorch::GetAccumulatedUpdateMilliseconds(); lastTorchDraw=FlameTorch::GetAccumulatedDrawMilliseconds(); torchSampleStarted=true; }
		const double updateNow=FlameTorch::GetAccumulatedUpdateMilliseconds(), drawNow=FlameTorch::GetAccumulatedDrawMilliseconds();
		torchUpdateMs[test]+=updateNow-lastTorchUpdate; torchDrawMs[test]+=drawNow-lastTorchDraw; lastTorchUpdate=updateNow; lastTorchDraw=drawNow;
        lightMs[test]+=wallMs; lightMaxMs[test]=(std::max)(lightMaxMs[test],static_cast<double>(wallMs)); ++lightFrames[test];
    }
    if(elapsed>7.0f) {
        PointLighting::Count=10;
        Log << "end scenario=" << Scenario << " hits=" << Hits[Scenario][0] << "," << Hits[Scenario][1] << "," << Hits[Scenario][2] << "," << Hits[Scenario][3] << std::endl;
        ++Scenario;
        if(Scenario==5) game->ChangeScene(TITLE);
        if(Scenario==6) {
            bool pass=stages==2;
            for(int i : {0,2,5}) for(int k=0;k<3;++k) pass = pass && Hits[i][k]==1;
            for(int i : {1,3}) pass=pass && Hits[i][3]==1;
            for(int k=0;k<4;++k) pass=pass && Hits[4][k]==0;
            Log << (pass ? "PASS" : "FAIL") << " combat scenarios and reload" << std::endl;
			const int counts[4]{0,1,5,10};
            for(int i=0;i<4;++i) Log << "torches=" << counts[i] << " avgFrameMs=" << lightMs[i]/(std::max)(lightFrames[i],1) << " maxFrameMs=" << lightMaxMs[i] << " cpuUpdateMs=" << torchUpdateMs[i]/(std::max)(lightFrames[i],1) << " cpuDrawSubmitMs=" << torchDrawMs[i]/(std::max)(lightFrames[i],1) << std::endl;
            GameTuning::Action()=original; Input::SetValidationButtons(false,false);
            done=true; game->ChangeScene(TITLE);
        }
    }
}
}
#endif
