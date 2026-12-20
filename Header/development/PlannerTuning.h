#pragma once
#include "GameTuning.h"
#include "EnemyProfileFields.h"
#include "PlayerGrounding.h"
#include "PlayerDefense.h"
#include "WeaponContact.h"
#include "PbrTuning.h"
#include "PresentationTrial.h"
#include "SwordImpactShake.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace PlannerTuning {
// Shared tuning definitions. Pointers refer to stable storage, never snapshots.
struct Field
{
    std::string Key, Label;
    float* Value;
    float Default, Step, Minimum, Maximum;
    const char* Format;
    std::string Search, Category, Help, Unit, Target, Timing, Disabled;
    bool Workshop=false, Basic=false;
    bool* Toggle=nullptr;
    int Storage=0; // Existing INI / existing PBR file / existing title file.
    std::string OnEffect,OffEffect;
    bool IsToggle() const {return Toggle || (Step==1 && Minimum==0 && Maximum==1);}
    float Read() const {return Toggle?float(*Toggle):*Value;}
    void Write(float value) const {if(Toggle)*Toggle=value>=.5f;else *Value=value;}
};

#include "PlannerTuningMetadata.inl"
#include "PlannerToggleMetadata.inl"
inline std::vector<Field>& Fields()
{
    static auto parameters=[] {
        std::vector<Field> entries{
#include "../../Source/imgui/QuickTuningCatalog.inl"
        };
        const auto bossDefaults=EnemyProfileFields::LegacyBoss(PlayerActionTuning{});
        const auto baseCount=entries.size();
        for(const auto& field:EnemyProfileFields::Scalars){
            auto found=std::find_if(entries.begin(),entries.begin()+baseCount,[&](const auto& p){
                return p.Value==&(GameTuning::Enemy(false).*field.Member);
            });
            Field p=found!=entries.begin()+baseCount?*found:
                Field{"",std::string(field.Key),nullptr,0,.01f,-100000,100000,"%.3f"};
            p.Key="Boss."+std::string(field.Key);p.Label="ボス / "+p.Label;
            p.Value=&(GameTuning::Enemy(true).*field.Member);p.Default=bossDefaults.*field.Member;
            entries.push_back(std::move(p));
        }
        struct AttackField { const char* Key;const char* Label;float EnemyAttackTuning::* Member;float Min,Max,Step; };
        constexpr AttackField fields[]{
            {"Enabled","有効",&EnemyAttackTuning::Enabled,0,1,1},
            {"BaseWeight","選択確率の重み",&EnemyAttackTuning::BaseWeight,0,10,.01f},
            {"MinStartDistance","開始距離の下限",&EnemyAttackTuning::MinStartDistance,0,50,.05f},
            {"MaxStartDistance","開始距離の上限",&EnemyAttackTuning::MaxStartDistance,0,50,.05f},
            {"Damage","ダメージ",&EnemyAttackTuning::Damage,0,10000,.5f},
            {"Range","攻撃距離",&EnemyAttackTuning::Range,.1f,30,.05f},
            {"WindupSec","予備動作 秒",&EnemyAttackTuning::WindupSec,.02f,10,.01f},
            {"ActiveSec","攻撃判定 秒",&EnemyAttackTuning::ActiveSec,.02f,10,.01f},
            {"RecoverySec","後隙 秒",&EnemyAttackTuning::RecoverySec,.02f,10,.01f},
            {"CooldownSec","再攻撃間隔 秒",&EnemyAttackTuning::CooldownSec,0,30,.01f},
            {"LungeDistance","踏み込み距離",&EnemyAttackTuning::LungeDistance,0,20,.05f},
            {"AngleDeg","攻撃角度",&EnemyAttackTuning::AngleDeg,0,360,1},
            {"HitWindowStart","命中区間の開始",&EnemyAttackTuning::HitWindowStart,0,1,.01f},
            {"HitWindowEnd","命中区間の終了",&EnemyAttackTuning::HitWindowEnd,0,1,.01f},
            {"DirectionLockRate","方向を固定する時刻",&EnemyAttackTuning::DirectionLockRate,0,1,.01f},
        };
        constexpr const char* names[]{"Standard","Quick","Delayed","GapCloser","Sweep"};
        constexpr const char* labels[]{"通常攻撃","速い攻撃","溜め攻撃","踏み込み","薙ぎ払い"};
        for(bool boss:{false,true})for(size_t i=0;i<5;++i)for(const auto& field:fields){
            const auto defaults=boss?bossDefaults:PlayerActionTuning{};
            entries.push_back({std::string(boss?"Boss.AttackProfile.":"EnemyAttackProfile.")+names[i]+"."+field.Key,
                std::string(boss?"ボス / ":"通常敵 / ")+labels[i]+" / "+field.Label,
                &(GameTuning::Enemy(boss).EnemyAttacks[i].*field.Member),defaults.EnemyAttacks[i].*field.Member,
                field.Step,field.Min,field.Max,"%.3f"});
        }
        const auto phase=[&](const char* key,const char* name,AnimationPhaseTuning& value,const AnimationPhaseTuning& defaults){
            entries.push_back({std::string("AnimationPhase.")+key+".AEnd",std::string(name)+" / 予備区間の終了位置",&value.AEnd,defaults.AEnd,.005f,.01f,.97f,"%.3f"});
            entries.push_back({std::string("AnimationPhase.")+key+".BEnd",std::string(name)+" / 振る区間の終了位置",&value.BEnd,defaults.BEnd,.005f,.02f,.99f,"%.3f"});
            entries.push_back({std::string("AnimationPhase.")+key+".ASpeed",std::string(name)+" / 予備区間の緩急",&value.ASpeed,defaults.ASpeed,.01f,.05f,5,"%.2f"});
            entries.push_back({std::string("AnimationPhase.")+key+".BSpeed",std::string(name)+" / 振る区間の緩急",&value.BSpeed,defaults.BSpeed,.01f,.05f,5,"%.2f"});
            entries.push_back({std::string("AnimationPhase.")+key+".CSpeed",std::string(name)+" / 終了区間の緩急",&value.CSpeed,defaults.CSpeed,.01f,.05f,5,"%.2f"});
        };
        const AnimationTuning defaults{};auto& a=GameTuning::Animation();
#define PLANNER_PHASE(key,label,member) phase(key,label,a.member,defaults.member)
        PLANNER_PHASE("Idle","待機",IdlePhase);PLANNER_PHASE("Walk","歩行",WalkPhase);PLANNER_PHASE("Run","走行",RunPhase);
        PLANNER_PHASE("Jump","ジャンプ",JumpPhase);PLANNER_PHASE("Attack1","攻撃1（1段目）",Attack1Phase);
        PLANNER_PHASE("Attack2","攻撃2（3段目）",Attack2Phase);PLANNER_PHASE("Attack3","攻撃3（2段目）",Attack3Phase);
        PLANNER_PHASE("Dodge","回避",DodgePhase);PLANNER_PHASE("Hit","被弾",HitPhase);PLANNER_PHASE("Death","死亡",DeathPhase);
        PLANNER_PHASE("EnemyAttack","敵の攻撃",EnemyAttackPhase);PLANNER_PHASE("EnemyHit","敵の被弾",EnemyHitPhase);PLANNER_PHASE("EnemyDeath","敵の死亡",EnemyDeathPhase);
        PLANNER_PHASE("Step","予備のステップ",StepPhase);
#undef PLANNER_PHASE
        entries.push_back({"Animation.UseLocomotionBlendSpace","歩行方向を混ぜて移動を滑らかにする",&a.UseLocomotionBlendSpace,defaults.UseLocomotionBlendSpace,1,0,1,"%.0f"});
        constexpr const char* methodLabels[]{"移動同士","移動から攻撃1","攻撃2へ入る（3段目）","攻撃3へ入る（2段目）","攻撃から移動・待機","回避から次の動作","パリィから追撃"};
        for(int i=0;i<7;++i){Field f{std::string("Animation.Transition.")+AnimationTransition::Keys[i]+".Method",
            std::string(methodLabels[i])+" / 姿勢のつなぎ方",&a.TransitionBlendMethod[i],defaults.TransitionBlendMethod[i],1,-1,4,"%.0f"};
            entries.push_back(f);}
        auto toggle=[&](const char* key,const char* label,bool& value,bool def){
            Field f{key,label,nullptr,float(def),1,0,1,"%.0f"};f.Toggle=&value;entries.push_back(f);
        };
        auto& grounding=PlayerGrounding::Settings();
        toggle("Grounding.Enabled","足の接地補正を使う",grounding.Enabled,PlayerGrounding::Tuning{}.Enabled);
        toggle("Grounding.RecoveryPlant","攻撃後に支持足を残す補正を使う",grounding.RecoveryPlant,PlayerGrounding::Tuning{}.RecoveryPlant);
#define PLANNER_GROUND(member,label,max) entries.push_back({"Grounding." #member,label,&grounding.member,PlayerGrounding::Tuning{}.member,.005f,0,max,"%.3f"})
        PLANNER_GROUND(Strength,"足の接地補正の強さ",1);PLANNER_GROUND(MaxCorrection,"足の接地補正の上限距離",1);
        PLANNER_GROUND(ActivationHeight,"足の接地補正を始める高さ",1);PLANNER_GROUND(PlantStrength,"支持足を残す強さ",1);
        PLANNER_GROUND(PlantMaxDistance,"支持足を保つ最大距離",2);
#undef PLANNER_GROUND
#include "PlannerTuningExtra.inl"
        for(bool title:{false,true})for(const auto& field:PbrTuning::SceneFields()){
            const auto defaults=PbrTuning::SceneDefaults(title);
            const bool vector=field.Widget==PbrTuning::Control::Color || field.Widget==PbrTuning::Control::Vector;
            for(int component=0;component<(vector?3:1);++component){
                const auto suffix=vector?" / "+std::string(component==0?"赤・X":component==1?"緑・Y":"青・Z"):"";
                std::string label=field.Label;if(auto at=label.find(" (");at!=std::string::npos)label.erase(at);
                Field value{std::string(title?"Pbr.Title.":"Pbr.Gameplay.")+std::string(field.Key)+"."+std::to_string(component),
                    std::string(title?"タイトル / ":"本編 / ")+label+suffix,
                    &(PbrTuning::Scene(title).*field.Row).x+field.Component+component,
                    *(&(defaults.*field.Row).x+field.Component+component),.01f,field.Min,field.Max,"%.3f"};
                value.Storage=1;value.Help=field.Help;
                if(field.Widget==PbrTuning::Control::Toggle){value.Step=1;value.Format="%.0f";}
                entries.push_back(value);
            }
        }
        auto& presentation=PresentationTrial::Current();const PresentationTrial::Settings pd{};
        auto titleField=[&](const char* key,const char* label,float& ref,float def,float min,float max){
            Field f{std::string("Title.")+key,label,&ref,def,.01f,min,max,"%.3f"};f.Storage=2;entries.push_back(f);
        };
        titleField("LightIntensity","タイトル / 専用ライトの明るさ",presentation.LightIntensity,pd.LightIntensity,0,5);
        titleField("LightRange","タイトル / 専用ライトが届く距離",presentation.LightRange,pd.LightRange,.5f,50);
        titleField("ModelYawDeg","タイトル / 人物の向き",presentation.ModelYawDeg,pd.ModelYawDeg,-180,180);
        titleField("TitleFovDeg","タイトル / 視野角",presentation.TitleFovDeg,pd.TitleFovDeg,25,75);
        titleField("CameraMoveSec","タイトル / カメラ演出の移動時間",presentation.CameraMoveSec,pd.CameraMoveSec,.05f,2);
        titleField("FadeSec","タイトル / 暗転の時間",presentation.FadeSec,pd.FadeSec,.05f,2);
        titleField("CompleteLabelSec","結果 / クリア文字が出る時間",presentation.CompleteLabelSec,pd.CompleteLabelSec,0,3);
        titleField("StatsSec","結果 / 成績を表示する時間",presentation.StatsSec,pd.StatsSec,0,5);
        titleField("ResultCameraApproach","結果 / カメラが近づく距離",presentation.ResultCameraApproach,pd.ResultCameraApproach,0,2);
        titleField("CueVolume","タイトル / 決定音の音量",presentation.CueVolume,pd.CueVolume,0,1);
        toggle("Title.Enabled","モデルを配置したタイトルを使う",presentation.Title,pd.Title);entries.back().Storage=2;
        toggle("Title.ResultEnabled","クリア演出を使う",presentation.Result,pd.Result);entries.back().Storage=2;
        for(int i=0;i<3;++i){
            const auto suffix=std::to_string(i);const auto axis=i==0?"X":i==1?"Y":"Z";
            titleField(("LightOffset"+suffix).c_str(),("タイトル / 専用ライトの位置 "+std::string(axis)).c_str(),presentation.LightOffset[i],pd.LightOffset[i],-50,50);
            titleField(("ModelPosition"+suffix).c_str(),("タイトル / 人物の位置 "+std::string(axis)).c_str(),presentation.ModelPosition[i],pd.ModelPosition[i],-256,256);
            titleField(("LightColor"+suffix).c_str(),("タイトル / 専用ライトの色 "+std::string(i==0?"赤":i==1?"緑":"青")).c_str(),presentation.LightColor[i],pd.LightColor[i],0,1);
            titleField(("TitleEye"+suffix).c_str(),("タイトル / 視点の位置 "+std::string(axis)).c_str(),presentation.TitleEye[i],pd.TitleEye[i],-256,256);
            titleField(("TitleFocus"+suffix).c_str(),("タイトル / 視点の注目位置 "+std::string(axis)).c_str(),presentation.TitleFocus[i],pd.TitleFocus[i],-256,256);
        }
        for(auto& p:entries){
            if(p.Key.starts_with("Action.Enemy"))p.Label="通常敵 / "+p.Label;
            std::string group;
            if(p.Key.starts_with("Camera."))group="カメラ 視点 ";
            else if(p.Key.starts_with("Player."))group="プレイヤー 移動 ";
            else if(p.Key.starts_with("Animation."))group="モーション アニメーション 補間 ";
            else if(p.Key.starts_with("Audio."))group="音 オーディオ 音量 ";
            else if(p.Key.starts_with("Light.") || p.Key.starts_with("Torch."))group="ライト 明るさ 照明 ";
            else if(p.Key.starts_with("Shadow."))group="影 シャドウ ";
            const std::string originalHelp=p.Help;Decorate(p);
            if(p.Storage){
                p.Category="描画";p.Workshop=false;p.Timing="対象画面へ即時反映";
                p.Target=p.Key.starts_with("Pbr.Title.") || p.Storage==2?"タイトル専用。本編の照明は変えません":"本編専用。タイトルの照明は変えません";
                if(!originalHelp.empty())p.Help=originalHelp;
                if(p.Key.find("Rim")!=std::string::npos)p.Basic=true;
                p.Unit=p.Maximum==1 && p.Minimum==0?"割合（0～1）":"値（説明の単位を参照）";
                if(p.Key.find("WidthScale")!=std::string::npos || p.Key.find("Intensity")!=std::string::npos)p.Unit="倍率";
                if(p.Key.find("RimWidth.")!=std::string::npos)p.Unit="輪郭の幅（割合）";
                if(p.Key.find("Exposure")!=std::string::npos)p.Unit="露出（EV）";
                if(p.Label.find("色")!=std::string::npos)p.Unit="色の成分（0～1）";
                if(p.Step==1 && p.Minimum==0 && p.Maximum==1)p.Unit="有効 / 無効";
            }
            DecorateToggle(p);
            p.Search=group+p.Category+" "+p.Label+" "+p.Help+" "+p.Key+" "+p.OnEffect+" "+p.OffEffect;
        }
        return entries;
    }();
    return parameters;
}

