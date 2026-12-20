// Included in PlannerTuning. UI metadata only; no gameplay values are changed here.
inline void Decorate(Field& p)
{
    const auto has=[&](std::string_view token){return p.Key.find(token)!=std::string::npos;};
    p.Category=has("Enemy") || p.Key.starts_with("Boss.")?"敵":
        p.Key.starts_with("Camera.")?"カメラ":p.Key.starts_with("Audio.")?"サウンド":
        p.Key.starts_with("Light.") || p.Key.starts_with("Shadow.") || has("Torch.")?"描画":
        p.Key.starts_with("Controller.")?"入力":p.Key.starts_with("Animation.")?"アニメーション":
        p.Key.starts_with("Player.") || p.Key.starts_with("BodyContact.")?"移動":"戦闘";
    p.Workshop=p.Category=="アニメーション" || p.Key.starts_with("AnimationPhase.") || p.Key.starts_with("AttackResponse.") ||
        (p.Key.starts_with("Action.") && (has("Anticipation") || has("Windup") || has("HoldSec") || has("ActiveSec") ||
         has("RecoverySec") || has("Combo") || has("HitStart") || has("HitEnd") || has("MoveDistance") || has("Invincible"))) ||
        p.Key=="Audio.DodgeSeNormalizedTime";
    if(p.Key.starts_with("Grounding.")){p.Category="アニメーション";p.Workshop=true;}
    if(p.Key.starts_with("AttackHitbox.")){p.Category="戦闘";p.Workshop=true;}
    if(p.Key.starts_with("ModelPbr."))p.Category="描画";
    if(p.Key=="Defense.ParryCueSec" || p.Key=="Defense.ParryBlendSec" || p.Key=="WeaponContact.RecoilSec" || p.Key=="WeaponContact.ReverseSec"){p.Workshop=true;p.Category="アニメーション";}
    p.Target=p.Category=="敵"?(p.Key.starts_with("Boss.")?"本編のボス（通常敵には影響しません）":"本編の通常敵（ボスは別設定）"):
        p.Category=="描画"?"本編の照明・描画（タイトル専用照明は別画面）":
        p.Workshop?"本編プレイヤー共通。採用モデル・動作によって使用条件が異なります":"本編・共通設定";
    p.Timing=p.Workshop?"次のアクションから。工房の単体再生は元クリップ時間で確認":"現在の本編へ反映（生成・初期化時に読む値は次のシーンから）";
    p.Unit=has("Sec") || has("Seconds") || has("Time") && !has("Normalized")?"秒":
        has("Deg") || has("Angle")?"度":has("Frames")?"フレーム（60 fps換算）":
        has("Speed")?"倍率または距離/秒（項目説明を参照）":has("Distance") || has("Range") || has("Radius") || has("Height")?"ゲーム距離":
        has("Rate") || has("Ratio") || has("Normalized")?"割合（0～1）":"係数（無単位）";
    p.Help="表示範囲内で調整します。増減の結果は対象画面で確認してください。詳細設定の使用条件も確認してください。";
    if(has("Blend") || has("CrossFade"))p.Help="大きくすると姿勢の切替が長く滑らかに、小さくすると素早く切り替わります。接続設定がある組合せでは個別の接続を優先します。";
    else if(has("Anticipation") || has("Windup") || has("RaiseSec"))p.Help="大きくすると振りかぶりが長くなり、攻撃の発生が遅くなります。振る区間・振り終わりとは別です。";
    else if(has("Recovery"))p.Help="大きくすると動作後の待ちが長くなります。入力で抜けられる条件や、最低硬直・保存した接続の影響を受けます。";
    else if(has("Speed"))p.Help="大きくすると速く、小さくすると遅くなります。再生倍率と実際の移動速度は別項目です。モデル別の速度設定・時間区間がある場合はそちらの条件も確認してください。";
    else if(has("Damage"))p.Help="大きくすると命中時に減らすHPが増えます。攻撃判定の範囲・発生時間やパリィ追撃倍率とは別です。";
    else if(has("MaxHp"))p.Help="大きくすると耐えられるダメージが増えます。生成済みの個体は作り直して確認してください。";
    else if(has("Intensity") || has("Brightness"))p.Help="大きくすると明るく、小さくすると暗くなります。照射範囲・露出・材質の設定にも影響されます。";
    else if(has("Distance") || has("Range") || has("Radius"))p.Help="大きくすると対象になる距離・範囲が広がり、小さくすると狭まります。ゲーム内の距離単位です。";
    else if(has("Start") || has("End"))p.Help="開始を増やすと遅い位置から、終了を減らすと早い位置までを使います。開始は終了以下にします。割合の場合は0が先頭、1が末尾です。";
    static const std::map<std::string,std::string> labels{
        {"AttackResponse.IdleAttackBlendSec","待機から攻撃へつなぐ時間"},{"AttackResponse.WalkAttackBlendSec","歩行から攻撃へつなぐ時間"},
        {"AttackResponse.RunAttackBlendSec","走行から攻撃へつなぐ時間"},{"AttackResponse.AttackIdleBlendSec","攻撃後から待機へ戻る時間"},
        {"AttackResponse.AttackDodgeBlendSec","攻撃から回避へつなぐ時間"},{"Player.MoveSpeed","旧移動速度（互換用）"},
        {"Torch.DebugDraw","松明の範囲を表示"},{"Player.WalkAcceleration","歩き始めの加速"},{"Player.RunAcceleration","走り始めの加速"},
        {"Player.WalkDeceleration","歩きを止める減速"},{"Player.RunDeceleration","走りを止める減速"},
        {"Player.StartInitialAccelerationScale","動き出しの加速倍率"},{"Player.StartHighSpeedAccelerationScale","高速域の加速倍率"},
        {"Player.StopHighSpeedDecelerationScale","高速域の停止減速倍率"},{"Player.StopLowSpeedDecelerationScale","停止直前の減速倍率"},
        {"Player.RunAnimationEnterSpeedRatio","走りモーションへ切り替える速度割合"},{"Player.RunAnimationExitSpeedRatio","歩きモーションへ戻す速度割合"},
        {"Player.StopSpeedThreshold","停止とみなす速度"},{"Player.TurnSpeed","旧旋回速度（互換用）"},
        {"Player.AttackFacingTurnSpeed","旧攻撃中の旋回速度（互換用）"},{"Player.DirectionChangeInertia","方向変更時に残す慣性"},
        {"Player.DirectionChangeDecelerationScale","方向変更時の減速倍率"},{"Player.RunCurveTurnResponsiveness","曲がり走りの追従率"},
        {"Player.ReverseTurnEnterAngleDeg","反転を始める角度"},{"Player.ReverseTurnExitAngleDeg","反転を終える角度"},
        {"Player.ReverseTurnDecelerationScale","反転中の減速倍率"},{"Player.ReverseTurnReleaseSpeedRatio","反転を解く速度割合"},
        {"Player.ReverseTurnSpeedScale","反転中の速度倍率"},{"Player.UseTemporaryPlayerModel","プレイヤーの表示モデル"},
        {"Player.UseMainMotionSet","メインモデルの改良モーションを使う"},{"Player.UseMainTurnMotions","専用の停止旋回モーションを使う"},
        {"Player.ShowSwordModel","剣の見た目を表示"},{"Action.AttackAnticipationSec","旧攻撃の予備時間（互換用）"},
        {"Action.Attack1HoldSec","旧攻撃1の保持時間（互換用）"},{"Action.Attack1WindupSec","旧攻撃1の振りかぶり時間（互換用）"},
        {"Action.Combo1TransitionRate","1段目から切り替える位置"},{"Action.Combo2InputStartRate","2段目で次の攻撃入力を受け付け始める位置"},
        {"Action.Combo2InputEndRate","2段目で次の攻撃入力を受け付け終える位置"},{"Action.Combo2TransitionRate","2段目から切り替える位置"},
        {"Action.AttackRange","剣が届く基準距離"},{"Action.AttackRadius","剣の判定の太さ"},
        {"Action.AttackMotionBlurEnabled","攻撃の残像を表示"},{"Action.ImpactShakeMaxSec","命中時の画面揺れの最大時間"},
        {"Action.EnemyMaxConcurrentAttackIntents","同時に攻撃を狙う敵の上限"},{"Action.EnemyAttackVisualDirectionAlignment","敵の見た目と攻撃方向を合わせる"},
        {"Action.EnemyAttackVariationEnabled","敵が攻撃を使い分ける"},{"Player.AnimationSourceMode","採用するモーション素材セット"},
        {"Light.PlayerFillEnabled","プレイヤーを照らす補助光を使う"},{"Shadow.StageCasterEnabled","ステージの影を描く"},
        {"Shadow.TorchCharacterShadowEnabled","松明による人物の影を描く"},{"Shadow.TorchCharacterShadowReceiverDarkening","松明の影の床を暗くする"},
        {"Shadow.TorchCharacterShadowDebugDraw","松明の影の確認表示"},{"Shadow.MapSize","影を計算する画像の解像度"},
        {"Shadow.PcfEnabled","影の輪郭を柔らかくする"},{"Camera.MouseSensitivity","マウス視点の感度"},
        {"Camera.CollisionEnabled","カメラを壁の手前に止める"},{"Camera.WallFadeEnabled","視界を遮る壁を透かす"},
        {"Camera.WallPassThroughEnabled","カメラの壁通過を許可"},{"Controller.InvertCameraY","視点の上下を反転"},
        {"Animation.JumpSpeed","ジャンプの再生倍率"},{"Animation.JumpPrepareSec","ジャンプの踏み切り時間"},
        {"Animation.JumpLandingSec","ジャンプの着地時間"},{"Animation.JumpBlendSec","ジャンプへの接続時間"},
        {"Animation.Attack1HoldStartNormalizedTime","溜め姿勢の先頭位置"},{"Animation.Attack1HoldEndNormalizedTime","溜め姿勢の末尾位置"},
        {"Animation.Attack1HoldPlaybackSpeed","溜め保持中の再生倍率"},{"Animation.Attack1RaiseDecelStart","振りかぶりを減速し始める位置"},
        {"Animation.Attack1RaiseDecelStrength","振りかぶり終端の減速量"},{"Animation.Attack1FullBodyEnabled","攻撃1の全身補正を使う"},
        {"Animation.Attack1ChargeTwistDeg","溜め中の胴体のひねり"},{"Animation.Attack1ReleaseTwistDeg","解放時の胴体のひねり"},
        {"Animation.Attack1TwistReleaseRate","ひねりを戻す位置"},{"Animation.Attack1StepStartRate","踏み出しの開始位置"},
        {"Animation.Attack1StepPlantRate","踏み出した足の接地位置"},{"Animation.Attack1StepLead","踏み出す距離の補正"},
        {"Animation.Attack1StepLift","踏み出す足の持ち上げ量"},{"Animation.Attack1HipShift","攻撃中の腰の横移動"},
        {"Animation.Attack1PelvisHeight","攻撃中の腰の高さ"},{"Animation.Attack1LeftSupportEnd","左の支持足を保つ終了位置"},
        {"Animation.Attack1LowerBodyRevision","攻撃1の下半身補正方式"},{"Animation.ChargeDrawbackEnabled","溜めの引き動作を使う"},
        {"Animation.ChargeDrawbackStrength","溜めの引き動作の強さ"},{"Animation.ChargeDrawbackCurve","引き動作の緩急"},
        {"Animation.ChargeDrawbackReleaseSec","引いた姿勢を解放する時間"},{"Animation.Attack2Speed","攻撃2素材の再生倍率（3段目）"},
        {"Animation.Attack3Speed","攻撃3素材の再生倍率（2段目）"},{"Animation.CrossFadeMethod","全体の姿勢のつなぎ方"},
        {"Animation.Timeline.MinimumRecoverySec","区間を削った後も残す最低硬直"},{"Animation.Attack1To2BlendSec","攻撃2素材へ入る共通接続時間（3段目）"},
        {"Animation.Attack2To3BlendSec","攻撃3素材へ入る共通接続時間（2段目）"},
        {"Animation.Attack3To2VisualBlendSec","コンボ2段目から3段目への見た目の接続時間"}
    };
    if(auto found=labels.find(p.Key);found!=labels.end())p.Label=found->second;
    if(p.Label==p.Key){
        static const std::map<std::string,std::string> rest{
            {"DungeonTorch.MountAlong","松明を壁に沿ってずらす距離"},{"DungeonTorch.MountHeight","松明を取り付ける高さ"},
            {"DungeonTorch.MountDepth","松明を壁から離す距離"},{"DungeonTorch.PitchDeg","松明の上下の傾き"},
            {"DungeonTorch.YawDeg","松明の左右の向き"},{"DungeonTorch.RollDeg","松明の横の傾き"},
            {"Animation.JumpTakeOffNormalizedTime","ジャンプで地面を離れる位置"},{"Animation.JumpLandingNormalizedTime","ジャンプで地面に着く位置"}};
        if(auto it=rest.find(p.Key);it!=rest.end())p.Label=it->second;
        const char* component=has("Red") || p.Key.ends_with("R")?"赤":has("Green") || p.Key.ends_with("G")?"緑":"青";
        if(has("LightRed") || has("LightGreen") || has("LightBlue"))p.Label=std::string("松明の光の色 / ")+component;
        else if(has("PlayerFillColor"))p.Label=std::string("プレイヤー補助光の色 / ")+component;
        else if(has(".Diffuse"))p.Label=std::string("直接光の色 / ")+component;
        else if(has(".Ambient"))p.Label=std::string("環境光の色 / ")+component;
        else if(has(".Clear"))p.Label=std::string("背景の色 / ")+component;
        else if(has(".Direction"))p.Label=std::string("平行光の方向 / ")+p.Key.back();
    }
    if(p.Key.starts_with("AttackResponse.") && p.Key.find(".Attack")!=std::string::npos || p.Key.starts_with("AttackResponse.Charge.")){
        const auto suffix=p.Key.substr(p.Key.rfind('.')+1);
        static const std::map<std::string,std::string> response{
            {"StartupRate","振りかぶりの緩急"},{"SwingRate","振る区間の緩急"},{"RecoveryRate","振り終わりの緩急"},
            {"InputBufferSec","入力を先に受け付ける時間"},{"ComboBufferSec","次の攻撃入力を先に保留する時間"},
            {"ComboRecoveryOpen","振り終わりから次段へ抜けられる位置"},{"DodgeRecoveryOpen","振り終わりから回避へ抜けられる位置"},
            {"MoveRecoveryOpen","振り終わりから移動へ抜けられる位置"},{"HitStopScale","命中停止の倍率"},
            {"CameraShakeScale","画面揺れの倍率"},{"ForwardAssist","敵へ近づく補助距離"},
            {"TurnAssistDeg","敵へ向きを補助する最大角度"},{"DirectionSteerEndRate","旧・攻撃方向の受付終了（互換用）"}};
        if(auto it=response.find(suffix);it!=response.end())p.Label=(has("Charge")?"溜め攻撃 / ":has("Attack1.")?"1段目 / ":has("Attack3.")?"2段目 / ":"3段目 / ")+it->second;
        p.Unit=has("Sec")?"秒":has("Deg")?"度":has("Open") || has("EndRate")?"振り終わりの割合（0～1）":"倍率";
        if(has("BufferSec")){
            p.Minimum=0;p.Maximum=.4f;p.Step=.005f;p.Basic=true;
            p.Help="大きくすると受付前の入力を長く覚え、小さくすると受付時刻に近い入力だけを拾います。コンボ入力を受け付ける開始・終了位置とは別です。";
        }
    }
    if(p.Minimum<=-100000){
        p.Minimum=0;p.Maximum=10;p.Step=.01f;
        if(p.Unit=="割合（0～1）"){p.Maximum=1;p.Step=.005f;}
        if(p.Unit=="度"){p.Minimum=-180;p.Maximum=180;p.Step=.5f;}
        if(p.Unit=="ゲーム距離"){p.Maximum=150;p.Step=.05f;}
        if(has("TwistDeg")){p.Minimum=-90;p.Maximum=90;}
        if(has("Windup") || has("Blend") || has("Sec")){p.Maximum=2;}
        if(has("Acceleration") || has("Deceleration")){p.Maximum=200;p.Step=.1f;}
        if(has("Curve")){p.Minimum=.1f;p.Maximum=8;}
        if(has("Enabled") || has("UseMain") || has("DebugDraw") || has("ShowSword") || has("Invert") || has("Pcf")){p.Maximum=1;p.Step=1;}
        if(has("Method")){p.Maximum=2;p.Step=1;}
        if(has("AnimationSourceMode")){p.Maximum=2;p.Step=1;}
        if(has("UseTemporaryPlayerModel")){p.Maximum=2;p.Step=1;}
        if(has("MapSize")){p.Minimum=256;p.Maximum=8192;p.Step=256;}
    }
    p.Basic=p.Key=="Player.WalkSpeed" || p.Key=="Player.RunSpeed" || p.Key=="Action.MaxHp" ||
        has("MaxHp") || p.Key.ends_with(".Damage") || p.Key=="Camera.WallOpacity" || has("Attack1RaiseSec") ||
        has("Attack1ChargeSec") || has("Attack1ActiveSec") || has("Attack1RecoverySec") || has("LocomotionBlendSec");
    if(p.Key=="Player.WalkSpeed" || p.Key=="Player.RunSpeed"){p.Unit="ゲーム距離/秒";p.Basic=true;}
    if(p.Category=="サウンド" && (has("Volume") || has("Pitch")))p.Basic=true;
    if(p.Category=="入力" && (has("DeadZone") || has("InvertCameraY") || has("RumblePower")))p.Basic=true;
    if(has("PlaybackSpeed") || p.Key.starts_with("Animation.") && has("Speed"))p.Unit="倍率";
    if(has("Enabled") || has("UseMain") || has("DebugDraw") || has("ShowSword") || has("PcfEnabled") || has("InvertCameraY"))p.Unit="0=無効 / 1=有効";
    if(p.Key=="Camera.WallOpacity")p.Help="大きくすると透過中の壁が濃く、小さくすると薄くなります。壁の透過が有効な本編で確認してください。";
    if(p.Key=="Action.EnemyAttackLateralBonus"){
        p.Target="本編の通常敵とボスの攻撃。プレイヤーの攻撃には影響しません";
        p.Help="大きくすると剣の軌跡や攻撃方向から横に少し外れたプレイヤーにも届きます。壁越しの判定は従来どおり遮ります。";
        p.Unit="ゲーム距離";p.Basic=true;
    }
    if(p.Key=="Action.SharedAttackForwardBonus"){
        p.Target="本編のプレイヤー・通常敵・ボスの攻撃";
        p.Help="大きくすると攻撃方向の奥へ少し届きます。モーションや踏み込み距離は変えません。";
        p.Unit="ゲーム距離";p.Basic=true;
    }
    if((p.Key.starts_with("EnemyAttackProfile.") || p.Key.starts_with("Boss.AttackProfile.")) &&
        (has("WindupSec") || has("ActiveSec") || has("RecoverySec") || has("Damage") ||
         has("Range") || has("AngleDeg") || has("HitWindow") || has("DirectionLockRate") || has("LungeDistance"))){
        p.Workshop=true;
        p.Timing="次の攻撃から本編へ反映。工房の単体再生は攻撃判定とダメージを再現しません";
        if(has("WindupSec"))p.Help="増やすと振りかぶりが長く、攻撃の発生が遅くなります。保存したモーション区間の速度も掛かります。";
        else if(has("ActiveSec"))p.Help="増やすと振る区間と攻撃判定の時間が長くなります。保存したモーション区間の速度も掛かります。";
        else if(has("RecoverySec"))p.Help="増やすと攻撃後の硬直が長くなります。保存したモーション区間の速度も掛かります。";
        else if(has("Damage"))p.Help="増やすとこの攻撃が命中したときのHP減少量が増えます。工房の単体再生ではダメージを表示しません。";
    }
    if(has("Combo") && has("Input"))p.Help="攻撃全体の進行割合で次の攻撃を受け付ける区間を指定します。開始を早めると早い入力を拾い、終了を遅らせると遅い入力を拾います。入力を先に保留する秒数とは別です。";
    if(p.Key=="Player.UseTemporaryPlayerModel" || p.Key=="Player.UseMainMotionSet" || p.Key=="Player.AnimationSourceMode" || p.Key=="Shadow.MapSize")p.Timing="モデル・シーンの再読込が必要";
    if(p.Key=="Animation.CrossFadeMethod"){p.Minimum=0;p.Maximum=4;p.Step=1;p.Unit="方式（0～4）";}
    if(p.Key=="Animation.Attack3To2VisualBlendSec"){p.Minimum=-1;p.Maximum=.5f;p.Help+=" -1は従来の共通接続時間を使用します。";}
    if(p.Key=="Player.MoveSpeed" || p.Key=="Player.TurnSpeed" || p.Key=="Player.AttackFacingTurnSpeed" ||
       p.Key=="Action.AttackAnticipationSec" || p.Key=="Action.Attack1HoldSec" || p.Key=="Action.Attack1WindupSec" || has("DirectionSteerEndRate") || p.Key.starts_with("AnimationPhase.Step."))
        p.Disabled="互換保存用の項目です。現在のプレイヤー処理からの参照はありません。現在の段別時間・振り向き制御を使用してください。";
    if(p.Key.starts_with("AnimationPhase.")){p.Category="アニメーション";p.Unit=has("End")?"元モーションの割合（0～1）":"緩急の係数";p.Timing="次のアクションから。区間境界は元モーション上の位置です";}
    if(p.Label.find("[秒]")!=std::string::npos || p.Label.find("時間")!=std::string::npos)p.Unit="秒";
    if(p.Label.find("音量")!=std::string::npos)p.Unit="倍率（0で無音）";
    if(p.Label.find("角度")!=std::string::npos)p.Unit="度";
    if(p.Key=="Action.Attack1ChargeSec" || p.Key=="Action.AttackActiveSec" || p.Key=="Action.AttackRecoverySec")p.Basic=true;
    if(p.Key.starts_with("Grounding.")){p.Unit=p.Maximum<=1?"割合（0～1）":"ゲーム距離";p.Timing="次のアクションから。足の接地条件が成立する区間のみ";}
    if(p.Toggle)p.Unit="有効 / 無効";
    if(p.Key.starts_with("Animation.Transition.")){p.Unit="方式（-1～4）";p.Help="-1:全体に従う、0:旧頂点補間、1:姿勢補間、2:速度を引き継ぐ、3:接地優先、4:次の動作の姿勢差を解消。個別接続設定がある場合はそちらを優先します。";}
    if(p.Label.find("の色 /")!=std::string::npos){p.Minimum=0;p.Maximum=1;p.Step=.01f;p.Unit="色の成分（0～1）";p.Help="赤・緑・青を組み合わせて色を調整します。明るさの倍率や照射範囲とは別です。";}
    if(p.Key.starts_with("Light.Direction")){p.Minimum=-1;p.Maximum=1;p.Step=.01f;p.Unit="方向ベクトルの成分";p.Help="光が向かう方向です。3成分がすべて0になる組合せは使わないでください。";}
    if(p.Key=="Defense.CounterCost" || p.Key=="Defense.CounterWindowSec" || p.Key=="Defense.EnemyStunSec")p.Disabled="旧ガード反撃用の互換値です。現行のパリィ追撃には使いません。";
    if(p.Key.starts_with("AttackHitbox.")){
        p.Help="振る区間内の命中窓と剣の判定の太さは実モデルにも適用します。代替判定の形状は剣の実モデルを取得できない経路だけで使用します。";
        p.Unit=has("Window")?"振る区間の割合（0～1）":has("Deg")?"度":"ゲーム距離";
    }
    if(p.Key.ends_with("InputBufferSec"))p.Maximum=.166f;
    if(p.Key.starts_with("AttackResponse.") && (has("StartupRate") || has("SwingRate") || has("RecoveryRate")))p.Help="1を基準に大きくすると区間の前半が速く、後半が緩やかになります。区間全体の秒数を変える項目とは別です。";
    if(has("Stamina") || has("Cost"))p.Unit="スタミナ量";
    if(has("Damage") || has("MaxHp"))p.Unit="HP";
    if(has("Scale") || has("Multiplier") || has("ModelScale"))p.Unit="倍率";
    if(has("TurnSpeed") || has("FacingSpeed"))p.Unit="ラジアン/秒";
    if(has("Count") || has("MaxLights") || has("MaxConcurrent")){p.Unit="個・体";p.Step=1;p.Format="%.0f";}
    if(has("MapSize"))p.Unit="ピクセル（影画像の一辺）";
    const auto open=p.Label.find('['),close=p.Label.find(']');
    if(open!=std::string::npos && close>open)p.Unit=p.Label.substr(open+1,close-open-1);
    if(p.Key=="Animation.CrossFadeMethod")p.Help="0:旧頂点補間、1:姿勢補間、2:速度を引き継ぐ、3:接地優先、4:次の動作の姿勢差を解消。組合せ別のつなぎ方が設定されているときは個別値を優先します。";
    if(p.Key=="Player.UseTemporaryPlayerModel")p.Help="0:メインモデル、1:旧仮Hunter、2:Hunter v02。次のステージ開始で読み込みます。姿勢データはモデルごとに別です。";
    if(p.Key=="Player.AnimationSourceMode")p.Help="0:現在のモーション、1:10月10日の保存モーション。モデルの再読込が必要です。追加した防御・後退の動作は保持します。";
    if(p.Key=="Animation.Attack1ChargeTwistDeg"){
        p.Help="溜めで腕を引く量に合わせて胴体をひねります。継承モーションは足・腰を動かさず背骨へ追加し、追加分は左右12度以内です。通常の全身補正が使われる場合は二重に加えません。0でひねりをなくせます。";
        p.Target="対応するプレイヤーのAttack01。継承モーションを含み、固定の履歴比較・補正焼き込み済みの素材は除きます";
    }
    if(p.Key.starts_with("ModelPbr.")){p.Category="描画";p.Target="本編・タイトルで同じモデルに共通する基礎材質。敵は通常敵・ボス共通。画面専用の照明とは別です";}
    if(p.Key=="Defense.ParryRiseDelaySec"){
        p.Category="戦闘";p.Target="本編でパリィされた敵（通常敵とボス）";
        p.Timing="通常敵は現在の膝つきに反映。ボスは次のパリィから反映";
        p.Help="大きくすると敵の起き上がりが遅くなり、近距離で専用攻撃①を出せる猶予が長くなります。自動攻撃②の再生が終わってから、新しく攻撃を押してください。";
    }
    if(p.Key.starts_with("Camera.RiposteCamera")){
        p.Category="カメラ";p.Target="本編の致命攻撃。通常のカメラとタイトルには影響しません";
        p.Timing="現在の致命攻撃カメラへ即時反映";
        if(has("Distance"))p.Help="小さくすると敵の肩へ近づき、上半身が大きく映ります。大きくすると引いた画角になります。";
        else if(has("Orbit"))p.Help="正で敵の右肩側、負で左肩側へ回り込みます。角度を大きくすると側面寄りになります。";
        else if(has("Blend"))p.Help="大きくすると寄り・戻りがゆっくり、小さくすると素早くなります。";
        else p.Help="カメラ位置・注視点の高さを変えます。上げると上半身を高い位置から映します。";
    }
}

