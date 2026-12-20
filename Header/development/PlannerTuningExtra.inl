// Structured values saved by helper functions rather than literal WriteFloat calls.
auto extra=[&](std::string key,std::string label,float& value,float def,float lo,float hi,float step=.01f){entries.push_back({std::move(key),std::move(label),&value,def,step,lo,hi,"%.3f"});};
auto& defense=PlayerDefense::Settings();const PlayerDefense::Tuning dd{};
toggle("Defense.Enabled","ガードとパリィを有効にする",defense.Enabled,dd.Enabled);
#define DEF(member,key,label,lo,hi) extra("Defense." key,label,defense.member,dd.member,lo,hi)
DEF(JustWindow,"JustWindowSec","パリィ成功を受け付ける時間",0,.5f);DEF(RearmSec,"RearmSec","パリィを再度狙えるまでの時間",0,2);
DEF(BlockCost,"BlockCost","ガード成功時のスタミナ消費",0,100);DEF(JustCost,"JustCost","パリィ成功時のスタミナ消費",0,100);
DEF(ChipRatio,"ChipRatio","ガード時に受けるダメージ割合",0,1);DEF(FrontDot,"FrontDot","正面の防御範囲（方向の内積）",-1,1);
DEF(CounterCost,"CounterCost","旧反撃のスタミナ消費（互換用）",0,100);DEF(EnemyStunSec,"EnemyStunSec","旧ガードの怯み時間（互換用）",0,3);
DEF(CounterWindowSec,"CounterWindowSec","旧反撃の受付時間（互換用）",0,3);
#undef DEF
extra("Defense.ParryCueSec","パリィ成功演出の長さ",PlayerDefense::ParryCueSec(),PlayerDefense::DefaultParryCueSec,.04f,.25f);
extra("Defense.ParryBlendSec","パリィから追撃への接続時間",PlayerDefense::ParryBlendSec(),PlayerDefense::DefaultParryBlendSec,.04f,.25f);
extra("Defense.ParryRiseDelaySec","パリィ後、敵が起き上がるまでの追加猶予",PlayerDefense::ParryRiseDelaySec(),PlayerDefense::DefaultParryRiseDelaySec,0.f,3.f,.05f);
auto& contact=WeaponContact::Settings();const WeaponContact::Tuning cd{};
#define CT_BOOL(member,label) toggle("WeaponContact." #member,label,contact.member,cd.member)
CT_BOOL(WallsEnabled,"剣と壁の接触を判定する");CT_BOOL(SparksEnabled,"剣の接触で火花を出す");
CT_BOOL(ArmIKEnabled,"剣が壁に触れた腕を補正する");CT_BOOL(ReverseEnabled,"壁に触れた攻撃を引き戻す");
#undef CT_BOOL
#define CT(member,label,lo,hi) extra("WeaponContact." #member,label,contact.member,cd.member,lo,hi)
CT(Radius,"壁に触れる剣の判定の太さ",0,.12f);CT(RecoilSec,"壁で弾かれた後の回復時間",.16f,.65f);
CT(SparkScale,"剣の火花の大きさ",0,5);CT(SparkAmount,"剣の火花の量",0,4);CT(ArmPush,"壁接触で腕を押し戻す距離",0,1);
CT(ReverseSec,"剣を引き戻す時間",0,.5f);CT(ReverseLookbackSec,"剣を引き戻す参照時間",0,.5f);
CT(WallSparkDelaySec,"壁の火花が出るまでの時間",0,.5f);CT(GuardSparkDelaySec,"ガードの火花が出るまでの時間",0,.5f);
CT(ParrySparkDelaySec,"パリィの火花が出るまでの時間",0,.5f);CT(FollowUpSparkDelaySec,"パリィ追撃の火花が出るまでの時間",0,.5f);
CT(SparkLifeScale,"火花が残る時間の倍率",.1f,3);CT(EnemyChargedBladeTrailSec,"敵の溜め攻撃の残光時間",0,1);
CT(EnemyChargeHaloStartRate,"敵の溜めの光が始まる位置",0,1);CT(EnemyChargeHaloFullRate,"敵の溜めの光が最大になる位置",0,1);
#undef CT
for(int step=0;step<3;++step){
    auto& hit=step==0?GameTuning::Action().Attack1Hitbox:step==1?GameTuning::Action().Attack2Hitbox:GameTuning::Action().Attack3Hitbox;
    const auto& defaults=step==0?PlayerActionTuning{}.Attack1Hitbox:step==1?PlayerActionTuning{}.Attack2Hitbox:PlayerActionTuning{}.Attack3Hitbox;
    const auto prefix="AttackHitbox.Attack"+std::to_string(step+1)+".";
    const std::string name=step==0?"1段目 / ":step==1?"3段目 / ":"2段目 / ";
#define HB(member,label,lo,hi) extra(prefix+#member,name+label,hit.member,defaults.member,lo,hi)
    HB(WindowStart,"振る区間で命中判定を始める位置",0,.98f);HB(WindowEnd,"振る区間で命中判定を終える位置",.01f,1);
    HB(Radius,"剣の命中判定の太さ",.01f,3);HB(Reach,"代替判定の届く距離",.1f,15);
    HB(ArcStartDeg,"代替判定の振り始めの角度",-180,180);HB(ArcEndDeg,"代替判定の振り終わりの角度",-180,180);
    HB(HeightStart,"代替判定の始点の高さ",0,15);HB(HeightEnd,"代替判定の終点の高さ",0,15);
    HB(RootForward,"代替判定の根元の前後位置",-5,5);HB(RootHeight,"代替判定の根元の高さ",0,15);
#undef HB
}
for(int target=0;target<3;++target){auto& pbr=GameTuning::ModelPbr(static_cast<ModelPbrTarget>(target));const ModelPbrTuning d{};
    const std::string prefix=std::string("ModelPbr.")+(target==0?"PlayerArmor.":target==1?"EnemyArmor.":"Sword.");
    const std::string label=target==0?"プレイヤーの基礎材質 / ":target==1?"通常敵・ボス共通の基礎材質 / ":"剣の基礎材質 / ";
    extra(prefix+"Enabled",label+"材質の補正を使う",pbr.Enabled,d.Enabled,0,1,1);
    extra(prefix+"RoughnessOffset",label+"粗さの補正",pbr.RoughnessOffset,d.RoughnessOffset,-1,1);
    extra(prefix+"MetallicOffset",label+"金属度の補正",pbr.MetallicOffset,d.MetallicOffset,-1,1);
    extra(prefix+"AmbientFactor",label+"環境光の倍率",pbr.AmbientFactor,d.AmbientFactor,0,4);
}
auto& blood=GameTuning::BloodImpact();const Blood::Tuning bd{};
#define BLOOD(member,label,lo,hi) extra("Blood." #member,label,blood.member,bd.member,lo,hi)
BLOOD(Enabled,"命中時に血の演出を使う",0,1);BLOOD(Amount,"命中時に飛ばす血の数",0,100);
BLOOD(Speed,"血が飛ぶ速さ",.5f,25);BLOOD(Spread,"血が広がる量",.05f,1.3f);BLOOD(DropSize,"血の粒の大きさ",.02f,.3f);
BLOOD(ChargedAmount,"溜め攻撃の血の数の倍率",0,3);BLOOD(ChargedSpeed,"溜め攻撃の血の速さの倍率",0,3);BLOOD(ChargedSpread,"溜め攻撃の血の広がりの倍率",0,3);
BLOOD(StainSize,"壁と床に残る血の大きさ",.04f,.9f);BLOOD(StainOpacity,"壁と床に残る血の濃さ",0,.9f);BLOOD(StainLife,"壁と床に血を残す秒数",.2f,90);
BLOOD(Gravity,"血が落ちる重力",0,40);BLOOD(Drag,"血が空気で減速する強さ",0,5);BLOOD(Radius,"血の接触判定の太さ",0,.2f);
BLOOD(MaxDrops,"血の粒の同時表示上限",1,384);BLOOD(MaxStains,"壁と床の血の同時表示上限",1,192);BLOOD(DebugDraw,"血の接触判定を表示",0,1);
BLOOD(BodyEnabled,"人物に血を付ける",0,1);BLOOD(BodySize,"人物に付く血の大きさ",.01f,2);BLOOD(BodyOpacity,"人物に付く血の濃さ",0,1);
BLOOD(BodyDropAmount,"人物から落ちる血の量",0,2);BLOOD(BodyLife,"人物に血が残る秒数",.2f,90);
BLOOD(DeathAmount,"死亡時に飛ばす血の数",0,384);BLOOD(DeathSpeed,"死亡時の血の速さ",.5f,25);
BLOOD(HitDelaySec,"命中から血が出るまでの時間",0,.5f);BLOOD(DeathDelaySec,"死亡から血が出るまでの時間",0,.5f);BLOOD(DropLifeScale,"血の粒が残る時間の倍率",.1f,3);
BLOOD(WetRoughness,"濡れた血の粗さ（小さいほど鋭く反射）",.06f,1);BLOOD(DryRoughness,"乾いた血の粗さ（大きいほど鈍い反射）",.06f,1);
BLOOD(NormalFollow,"血に地形の凹凸を反映する強さ",0,1);BLOOD(SurfaceBulge,"血の盛り上がりによる反射",0,.3f);BLOOD(DrySeconds,"地形の血が乾くまでの時間",.1f,90);
#undef BLOOD
const SwordImpactShake::Tuning shakeDefaults{};
constexpr const char* shakeNames[]{"コンボ1段目","コンボ2段目","コンボ3段目","途中まで溜めた攻撃","最大まで溜めた攻撃"};
for(size_t i=0;i<SwordImpactShake::ProfileKeys.size();++i){auto& profile=SwordImpactShake::Settings().Profiles[i];const auto& d=shakeDefaults.Profiles[i];
    const std::string prefix=std::string("SwordImpactShake.")+SwordImpactShake::ProfileKeys[i]+".",label=std::string(shakeNames[i])+" / ";
    extra(prefix+"EnemyStrength",label+"敵命中時の揺れの強さ",profile.Enemy.Strength,d.Enemy.Strength,0,.2f,.001f);
    extra(prefix+"EnemySeconds",label+"敵命中時の揺れの秒数",profile.Enemy.Seconds,d.Enemy.Seconds,0,.4f,.001f);
    extra(prefix+"WallStrength",label+"壁接触時の揺れの強さ",profile.Wall.Strength,d.Wall.Strength,0,.2f,.001f);
    extra(prefix+"WallSeconds",label+"壁接触時の揺れの秒数",profile.Wall.Seconds,d.Wall.Seconds,0,.4f,.001f);
    extra(prefix+"EnemyHitStopScale",label+"命中時の停止の倍率",profile.EnemyHitStopScale,d.EnemyHitStopScale,0,3);
}
