void DrawAttackResponsePanel()
{
    auto& a=GameTuning::Action();
    static int selected=0;
    const char* names[]={"攻撃1（1段目）","攻撃2（3段目）","攻撃3（2段目）","溜め攻撃（1段目）"};
    ImGui::Combo("対象",&selected,names,4);
    const int attack=selected==3?1:selected+1;
    const bool hasNext=PlayerCombo::NextAttack(attack)!=0;
    auto& r=a.Response[selected];
    float& startup=selected==3?a.Attack1ChargeSec:selected==2?a.Attack3AnticipationSec:selected==1?a.Attack2AnticipationSec:a.Attack1RaiseSec;
    float& active=selected==2?a.Attack3ActiveSec:selected==1?a.Attack2ActiveSec:a.AttackActiveSec;
    float& recovery=selected==2?a.Attack3RecoverySec:selected==1?a.Attack2RecoverySec:a.AttackRecoverySec;
    ImGui::PushItemWidth(220);
    ImGui::DragFloat("予備動作（秒）",&startup,.005f,.01f,3.f);
    ImGui::DragFloat("振り・判定区間（秒）",&active,.005f,.03f,1.f);
    ImGui::DragFloat("硬直（秒）",&recovery,.005f,.05f,2.f);
    if(selected==3) ImGui::TextDisabled("振り・硬直の時間は攻撃1と共通。威力と溜め条件は従来どおり。");
    ImGui::DragFloat("予備動作の初速倍率",&r.StartupRate,.01f,.5f,2.f);
    ImGui::TextDisabled("攻撃方向: 予備動作中は向きを固定し、振り始めに最後の入力方向へ向きます。");
    ImGui::DragFloat("振りの初速倍率",&r.SwingRate,.01f,.5f,2.f);
    ImGui::DragFloat("硬直動作の初速倍率",&r.RecoveryRate,.01f,.5f,2.f);
    ImGui::TextDisabled("区間終端と判定時刻を保つ速度カーブ。全体再生速度ではありません。");
    ImGui::DragFloat("イベント取得・回避反撃保持 [秒]",&r.InputBufferSec,.001f,0,.166f);
    if(hasNext){
        ImGui::DragFloat("コンボ事前入力保持 [秒]",&r.ComboBufferSec,.005f,0,.40f,"%.3f");
        if(ImGui::Button("コンボ保持を旧値0.133秒へ"))r.ComboBufferSec=.133f;
        ImGui::SameLine();if(ImGui::Button("コンボ保持0.250秒"))r.ComboBufferSec=.25f;
        ImGui::TextDisabled("受付前の押下を記憶する時間。受付開始と次段実行時刻は下の別規則です。");
    }else ImGui::TextDisabled("攻撃2はコンボの最終段です。");
    float& open=a.ComboInputStartRate;
    float& close=a.ComboInputEndRate;
    if(hasNext) {
        ImGui::TextDisabled("予約受付の比率は攻撃1と攻撃3で共通です。");
        ImGui::SliderFloat("コンボ予約開始（全体比）",&open,0,close-.01f);
        ImGui::SliderFloat("コンボ予約終了（全体比）",&close,open+.01f,1);
        ImGui::SliderFloat("次段実行開始（硬直比）",&r.ComboRecoveryOpen,.5f,1);
    }
    ImGui::SliderFloat("回避可能開始（硬直比）",&r.DodgeRecoveryOpen,.5f,1);
    ImGui::SliderFloat("移動可能開始（硬直比）",&r.MoveRecoveryOpen,.5f,1);
    const float baseStop=a.HitStopSec*(selected==3?a.ChargedHitStopMultiplier:selected==2?1.5f:selected==1?1.125f:1.f);
    float stop=baseStop*r.HitStopScale;
    if(ImGui::DragFloat("命中停止（秒）",&stop,.001f,0,.12f)) r.HitStopScale=baseStop>.0001f?stop/baseStop:0;
    auto& assist = a.Response[selected==3 ? 0 : selected];
    if(selected==3) ImGui::TextDisabled("開始時の踏み込み・旋回は攻撃1と共通。最大溜めの振り・硬直は独立。");
    ImGui::SliderFloat("追加踏み込み上限（ゲーム単位）",&assist.ForwardAssist,0,.4f);
    ImGui::SliderFloat("開始時の旋回上限（度）",&assist.TurnAssistDeg,0,25);
    ImGui::DragFloat("待機から攻撃 ブレンド秒",&a.IdleAttackBlendSec,.005f,0,.3f);
    ImGui::DragFloat("歩きから攻撃 ブレンド秒",&a.WalkAttackBlendSec,.005f,0,.3f);
    ImGui::DragFloat("走りから攻撃 ブレンド秒",&a.RunAttackBlendSec,.005f,0,.3f);
    ImGui::DragFloat("攻撃から待機 ブレンド秒",&a.AttackIdleBlendSec,.005f,0,.3f);
    ImGui::DragFloat("攻撃から回避 ブレンド秒",&a.AttackDodgeBlendSec,.005f,0,.3f);
    ImGui::PopItemWidth();
    const Player* previewPlayer=FindDebugPlayer();
    const float editedRecovery=previewPlayer?previewPlayer->GetAttackPreviewRecoverySeconds(attack,selected==3,startup):recovery;
    const float total=(std::max)(startup+active+editedRecovery,.001f);
    auto eventRate=[&](float sourceRate){return previewPlayer?previewPlayer->GetAttackPreviewEventSeconds(attack,selected==3,startup,sourceRate)/total:sourceRate;};
    ImGui::TextDisabled("設定の比率は元動作基準。下の図は読み込んだ区間編集を反映した実行時刻です。");
    const ImVec2 p=ImGui::GetCursorScreenPos(); const float width=(std::max)(ImGui::GetContentRegionAvail().x,100.f);
    auto* draw=ImGui::GetWindowDrawList();
    const float boundaries[]={0,startup/total,(startup+active)/total,1};
    const ImU32 colors[]={IM_COL32(160,120,40,255),IM_COL32(200,65,50,255),IM_COL32(70,110,160,255)};
    for(int i=0;i<3;++i) draw->AddRectFilled(ImVec2(p.x+width*boundaries[i],p.y),ImVec2(p.x+width*boundaries[i+1],p.y+22),colors[i]);
    if(hasNext) {
        draw->AddRectFilled(ImVec2(p.x+width*eventRate(open),p.y+26),ImVec2(p.x+width*eventRate(close),p.y+32),IM_COL32(80,210,100,255));
        draw->AddRectFilled(ImVec2(p.x+width*(std::max)(0.f,eventRate(open)-r.ComboBufferSec/total),p.y+35),ImVec2(p.x+width*eventRate(open),p.y+41),IM_COL32(200,180,60,255));
    }
    const float dodgeSourceRate=(startup+active+recovery*r.DodgeRecoveryOpen)/(std::max)(startup+active+recovery,.001f);
    draw->AddRectFilled(ImVec2(p.x+width*eventRate(dodgeSourceRate),p.y+44),ImVec2(p.x+width,p.y+50),IM_COL32(80,210,220,255));
    ImGui::Dummy(ImVec2(width,54));
    ImGui::TextWrapped("上段：予備動作 / 振り / 硬直　緑：コンボ予約　黄：先行入力　水色：回避可能");
    const auto& m=AttackResponseMetrics::current;
    auto metric=[](const char* label,double from,double to) { const double ms=AttackResponseMetrics::Ms(from,to); if(ms<0) ImGui::Text("%s：未発生",label); else ImGui::Text("%s：%.2f ms",label,ms); };
    ImGui::SeparatorText("直近の実測（HitStopを含む実時間）");
    ImGui::Text("計測対象：攻撃%d（設定選択とは独立）",m.step);
    metric("入力からAnimation開始",m.input,m.animation); metric("入力からActive開始",m.input,m.active);
    metric("入力から初命中",m.input,m.hit); metric("命中から硬直完了",m.hit,m.recoveryEnd);
    metric("命中から次攻撃受付解禁",m.hit,m.comboOpen); metric("命中から回避受付解禁",m.hit,m.dodgeOpen);
    ImGui::TextDisabled("受付解禁は時間条件のみ。スタミナ不足や被弾時は実行できません。");
    ImGui::TextDisabled("開始はCPUでのクリップ適用時点。画面表示までの遅延は含みません。空振りは未発生。");
}