inline std::string DisabledReason(const Field& p,int model=-1)
{
    if(!p.Disabled.empty())return p.Disabled;
    if(p.Key=="Animation.Attack1ChargeTwistDeg" && GameTuning::Animation().ChargeDrawbackEnabled<.5f && GameTuning::Animation().Attack1FullBodyEnabled<.5f)
        return "腕の引き込みと全身補正が両方OFFです。対応する補正を有効にしてから調整してください。";
    if(p.Key.starts_with("Grounding.") && p.Key!="Grounding.Enabled" && p.Key!="Grounding.RecoveryPlant" &&
       !PlayerGrounding::Settings().Enabled && !PlayerGrounding::Settings().RecoveryPlant)return "接地補正と支持足補正が両方無効です。先に対応する補正を有効にしてください。";
    const bool body=p.Key.find("Attack1Step")!=std::string::npos || p.Key.find("Attack1Hip")!=std::string::npos ||
        p.Key.find("Attack1Pelvis")!=std::string::npos ||
        p.Key.find("Attack1ReleaseTwist")!=std::string::npos || p.Key.find("Attack1LeftSupport")!=std::string::npos;
    if(body && model>0)return "この補正はメインモデル用です。選択したモデルには適用されません。";
    if(body && GameTuning::Animation().Attack1FullBodyEnabled<.5f)return "攻撃1の全身補正が無効です。保存済みの値は保持しています。";
    return {};
}