struct Snapshot:std::vector<float>{
    PbrTuning::EditorMaterials Materials;
    std::vector<GameTuning::TransitionTrimEntry> Trims;
    bool operator==(const Snapshot& other)const{return static_cast<const std::vector<float>&>(*this)==static_cast<const std::vector<float>&>(other) && Materials==other.Materials && Trims==other.Trims;}
};
inline Snapshot Capture(){Snapshot s;s.reserve(Fields().size());for(const auto& f:Fields())s.push_back(f.Read());s.Materials=PbrTuning::CaptureEditorMaterials();s.Trims=GameTuning::GetTransitionTrims();return s;}
inline void Restore(const Snapshot& s){auto& fields=Fields();if(s.size()!=fields.size())return;for(size_t i=0;i<s.size();++i)fields[i].Write(s[i]);PbrTuning::RestoreEditorMaterials(s.Materials);GameTuning::RestoreTransitionTrims(s.Trims);}
inline Snapshot& Saved(){static Snapshot saved=Capture();return saved;}
inline bool Dirty(int storage=-1){const auto current=Capture();const auto& saved=Saved();for(size_t i=0;i<current.size();++i)if((storage<0 || Fields()[i].Storage==storage) && current[i]!=saved[i])return true;
    return ((storage<0 || storage==1) && current.Materials!=saved.Materials) || ((storage<0 || storage==0) && current.Trims!=saved.Trims);}
