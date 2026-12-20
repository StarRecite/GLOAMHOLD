// Descriptions of the actual branches, not a second set of gameplay values.
inline void DecorateToggle(Field& p){
    // These thresholds are binary in their existing consumers, although the
    // old common catalog used a fractional drag widget for them.
    if(p.Key=="Torch.BloomEnabled" || p.Key=="Blood.Enabled" || p.Key=="Blood.BodyEnabled" || p.Key=="Blood.DebugDraw")p.Step=1;
    if(!p.IsToggle())return;
    p.Unit="ON=有効 / OFF=無効";
    if(p.Key=="Transition.Enabled")p.Label="画面切り替えの暗転を使う";
    if(p.Key=="Shadow.Enabled")p.Label="影を描画する";
    static const std::map<std::string,std::pair<std::string,std::string>> effects{
        {"Transition.Enabled",{"シーン切替時に暗転の演出を使います。","暗転の演出を省きます。シーンの切替自体は行います。"}},
        {"Torch.BloomEnabled",{"明るい部分を抽出して光のにじみを加えます。","ブルームによる光のにじみを加えません。光源自体は消えません。"}},
        {"Torch.DebugDraw",{"松明のライトの範囲を確認表示します。","範囲の確認表示を隠します。松明の照明は残ります。"}},
        {"Player.UseMainMotionSet",{"メインモデルで改良したモーション一式を使います。素材が必要です。","改良モーション一式への切替を行いません。再読込して比較してください。"}},
        {"Player.UseMainTurnMotions",{"条件が合う停止旋回で専用モーションを使います。","専用の停止旋回への切替を使いません。通常の旋回は残ります。"}},
        {"Player.ShowSwordModel",{"剣のモデルを表示します。","剣の見た目を隠します。攻撃判定を止める設定ではありません。"}},
        {"Player.UseAnimatedModel",{"ロード済みのアニメーション付きモデルを表示に使います。","アニメーション付きモデルの表示を使いません。代替描画は実行経路に依存します。"}},
        {"Action.Attack1ReverseArcDirection",{"攻撃1の代替円弧判定の振る方向を反転します。","代替円弧判定の標準の振る方向を使います。剣モデルの姿勢を反転する機能ではありません。"}},
        {"Action.AttackMotionBlurEnabled",{"攻撃中の剣の残像を表示します。","剣の残像を表示しません。命中判定は維持します。"}},
        {"Light.PlayerFillEnabled",{"プレイヤーを見やすくする補助光を使います。","補助光を加えません。松明や既存の照明は残ります。"}},
        {"Shadow.Enabled",{"既存のシャドウマップによる影を描きます。","その影を描きません。AOなど別方式の暗がりは独立です。"}},
        {"Shadow.StageCasterEnabled",{"ステージを影を落とす対象に含めます。","ステージから落ちる影を省きます。人物の影は別設定です。"}},
        {"Shadow.TorchCharacterShadowEnabled",{"条件を満たす松明から人物の影を作ります。","松明による人物の影を省きます。平行光の影とは別です。"}},
        {"Shadow.TorchCharacterShadowDebugDraw",{"松明の人物影の確認表示を出します。","確認表示を隠します。影そのものの切替ではありません。"}},
        {"Shadow.PcfEnabled",{"影の境界を複数サンプルで柔らかくします。","影の境界をぼかさず表示します。影そのものは残ります。"}},
        {"Camera.CollisionEnabled",{"カメラと壁の干渉を解決します。壁通過の設定にも従います。","このカメラ干渉処理を使いません。壁透過の設定とは別です。"}},
        {"Camera.WallFadeEnabled",{"プレイヤーの視界を遮る壁を薄くします。","この壁の透過を使いません。壁の衝突形状は変えません。"}},
        {"Camera.WallPassThroughEnabled",{"カメラの壁通過を許可する解決方法を使います。","壁通過を許可しません。干渉処理が有効なら壁の手前へ補正します。"}},
        {"Controller.InvertCameraY",{"コントローラーの視点の上下を反転します。","標準の視点上下操作を使います。"}},
        {"Animation.Attack1FullBodyEnabled",{"対応するモデルの攻撃1へ全身補正を加えます。","その全身補正を加えません。元のモーションは残ります。"}},
        {"Animation.ChargeDrawbackEnabled",{"対応するモデルの溜め動作に引き込みの補正を加えます。","引き込みの補正を加えません。元のモーション自体は変更しません。"}},
        {"Animation.UseLocomotionBlendSpace",{"対応する移動で方向別の歩行姿勢を混ぜます。","その方向別ブレンドを使いません。モデル側の対応条件を確認してください。"}},
        {"Grounding.Enabled",{"足の接地条件に応じて地面へ姿勢を補正します。","通常の足の接地補正を使いません。攻撃後の支持足補正は別設定です。"}},
        {"Grounding.RecoveryPlant",{"対応する攻撃後の接続で支持足を残す補正を使います。","その支持足保持を使いません。通常の接地補正は別設定です。"}},
        {"Defense.Enabled",{"入力と正面・時間条件に従ってガードとパリィを判定します。","ガードとパリィの防御判定を使いません。"}},
        {"WeaponContact.WallsEnabled",{"剣と壁の接触を判定します。関連する反応の前提です。","剣と壁の接触判定を省きます。人物への命中判定とは別です。"}},
        {"WeaponContact.SparksEnabled",{"剣の接触時に火花を表示します。接触条件が必要です。","火花を表示しません。接触や防御の判定は別設定です。"}},
        {"WeaponContact.ArmIKEnabled",{"剣が壁に触れた際に腕の姿勢を補正します。","その腕の補正を行いません。接触判定は別設定です。"}},
        {"WeaponContact.ReverseEnabled",{"剣が壁に触れた攻撃を引き戻す反応を使います。","その引き戻し反応を使いません。火花は別設定です。"}},
        {"Blood.Enabled",{"命中・撃破に応じて血滴と血痕の演出を使います。","血の演出を止めます。表示中の血が消える場合があり、ONで過去の血は復元しません。"}},
        {"Blood.BodyEnabled",{"命中した人物の表面に血痕を付けます。","人物の血痕を使いません。既存の人物血痕は消えます。地形の血は別です。"}},
        {"Blood.DebugDraw",{"血滴の接触や接触面の法線を確認表示します。","血の確認表示を隠します。血の演出自体は残ります。"}},
        {"Title.Enabled",{"モデルを配置したタイトル演出を使います。","そのタイトル演出を使いません。実際の切替はタイトル画面で確認してください。"}},
        {"Title.ResultEnabled",{"クリア後の結果演出を使います。","そのクリア演出を省きます。クリア判定を無効にする設定ではありません。"}}
    };
    if(auto it=effects.find(p.Key);it!=effects.end()){p.OnEffect=it->second.first;p.OffEffect=it->second.second;return;}
    if(p.Key.ends_with("HearingOcclusionEnabled")){p.OnEffect="敵が音を聞く判定で壁による遮りを考慮します。";p.OffEffect="音の遮りを考慮しません。聴覚そのものは別の条件で働きます。";}
    else if(p.Key.ends_with("AttackVariationEnabled")){p.OnEffect="敵が条件と重みに従って攻撃を使い分けます。";p.OffEffect="攻撃の使い分けを使いません。基本の攻撃処理は残ります。";}
    else if(p.Key.ends_with(".Enabled") && (p.Key.starts_with("EnemyAttackProfile.") || p.Key.starts_with("Boss.AttackProfile."))){p.OnEffect="この攻撃を選択候補に含めます。距離・重み・再攻撃間隔などの条件も必要です。";p.OffEffect="この攻撃を選択候補から外します。進行中の動作をその場で止める操作ではありません。";}
    else if(p.Key.starts_with("ModelPbr.")){p.OnEffect="この対象の粗さ・金属度・環境光の基礎補正を使います。";p.OffEffect="その基礎補正を使いません。別のPBR材質・照明の設定は独立です。";}
    else if(p.Key.starts_with("Pbr.")){
        const auto start=p.Key.find('.',4)+1;const auto feature=p.Key.substr(start,p.Key.rfind('.')-start);
        static const std::map<std::string,std::pair<std::string,std::string>> rendering{
            {"Enabled",{"この画面で拡張PBRの描画を使います。","拡張PBRを外し、プレイヤー・敵・剣も従来のライトによる描画へ切り替えます。"}},
            {"OverrideLighting",{"この画面のPBRライト設定で既存ライトを上書きします。","既存ライトをこの設定で上書きせず、従来の照明を使います。"}},
            {"RimEnabled",{"キャラクターの輪郭光を加えます。対象別スイッチ・強さも必要です。","キャラクターの輪郭光を加えません。通常の照明は残ります。"}},
            {"RimPlayerEnabled",{"輪郭光全体がONならプレイヤーへ輪郭光を加えます。","プレイヤーの輪郭光だけを外します。"}},
            {"RimEnemyEnabled",{"輪郭光全体がONなら敵へ輪郭光を加えます。","敵の輪郭光だけを外します。"}},
            {"RimSwordEnabled",{"輪郭光全体がONなら剣へ輪郭光を加えます。","剣の輪郭光だけを外します。"}},
            {"Grading",{"露出・トーンマッピング・色調の調整を適用します。","この色調補正を適用しません。光源の強さ自体は変えません。"}},
            {"SSR",{"画面内の不透明な面を使った反射を加えます。","画面空間の反射を加えません。環境マップなどの反射は別です。"}},
            {"Fog",{"遠い場所ほど霧の色へ近づけます。","この距離による霧を加えません。"}}
        };
        if(auto it=rendering.find(feature);it!=rendering.end()){p.OnEffect=it->second.first;p.OffEffect=it->second.second;}
    }
    // If a future switch has no reviewed description, state this explicitly.
    if(p.OnEffect.empty()){p.OnEffect="この機能を有効にします。具体的な効果は下の項目説明を確認してください。";p.OffEffect="この機能を無効にします。関連機能との違いは項目説明を確認してください。";}
}