inline void MarkSaved(int storage=0){const auto current=Capture();auto& saved=Saved();for(size_t i=0;i<current.size();++i)if(Fields()[i].Storage==storage)saved[i]=current[i];if(storage==1)saved.Materials=current.Materials;if(storage==0)saved.Trims=current.Trims;}
inline void MarkSavedField(std::string_view key){for(size_t i=0;i<Fields().size();++i)if(Fields()[i].Key==key)Saved()[i]=Fields()[i].Read();}
inline const char* SaveName(int storage){return storage==1?"assets/config/PbrTuning.txt":storage==2?"assets/config/PresentationTrial.ini":"assets/config/DebugTuning.ini";}
inline bool SaveAll(int only=-1){bool ok=true;for(int storage=0;storage<3;++storage)if((only<0 || only==storage) && Dirty(storage)){
    const bool saved=storage==0?GameTuning::SaveToFile():storage==1?GameTuning::SavePbrTuning():PresentationTrial::Save();
    if(saved)MarkSaved(storage);else ok=false;
}return ok;}
inline void RestoreSaved(int storage){const auto& saved=Saved();for(size_t i=0;i<Fields().size();++i)if(Fields()[i].Storage==storage)Fields()[i].Write(saved[i]);if(storage==0)GameTuning::RestoreTransitionTrims(saved.Trims);if(storage==1)PbrTuning::RestoreEditorMaterials(saved.Materials);}
inline size_t Index(const Field& field){return &field-Fields().data();}
inline Field* Find(std::string_view key){for(auto& f:Fields())if(f.Key==key)return &f;return nullptr;}
inline bool ValidateRelated(const Snapshot& candidate,const std::vector<int>& touched,std::string& error)
{
    const auto value=[&](std::string_view key){auto* field=Find(key);return field?candidate[Index(*field)]:0.f;};
    bool direction=false,charge=false;
    for(int i:touched){
        const auto& key=Fields()[i].Key;
        direction|=key.starts_with("Light.Direction");
        charge|=key=="Action.Attack1RaiseSec" || key=="Action.Attack1ChargeSec" || key=="Action.Attack1ChargeThresholdSec";
        constexpr std::pair<std::string_view,std::string_view> ranges[]{{"Min","Max"},{"Max","Min"},{"NearPlane","FarPlane"},{"FarPlane","NearPlane"}};
        for(size_t j=0;j<std::size(ranges);++j){
            const auto& pair=ranges[j];const auto at=key.rfind(pair.first);if(at==std::string::npos)continue;
            auto other=key;other.replace(at,pair.first.size(),pair.second);
            if(auto* field=Find(other)){
                const float left=j%2==0?candidate[i]:candidate[Index(*field)];
                const float right=j%2==0?candidate[Index(*field)]:candidate[i];
                const float gap=j>=2?.001f:0.f;
                if(left+gap>right){error="下限は上限以下、手前は奥より小さくしてください。直前の有効な値を保持しました。";return false;}
            }
        }
    }
    if(direction){
        const float x=value("Light.DirectionX"),y=value("Light.DirectionY"),z=value("Light.DirectionZ");
        if(x*x+y*y+z*z<.000001f){error="光の方向をすべて0にはできません。元の方向を保持しました。";return false;}
    }
    if(charge && (value("Action.Attack1ChargeSec")<value("Action.Attack1RaiseSec") ||
        value("Action.Attack1ChargeThresholdSec")>=value("Action.Attack1ChargeSec"))){
        error="最大溜め時間は構え時間以上、威力開始は最大溜め時間より前にしてください。元の値を保持しました。";return false;
    }
    return true;
}
inline bool RestoreFields(const std::vector<int>& indices,bool defaults,std::string& error)
{
    auto candidate=Capture();const auto& saved=Saved();
    for(int i:indices)if(Fields()[i].Disabled.empty())candidate[i]=defaults?Fields()[i].Default:saved[i];
    constexpr std::pair<std::string_view,std::string_view> pairs[]{
        {"InputStartRate","InputEndRate"},{"HitWindowStart","HitWindowEnd"},{".WindowStart",".WindowEnd"},
        {"MinStartDistance","MaxStartDistance"},{".AEnd",".BEnd"}};
    for(int i:indices)for(const auto& pair:pairs){
        const auto& key=Fields()[i].Key;const auto pos=key.rfind(pair.first);if(pos==std::string::npos)continue;
        auto other=key;other.replace(pos,pair.first.size(),pair.second);
        if(auto* f=Find(other);f && candidate[i]>candidate[Index(*f)]){
            error="関連する開始・終了が逆転するため戻しませんでした。関連項目も一緒に表示して戻してください。";return false;
        }
    }
    // Also check pairs whose end alone is included in the displayed subset.
    for(size_t i=0;i<Fields().size();++i)for(const auto& pair:pairs){
        const auto pos=Fields()[i].Key.rfind(pair.first);if(pos==std::string::npos)continue;
        auto other=Fields()[i].Key;other.replace(pos,pair.first.size(),pair.second);
        if(auto* f=Find(other);f && candidate[i]>candidate[Index(*f)]){
            error="開始は終了以下にしてください。現在の有効な設定は保持しました。";return false;
        }
    }
    if(!ValidateRelated(candidate,indices,error))return false;
    Restore(candidate);error.clear();return true;
}
inline bool Set(Field& f,float value,std::string& error)
{
    if(!std::isfinite(value) || value<f.Minimum || value>f.Maximum){error="入力値が有効範囲外です。直前の値を保持しました。";return false;}
    // Validate each pair before assigning; do not silently repair the other endpoint.
    std::string partner;bool start=false;
    auto pair=[&](std::string_view from,std::string_view to,bool isStart){
        const auto pos=f.Key.rfind(from);if(pos!=std::string::npos){partner=f.Key;partner.replace(pos,from.size(),to);start=isStart;return true;}return false;
    };
    if(!pair("InputStartRate","InputEndRate",true) && !pair("InputEndRate","InputStartRate",false) &&
       !pair("HitWindowStart","HitWindowEnd",true) && !pair("HitWindowEnd","HitWindowStart",false) &&
       !pair(".WindowStart",".WindowEnd",true) && !pair(".WindowEnd",".WindowStart",false) &&
       !pair("MinStartDistance","MaxStartDistance",true) && !pair("MaxStartDistance","MinStartDistance",false) &&
       !pair(".AEnd",".BEnd",true))pair(".BEnd",".AEnd",false);
    if(auto* other=Find(partner);other && (start?value>other->Read():value<other->Read())){
        error="開始は終了以下にしてください。直前の有効な値を保持しました。";return false;
    }
    if(f.Key.starts_with("Light.Direction")){
        auto direction=GameTuning::Light().Direction;
        if(f.Key.ends_with("X"))direction.x=value;else if(f.Key.ends_with("Y"))direction.y=value;else direction.z=value;
        if(direction.LengthSquared()<.000001f){error="光の方向をすべて0にはできません。直前の値を保持しました。";return false;}
    }
    if(f.Key=="Action.Attack1ChargeThresholdSec" && value>=GameTuning::Action().Attack1ChargeSec){error="溜め威力の開始は最大溜め時間より前にしてください。";return false;}
    auto candidate=Capture();candidate[Index(f)]=value;
    if(!ValidateRelated(candidate,{int(Index(f))},error))return false;
    f.Write(value);error.clear();return true;
}
struct History
{
    std::vector<Snapshot> Undo,Redo;
    Snapshot Pending;
    bool Applying=false;
    void Push(const Snapshot& before){if(before==Capture())return;if(Undo.size()>=64)Undo.erase(Undo.begin());Undo.push_back(before);Redo.clear();}
    void Observe(const Snapshot& before,bool active){
        if(Applying){Applying=false;Pending.clear();return;}
        if(Pending.empty() && before!=Capture())Pending=before;
        if(!active && !Pending.empty()){Push(Pending);Pending.clear();}
    }
    bool Back(){if(Undo.empty())return false;Redo.push_back(Capture());Restore(Undo.back());Undo.pop_back();Applying=true;return true;}
    bool Forward(){if(Redo.empty())return false;Undo.push_back(Capture());Restore(Redo.back());Redo.pop_back();Applying=true;return true;}
};
inline History& Edits(){static History history;return history;}


}
