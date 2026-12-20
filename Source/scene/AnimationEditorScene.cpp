#include "AnimationEditorScene.h"
#include "Application.h"
#include "Game.h"
#include "GameTuning.h"
#include "DebugTuningOverlay.h"
#include "HunterPlayer.h"
#include "EnemyAnimationAssets.h"
#include "DungeonBossAssets.h"
#include "PlayerModelAssets.h"
#include "PlayerCombo.h"
#include "PlayerDefense.h"
#include "PlayerLocomotion.h"
#include "PoseGizmoMath.h"
#include "PointLighting.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#if defined(_DEBUG)
#include "../../Tools/Validation/BloodReviewCapture.h"
#include "../../Tools/Validation/WorkshopSwordFrameInput.h"
#endif

using namespace DirectX::SimpleMath;
namespace Pose = PlayerPoseAnimation;
namespace
{
    std::string PlannerRequestedMotion;
    constexpr int ClipCount = static_cast<int>(std::size(PlayerModelAssets::Clips));
    constexpr float ViewportVerticalFov = DirectX::XM_PIDIV4;
    constexpr int ChangeModel = 1, ChangeClip = 2, Leave = 3, TestGame = 4, Reload = 5, ChangeAnimationProfile=6;
    const char* ModelLabels[] = {"以前のモデル（メイン）", "旧仮Hunter", "Hunter v02", "敵（本編のパラディン）", "ボス（大剣の騎士）"};
    const char* ClipLabels[] = {
        "待機 / Idle", "歩く / Walk", "走る / Run", "ジャンプ / Jump",
        "攻撃1（1段目） / Attack01", "攻撃2（3段目） / Attack02", "攻撃3（2段目） / Attack03",
        "前に回避 / DodgeForward", "後ろに回避 / DodgeBack",
        "左に回避 / DodgeLeft", "右に回避 / DodgeRight", "被弾 / Hit", "倒れる / Death",
        "防御に入る / GuardEnter","防御構え / GuardLoop","防御解除 / GuardExit","旧反撃素材 / GuardCounter","パリィ成功・弾く / JustGuardDeflect","攻撃を弾かれる / AttackDeflected",
        "攻撃2を弾かれる / AttackDeflected02","攻撃3を弾かれる / AttackDeflected03",
        "後ろ歩き / BackwardWalk","後ろ走り / BackwardRun",
        "停止旋回・左90度 / TurnLeft90","停止旋回・右90度 / TurnRight90",
        "停止旋回・左180度 / TurnLeft180","停止旋回・右180度 / TurnRight180"};
    // The contact variants are appended, so existing action selection IDs stay stable.
    static_assert(std::size(ClipLabels) == std::size(PlayerModelAssets::Clips));

    float WalkAttackStartupEnd()
    {
        const auto& animation=GameTuning::Animation();
        const float active=std::clamp(animation.Attack1Phase.AEnd,.01f,.97f);
        return animation.ChargeDrawbackEnabled>=.5f?
            std::clamp(animation.Attack1RaiseEndNormalizedTime,.001f,active-.001f):active;
    }
    float WalkAttackStartupSeconds(const CpuSkinnedMesh& mesh)
    {
        const float seconds=(std::max)(GameTuning::Action().Attack1RaiseSec,.001f);
        const auto* speed=mesh.GetGameplaySpeedMap("Attack01");
        return speed?seconds*speed->DurationScale(0.f,WalkAttackStartupEnd()):seconds;
    }
    float WalkAttackPreviewSample(const CpuSkinnedMesh& mesh,float start,float elapsed,bool keyed)
    {
        const auto& animation=GameTuning::Animation();
        const float end=WalkAttackStartupEnd();
        const float startup=(std::max)(WalkAttackStartupSeconds(mesh),.001f);
        const auto* speed=mesh.GetGameplaySpeedMap("Attack01");
        const float rate=animation.Attack1Phase.ASpeed*GameTuning::Action().Response[0].StartupRate;
        if(keyed)
            return AnimationTimeMap::RetimePose(speed,start,end,
                AnimationTransition::ComboStartupPose(start,end,elapsed,startup,rate));
        const float ordinaryRate=rate*animation.Attack1RaisePlaybackSpeed*
            (animation.ChargeDrawbackEnabled>=.5f?1.f:std::clamp(animation.Attack1NoChargeSpeed,.1f,4.f));
        return AnimationTimeMap::RetimePose(speed,0.f,end,
            end*AnimationTransition::AttackPhaseProgress(elapsed/startup,ordinaryRate));
    }

    struct JointInfo { const char* Mixamo; const char* Hunter; const char* Label; int Group; };
    constexpr JointInfo Joints[] = {
        {"Hips", "Pelvis", "腰", 1}, {"Spine", "Spine", "背中（下）", 1},
        {"Spine1", "Chest", "胸", 1}, {"Spine2", "", "背中（上）", 1},
        {"Neck", "Neck", "首", 1}, {"Head", "Head", "頭", 1},
        {"RightShoulder", "Shoulder.R", "右肩", 2}, {"RightArm", "UpperArm.R", "右腕", 2},
        {"RightForeArm", "ForeArm.R", "右ひじ", 2}, {"RightHand", "Hand.R", "右手首", 2},
        {"Weapon.R", "Weapon.R", "剣（武器ボーン）", 2},
        {"LeftShoulder", "Shoulder.L", "左肩", 3}, {"LeftArm", "UpperArm.L", "左腕", 3},
        {"LeftForeArm", "ForeArm.L", "左ひじ", 3}, {"LeftHand", "Hand.L", "左手首", 3},
        {"RightUpLeg", "Thigh.R", "右もも", 4}, {"RightLeg", "LowerLeg.R", "右ひざ", 4},
        {"RightFoot", "Foot.R", "右足首", 4}, {"RightToeBase", "Toe.R", "右つま先", 4},
        {"LeftUpLeg", "Thigh.L", "左もも", 5}, {"LeftLeg", "LowerLeg.L", "左ひざ", 5},
        {"LeftFoot", "Foot.L", "左足首", 5}, {"LeftToeBase", "Toe.L", "左つま先", 5}};

    const JointInfo* DescribeJoint(const std::string& name)
    {
        const auto colon = name.find_last_of(':');
        const std::string shortName = colon == std::string::npos ? name : name.substr(colon + 1);
        for (const auto& joint : Joints)
            if (shortName == joint.Mixamo || (*joint.Hunter && shortName == joint.Hunter)) return &joint;
        constexpr const char* bossNames[]{"pelvis","spine_01","spine_02","spine_03","neck_01","head",
            "clavicle_r","upperarm_r","lowerarm_r","hand_r","weapon_r",
            "clavicle_l","upperarm_l","lowerarm_l","hand_l",
            "thigh_r","calf_r","foot_r","ball_r","thigh_l","calf_l","foot_l","ball_l"};
        static_assert(std::size(bossNames)==std::size(Joints));
        for (size_t i=0;i<std::size(bossNames);++i) if(shortName==bossNames[i])return &Joints[i];
        return nullptr;
    }

    std::string JointLabel(const std::string& name)
    {
        const auto* joint = DescribeJoint(name);
        return joint ? std::string(joint->Label) + " / " + name : name;
    }

    bool MatchesFilter(std::string text, std::string filter)
    {
        // Only ASCII letters are folded; Japanese UTF-8 bytes remain unchanged.
        auto fold = [](unsigned char c) { return c < 128 ? static_cast<char>(std::tolower(c)) : static_cast<char>(c); };
        std::transform(text.begin(), text.end(), text.begin(), fold);
        std::transform(filter.begin(), filter.end(), filter.begin(), fold);
        return text.find(filter) != std::string::npos;
    }

    bool SameEdit(const Pose::Clip& a, const Pose::Clip& b)
    {
        if (a.Model != b.Model || a.Name != b.Name || a.Skeleton != b.Skeleton ||
            a.EnabledInGame != b.EnabledInGame || a.Tracks.size() != b.Tracks.size() ||
            a.SwordPaths!=b.SwordPaths || a.SwordFrames!=b.SwordFrames ||
            a.PlaybackKeys != b.PlaybackKeys || a.TimeIntervals != b.TimeIntervals ||
            a.SmoothTimeIntervals != b.SmoothTimeIntervals ||
            ((!a.TimeIntervals.empty() || !b.TimeIntervals.empty()) &&
             a.SourceDurationSeconds != b.SourceDurationSeconds) || !(a.Timeline == b.Timeline)) return false;
        auto other = b.Tracks.begin();
        for (const auto& [name, keys] : a.Tracks)
        {
            if (name != other->first || keys.size() != other->second.size()) return false;
            for (size_t i = 0; i < keys.size(); ++i)
            {
                const auto& x = keys[i]; const auto& y = other->second[i];
                if (x.Time != y.Time || x.Position != y.Position || x.Degrees != y.Degrees ||
                    x.Interpolation != y.Interpolation) return false;
            }
            ++other;
        }
        return true;
    }

    void Hint(const char* text)
    {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
#if defined(_DEBUG)
    std::filesystem::path WorkshopEvidencePath(const std::string& name)
    {
        wchar_t directory[32768]{};
        const DWORD length=GetEnvironmentVariableW(L"GLOAM_WORKSHOP_EVIDENCE",directory,static_cast<DWORD>(std::size(directory)));
        return length>0 && length<std::size(directory)?std::filesystem::path(directory)/Pose::FilePath(name):Pose::FilePath(name);
    }
#endif
}

#include "AnimationWorkshopGizmo.inl"
#include "AnimationWorkshopTrajectory.inl"
#include "AnimationWorkshopGameplayPreview.inl"
#include "AnimationWorkshopPlanner.inl"

AnimationEditorScene::AnimationEditorScene()
{
    m_ShowSword = GameTuning::Player().ShowSwordModel >= .5f;
    OpenModel(std::clamp(static_cast<int>(GameTuning::Player().UseTemporaryPlayerModel),0,2));
    if(!PlannerRequestedMotion.empty()){
        for(int i=0;i<ClipCount;++i)if(PlannerRequestedMotion==PlayerModelAssets::Clips[i]){OpenClip(i);break;}
        PlannerRequestedMotion.clear();
    }
#if defined(_DEBUG)
    #include "../../Tools/Validation/PlayerPoseMeshValidation.inl"
    #include "../../Tools/Validation/WorkshopEditingChecks.inl"
    #include "../../Tools/Validation/WorkshopSharedSettingsChecks.inl"
    #include "../../Tools/Validation/WorkshopGizmoChecks.inl"
    #include "../../Tools/Validation/WorkshopTrajectoryChecks.inl"
    #include "../../Tools/Validation/PlannerWorkshopReview.inl"
    #include "../../Tools/Validation/BossWorkshopReview.inl"
#endif
}
AnimationEditorScene::~AnimationEditorScene() { if(m_GamePreview)m_GamePreview->Uninit();m_Mesh.Uninit(); m_CompareMesh.Uninit(); }

void AnimationEditorScene::RequestPlannerMotion(std::string_view key)
{
    PlannerRequestedMotion=key.find("Attack3")!=std::string_view::npos?"Attack03":
        key.find("Attack2")!=std::string_view::npos?"Attack02":key.find("Attack")!=std::string_view::npos?"Attack01":
        key.find("Dodge")!=std::string_view::npos?"DodgeForward":key.find("Jump")!=std::string_view::npos?"Jump":
        key.find("Walk")!=std::string_view::npos?"Walk":key.find("Run")!=std::string_view::npos?"Run":"Idle";
}

float AnimationEditorScene::ModelScale() const
{
    if(m_Model==DungeonBossAssets::PoseModel)return .032f*1.15f;
    return m_Model == 2 ? 3.2f : (std::max)(0.0001f, std::abs(GameTuning::Player().AnimatedModelScale));
}

bool AnimationEditorScene::CanPreviewWeaponCarry() const
{
    return (m_Model == 0 || m_Model == EnemyAnimationAssets::PoseModel) && m_PreviewWeaponPose;
}

const char* AnimationEditorScene::ClipLabel(int index) const
{
    if(m_Model==DungeonBossAssets::PoseModel)
    {
        const std::string_view clip=PlayerModelAssets::Clips[index];
        if(clip=="Attack01")return "縦斬り（通常・溜め・踏み込み） / Attack01";
        if(clip=="Attack03")return "素早い攻撃 / Attack03";
        if(clip=="Attack02")return "重い横斬り / Attack02";
    }
    if (m_Model == EnemyAnimationAssets::PoseModel)
    {
        const std::string_view clip = PlayerModelAssets::Clips[index];
        if (clip == "Attack01") return "通常攻撃 / Attack01";
        if (clip == EnemyAnimationAssets::SweepClip) return "横斬り / Sweep";
    }
    return ClipLabels[index];
}

float AnimationEditorScene::Duration() const
{
    return (std::max)(0.01f, m_Mesh.GetEditedClipDurationSeconds(PlayerModelAssets::Clips[m_ClipIndex]));
}

float AnimationEditorScene::SourceTimeNormalized() const
{
    return static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).SourceAtFloatNormalized(m_Time/Duration()));
}
bool AnimationEditorScene::ApplyTimeline(const AnimationTimeMap::Edit& edit)
{
    std::string error;
    if(!AnimationTimeMap::Validate(edit,error)){m_Status="区間変更を中止: "+error;return false;}
    const float source=SourceTimeNormalized();Remember();m_Clip.Timeline=edit;
    if(!edit.IsIdentity())m_Clip.EnabledInGame=false;
    Changed();m_Time=static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).NormalizedAtSource(source))*Duration();
    m_Status = Pose::CanApplyTimelineInGame(m_Clip, error) ?
        "時間編集を適用しました。本編に反映するには適用をオンにして保存してください。" :
        "時間編集を工房へ適用しました。本編で使うには、攻撃判定を含む区間を残してください。";
    return true;
}

bool AnimationEditorScene::HasMainMotionProfile() const
{
    return PlayerModelAssets::UsesMainMotionProfile(m_Mesh,m_Model);
}
float AnimationEditorScene::FrontYaw() const
{
    // Only the measured current Paladin basis is changed here. Keep the other
    // model previews' existing camera convention until separately reviewed.
    return m_Model==0 || m_Model>=EnemyAnimationAssets::PoseModel?DirectX::XM_PI:0.f;
}
std::string AnimationEditorScene::PosePath(const std::string& clip) const
{
    if (m_Model == EnemyAnimationAssets::PoseModel)
        return Pose::Path(m_Model, clip, false, false, m_Mesh.GetClipSourcePath(clip));
    return Pose::Path(m_Model,clip,HasMainMotionProfile(),m_Mesh.ClipHasBakedAttackPose(clip),m_Mesh.GetClipSourcePath(clip));
}
void AnimationEditorScene::OpenModel(int model)
{
    m_GamePreviewMode=false;if(m_GamePreview){m_GamePreview->Uninit();m_GamePreview.reset();}
    const bool resetView=model!=m_Model || !m_Mesh.IsLoaded();
    const bool resumeLocomotionPreview=m_LocomotionPreview;
    m_LocomotionPreview=false;
    m_Model = model;
    if(resetView)m_Yaw=FrontYaw();
    m_Playing = false;
    m_Joint = 0;
    m_HasCopiedKey = false;
    m_HasSelection=true;m_EditingSword=false;m_EditMode=1;
    m_Filter[0] = '\0';
    m_MotionSearch[0] = '\0';
    m_JointGroup = 0;
    m_DragAxis = -1; m_DragJoint = -1;
    m_FocusJoint = false;
    m_ViewPan=Vector3::Zero;
    m_Status.clear();
    const bool enemy = model == EnemyAnimationAssets::PoseModel;
    const bool boss = model == DungeonBossAssets::PoseModel;
    const auto load = [&](CpuSkinnedMesh& mesh) {
        if (boss) return DungeonBossAssets::Load(mesh,true);
        if (enemy) return EnemyAnimationAssets::LoadPreview(mesh);
        const bool loaded = PlayerModelAssets::Load(mesh, model);
        if (loaded) mesh.LoadPlayerPoseEdits(model, HasMainMotionProfile(), true);
        return loaded;
    };
    if (!load(m_Mesh)) m_Status = "モデルまたはモーションの読み込みに失敗しました。";
    if (!load(m_CompareMesh)) m_Status = "比較モデルの読み込みに失敗しました。";
    if(!boss){
        m_Weapon.Load(enemy ? 0 : model);
        m_Weapon.ConfigureGrip(m_Mesh);
        m_CompareWeapon.Load(enemy ? 0 : model);
        m_CompareWeapon.ConfigureGrip(m_CompareMesh);
    }
    // Prefer a torso joint, while keeping every actual FBX node selectable.
    for (int i = 0; i < static_cast<int>(m_Mesh.GetNodeCount()); ++i)
        if (const auto* joint = DescribeJoint(m_Mesh.GetNodeName(i)); joint && std::string(joint->Label) == "腰")
        { m_Joint = i; break; }
    OpenClip(m_ClipIndex);
    if(boss){m_PlannerPage=3;m_CompareMode=true;}
    if(resumeLocomotionPreview && !enemy && !boss)SetLocomotionPreview(true);
}

void AnimationEditorScene::OpenClip(int index)
{
    m_GamePreviewMode=false;m_GamePreviewTime=0;
    CancelSwordRange();m_SwordPoints.clear();m_SwordPointsDirty=true;m_HasSwordBefore=false;m_ShowBeforeSword=false;
    index=std::clamp(index,0,ClipCount-1);
    if(m_Mesh.GetClipSourcePath(PlayerModelAssets::Clips[index]).empty())index=0;
    m_ClipIndex = index;
    m_IntervalPreview=false;m_IntervalStart=0;m_IntervalEnd=1;
    m_SelectedTimeInterval=-1;m_TimeRangeBegin=0;m_TimeRangeEnd=.1f;
    m_HasSelection=true;m_EditingSword=false;m_EditMode=1;
    m_Time = 0;
    m_Playing = false;
    m_PairPlaying=false;m_PairTime=0;m_PairDirty=false;
    m_MotionPreviewMode=2;m_MotionCorrectionPreview=true;m_MotionGhost=false;
    m_DragAxis = -1; m_DragJoint = -1;
    m_Undo.clear(); m_Redo.clear();
    m_Clip = {};
    m_Clip.Model = m_Model;
    m_Clip.Name = PlayerModelAssets::Clips[index];
    m_Clip.Skeleton = m_Mesh.GetSkeletonSignature();
    m_Dirty = false;
    if (m_Model == EnemyAnimationAssets::PoseModel)
    {
        if (const auto* inherited = m_Mesh.GetPoseEdit(m_Clip.Name))
        {
            m_Clip = *inherited;
            m_Clip.Model = EnemyAnimationAssets::PoseModel;
        }
    }
    std::error_code ec;
    if (std::filesystem::exists(Pose::FilePath(PosePath(m_Clip.Name)), ec)) LoadSaved();
    m_SavedClip = m_Clip;
    m_Mesh.SetPoseEdit(m_Clip);
    if(!m_LocomotionPreview)m_CompareMesh.SetPoseEdit(m_Clip);
    m_Mesh.Play(m_Clip.Name, false, 0.0f, true);
    const int attack=PlayerCombo::ClipAttack(m_Clip.Name);
    const int nextAttack=PlayerCombo::NextAttack(attack);
    m_NextClipIndex=attack!=0 || (index>=7 && index<=10)?0:(std::min)(index+1,ClipCount-1);
    if(nextAttack!=0 && m_Model < EnemyAnimationAssets::PoseModel)
        for(int next=0;next<ClipCount;++next)
            if(PlayerCombo::ClipAttack(PlayerModelAssets::Clips[next])==nextAttack){m_NextClipIndex=next;break;}
    const char* guardNext=m_Clip.Name=="GuardEnter"?"GuardLoop":
        m_Clip.Name=="GuardLoop"?"JustGuardDeflect":
        m_Clip.Name=="JustGuardDeflect"?PlayerCombo::ClipName(PlayerCombo::ParryAttack):
        (m_Clip.Name=="GuardCounter" || m_Clip.Name=="GuardExit" || m_Clip.Name=="AttackDeflected")?"Idle":nullptr;
    if(guardNext)
        for(int next=0;next<ClipCount;++next)
            if(std::string(PlayerModelAssets::Clips[next])==guardNext){m_NextClipIndex=next;break;}
    const char* moveNext=m_Clip.Name=="Walk"?"Attack01":m_Clip.Name=="Run"?"BackwardRun":
        m_Clip.Name=="BackwardWalk"?"Walk":m_Clip.Name=="BackwardRun"?"Run":nullptr;
    if(moveNext)
        for(int next=0;next<ClipCount;++next)
            if(std::string(PlayerModelAssets::Clips[next])==moveNext){m_NextClipIndex=next;break;}
    if(m_CompareMesh.GetClipSourcePath(PlayerModelAssets::Clips[m_NextClipIndex]).empty())m_NextClipIndex=0;
    LoadPair();
    LoadMotionConnections();
    if (m_Model == 0 && m_Clip.Name == "Walk" &&
        !m_CompareMesh.GetClipSourcePath("Attack01").empty())
        for (int next=0; next<ClipCount; ++next)
            if (std::string_view(PlayerModelAssets::Clips[next]) == "Attack01")
            { SelectPair(next); break; }
    m_Connections = {};
    m_ConnectionDirty = false;
    m_ConnectionSelected = -1;
    if (m_Model == 0 && m_Clip.Name == "Walk")
    {
        m_Connections.Source = {m_Model, m_Mesh.GetSkeletonSignature(),
            m_Mesh.GetClipSourcePath("Walk"), m_Mesh.GetClipSourcePath("Attack01"),
            m_Mesh.GetClipDurationSeconds("Walk"), m_Mesh.GetClipDurationSeconds("Attack01")};
        std::string error;
        WalkAttackConnection::Table loaded;
        if (WalkAttackConnection::Load(m_Connections.Source, loaded, error)) m_Connections = std::move(loaded);
        else if (std::filesystem::exists(WalkAttackConnection::Path())) m_Status = error;
    }
    m_SavedConnections = m_Connections;
    EvaluatePose();
}

bool AnimationEditorScene::Save()
{
    if (!m_Mesh.IsLoaded()) { m_Status = "モデルを読み込んでから保存してください。"; return false; }
    if(PlannerTuning::Dirty(0)){
        if(!GameTuning::SaveToFile()){m_Status="共通設定の保存に失敗しました。編集を保持しています。";return false;}
        PlannerTuning::MarkSaved();
    }
    if(!m_Dirty)
    {
        if (m_PairDirty && !SavePair()) return false;
        if (m_ConnectionDirty)
        {
            std::string error;
            if (!WalkAttackConnection::Save(m_Connections, error)) { m_Status = error; return false; }
            m_SavedConnections = m_Connections;
            m_ConnectionDirty = false;
        }
        if(m_MotionDirty && !SaveMotionConnections())return false;
        m_Status = "保存しました。次のステージ開始時に本編へ反映されます。";
        return true;
    }
    std::string error;
    if (!Pose::SaveToPath(m_Clip,PosePath(m_Clip.Name),error)) { m_Status = "保存失敗: " + error; return false; }
    m_Dirty = false;
    m_SavedClip = m_Clip;
    m_Status = m_Clip.EnabledInGame ? "保存しました。次のステージ開始時から本編にも反映されます。" : "保存しました。本編への反映はオフです。";
    if(m_PairDirty && !SavePair())return false;
    if(m_ConnectionDirty)
    {
        std::string connectionError;
        if(!WalkAttackConnection::Save(m_Connections,connectionError)){m_Status=connectionError;return false;}
        m_SavedConnections=m_Connections;m_ConnectionDirty=false;
    }
    if(m_MotionDirty && !SaveMotionConnections())return false;
    return true;
}

void AnimationEditorScene::LoadSaved()
{
    CancelSwordRange();m_SwordPointsDirty=true;m_HasSwordBefore=false;m_ShowBeforeSword=false;
    m_DragAxis = -1; m_DragJoint = -1;
    Pose::Clip loaded;
    std::string error;
    if (!Pose::Load(PosePath(m_Clip.Name), loaded, error)) { m_Status = "読込失敗: " + error; return; }
    if (loaded.Model != m_Model || loaded.Name != m_Clip.Name || !m_Mesh.SetPoseEdit(loaded))
    { m_Status = "このモデルの骨格に対応しない編集ファイルです。"; return; }
    m_Clip = std::move(loaded);
    if(!m_LocomotionPreview)m_CompareMesh.SetPoseEdit(m_Clip);
    m_SavedClip = m_Clip;
    m_Dirty = false;
    LoadMotionConnections();
    m_Undo.clear(); m_Redo.clear();
    m_Status = "保存した編集を読み込みました。";
}

void AnimationEditorScene::Remember()
{
    Remember(CaptureSnapshot());
}

AnimationEditorScene::EditorSnapshot AnimationEditorScene::CaptureSnapshot() const
{
    return {m_Clip,m_Connections,m_MotionConnections,m_PairDrafts,m_PairEnd,m_PairStart,m_PairBlend,m_PairDirty,PlannerTuning::Capture()};
}

void AnimationEditorScene::Remember(const EditorSnapshot& before)
{
    if (m_Undo.size() >= 64) m_Undo.erase(m_Undo.begin());
    m_Undo.push_back(before);
    m_Redo.clear();
}

void AnimationEditorScene::ApplySnapshot(const EditorSnapshot& snapshot)
{
    m_Clip=snapshot.Clip;
    m_Connections=snapshot.Connections;
    m_MotionConnections=snapshot.MotionConnections;
    m_PairDrafts=snapshot.PairDrafts;
    m_PairEnd=snapshot.PairEnd;
    m_PairStart=snapshot.PairStart;
    m_PairBlend=snapshot.PairBlend;
    m_PairDirty=snapshot.PairDirty;
    PlannerTuning::Restore(snapshot.Tuning);
    m_ConnectionSelected=-1;
}

void AnimationEditorScene::Changed()
{
    const auto* displayed = m_Mesh.GetPoseEdit(m_Clip.Name);
    const bool speedChanged = displayed && (displayed->PlaybackKeys != m_Clip.PlaybackKeys ||
        displayed->TimeIntervals != m_Clip.TimeIntervals ||
        displayed->SmoothTimeIntervals != m_Clip.SmoothTimeIntervals);
    float cursorSource = 0.0f, pairEndSource = 0.0f;
    if (speedChanged)
    {
        const auto map = m_Mesh.GetClipTimeMap(m_Clip.Name);
        cursorSource = static_cast<float>(map.SourceAtFloatNormalized(m_Time / Duration()));
        pairEndSource = static_cast<float>(map.SourceAtFloatNormalized(m_PairEnd));
    }
    CancelSwordRange();m_SwordPointsDirty=true;m_ShowBeforeSword=false;m_HasSwordBefore=false;
    m_Dirty = !SameEdit(m_Clip, m_SavedClip);
    m_ConnectionDirty = !(m_Connections == m_SavedConnections);
    m_MotionDirty = !(m_MotionConnections == m_SavedMotionConnections);
    m_MotionCandidates.clear();
    m_Status.clear();
    m_Playing = false;
    m_PairPlaying=false;
    m_ShowOriginal = false;
    m_Mesh.SetPoseEdit(m_Clip);
    if (speedChanged)
    {
        const auto map = m_Mesh.GetClipTimeMap(m_Clip.Name);
        m_Time = static_cast<float>(map.NormalizedAtSource(cursorSource)) * Duration();
        m_PairEnd = static_cast<float>(map.NormalizedAtSource(pairEndSource));
    }
    m_Time=std::clamp(m_Time,0.f,Duration());
    if(!m_LocomotionPreview)m_CompareMesh.SetPoseEdit(m_Clip);
}

void AnimationEditorScene::Undo()
{
    if (m_Undo.empty()) return;
    m_Redo.push_back(CaptureSnapshot());
    ApplySnapshot(m_Undo.back()); m_Undo.pop_back(); Changed();
}

void AnimationEditorScene::Redo()
{
    if (m_Redo.empty()) return;
    m_Undo.push_back(CaptureSnapshot());
    ApplySnapshot(m_Redo.back()); m_Redo.pop_back(); Changed();
}

void AnimationEditorScene::TogglePlayback()
{
    const float start=m_IntervalPreview?m_IntervalStart*Duration():0;
    const float end=m_IntervalPreview?m_IntervalEnd*Duration():Duration();
    if (!m_Playing && (m_Time >= end || m_Time<start)) m_Time = start;
    m_Playing = !m_Playing;
}

void AnimationEditorScene::AdvancePreviewTime(float dt)
{
    if(!m_Playing || !std::isfinite(dt) || dt<=0)return;
    const float duration=Duration();
    const float startRatio=std::clamp(m_IntervalStart,0.f,.999f);
    const float start=m_IntervalPreview?startRatio*duration:0;
    const float end=m_IntervalPreview?std::clamp(m_IntervalEnd,startRatio+.001f,1.f)*duration:duration;
    m_Time=(std::max)(m_Time,start)+dt*m_Speed;
    if(m_Time>=end){
        if(m_Loop)m_Time=start+std::fmod(m_Time-start,(std::max)(end-start,.001f));
        else{m_Time=end;m_Playing=false;}
    }
}

void AnimationEditorScene::SeekKey(bool next)
{
    if (!HasSelection()) return;
    const auto track = m_Clip.Tracks.find(m_Mesh.GetNodeName(m_Joint));
    float target = next ? 1.0f : 0.0f;
    const float time = SourceTimeNormalized();
    if (track != m_Clip.Tracks.end()) for (const auto& key : track->second)
    {
        if(!m_Mesh.GetClipTimeMap(m_Clip.Name).ContainsSource(key.Time))continue;
        if (next && key.Time > time + 0.00001f) { target = key.Time; break; }
        if (!next && key.Time < time - 0.00001f) target = key.Time;
    }
    m_Time = static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).NormalizedAtSource(target))*Duration(); m_Playing = false;
}

Pose::Key AnimationEditorScene::SelectedKey() const
{
    const float time = SourceTimeNormalized();
    Pose::Key key;key.Interpolation=2;
    if (HasSelection())
    {
        const auto found = m_Clip.Tracks.find(m_Mesh.GetNodeName(m_Joint));
        if (found != m_Clip.Tracks.end()) key = Pose::SampleKey(found->second, time);
    }
    key.Time = time;
    return key;
}

void AnimationEditorScene::CopySelectedKey()
{
    if (!HasSelection()) return;
    m_CopiedKey = SelectedKey(); m_HasCopiedKey = true;
    m_Status = "選択した関節の位置・角度をコピーしました。時刻や関節を変えて Ctrl+V で貼り付けできます。";
}

void AnimationEditorScene::PasteSelectedKey()
{
    if (!m_HasCopiedKey || !HasSelection()) return;
    Remember();
    Pose::Key key = m_CopiedKey; key.Time = SourceTimeNormalized();
    if(!CanTranslateSelected())key.Position=SelectedKey().Position;
    Pose::SetKey(m_Clip.Tracks[m_Mesh.GetNodeName(m_Joint)], key); Changed();
}

void AnimationEditorScene::DeleteSelectedKey()
{
    if (!HasSelection()) return;
    const auto& name = m_Mesh.GetNodeName(m_Joint);
    const auto found = m_Clip.Tracks.find(name);
    if (found == m_Clip.Tracks.end()) return;
    const float time = SourceTimeNormalized();
    if (std::none_of(found->second.begin(), found->second.end(), [time](const auto& key) { return std::abs(key.Time-time) < 0.00001f; })) return;
    Remember();
    Pose::RemoveKey(m_Clip.Tracks[name], time);
    if (m_Clip.Tracks[name].empty()) m_Clip.Tracks.erase(name);
    Changed();
}

void AnimationEditorScene::FocusSelectedJoint()
{
    if (!HasSelection() || !m_Mesh.IsLastPoseDrawable() || m_Mesh.DidUseBasePoseFallback()) return;
    m_FocusJoint = true;
    m_FocusHeight = 3.0f;
    m_ViewPan=Vector3::Zero;
    m_FocusPoint = Vector3::Transform(m_Mesh.GetNodeModelPosition(m_Joint),m_World);
    m_Distance = (std::min)(m_Distance, 5.0f);

    Vector3 grip, tip;
    bool measured = false;
    if (!m_EditingSword || !SwordFrame(grip, tip, measured)) return;
    const float radius = Vector3::Distance(grip, tip) * 0.5f;
    if (!std::isfinite(radius) || radius <= 0.0f) return;

    // 握りと剣先を囲む球を、狭いほうの画角に余白を取って収める。
    m_FocusPoint = (grip + tip) * 0.5f;
    const float viewWidth = (std::max)(1.0f, static_cast<float>(Application::GetWidth()) - m_PanelWidth);
    const float aspect = viewWidth / (std::max)(1.0f, m_RenderViewportHeight);
    const float halfAngle = std::atan(std::tan(ViewportVerticalFov * 0.5f) * (std::min)(1.0f, aspect) * 0.8f);
    m_Distance = std::clamp(radius / std::sin(halfAngle), 5.0f, 80.0f);
}

void AnimationEditorScene::HandleShortcuts()
{
    // Text fields, dragging and modal dialogs own their keys while active.
    const auto& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsAnyItemActive() || m_DragAxis>=0 || m_ShowDiscardDialog ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
    if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)){
        if(m_LocomotionPreview)SetLocomotionPreview(false);
        else if(m_SwordStart>=0){CancelSwordRange();m_Status="軌道の未確定選択とプレビューを取り消しました。";}
        else{m_HasSelection=false;m_EditingSword=false;}return;
    }
    if (m_LocomotionPreview)
    {
        if (!io.KeyCtrl && !io.KeyAlt && !io.KeySuper && ImGui::IsKeyPressed(ImGuiKey_Space,false))
            m_LocomotionPreviewPlaying=!m_LocomotionPreviewPlaying;
        return;
    }
    if (io.KeyCtrl)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_C, false)) CopySelectedKey();
        if (ImGui::IsKeyPressed(ImGuiKey_V, false)) PasteSelectedKey();
        if (ImGui::IsKeyPressed(ImGuiKey_S, false)) Save();
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) { if (io.KeyShift) Redo(); else Undo(); }
        if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) Redo();
        return;
    }
    if (io.KeyAlt || io.KeySuper) return;
    if(m_GamePreviewMode){
        if(ImGui::IsKeyPressed(ImGuiKey_Space,false))m_GamePreviewPlaying=!m_GamePreviewPlaying;
        if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)){m_GamePreviewPlaying=false;m_GamePreviewTime=(std::max)(0.f,m_GamePreviewTime-1.f/60);}
        if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)){m_GamePreviewPlaying=false;m_GamePreviewTime+=1.f/60;}
        return;
    }
    if(!m_CompareMode){
        if(ImGui::IsKeyPressed(ImGuiKey_W,false) && CanTranslateSelected())m_EditMode=0;
        if(ImGui::IsKeyPressed(ImGuiKey_E,false) && HasSelection())m_EditMode=1;
        if(ImGui::IsKeyPressed(ImGuiKey_R,false))SelectSword();
        if(ImGui::IsKeyPressed(ImGuiKey_L,false) && m_EditingSword && !m_Playing)MarkSwordRange();
    }
    if (m_CompareMode)
    {
        if(ImGui::IsKeyPressed(ImGuiKey_Space,false))
        {m_PairPlaying=!m_PairPlaying;if(m_PairPlaying && (m_PairTime==0 || m_PairTime>=PairDuration()))m_PairTime=.00001f;}
        if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
        {m_PairPlaying=false;m_PairTime=(std::max)(.00001f,(m_PairTime==0?PairLeadSeconds():m_PairTime)-1.f/60);}
        if(ImGui::IsKeyPressed(ImGuiKey_RightArrow))
        {m_PairPlaying=false;m_PairTime=(std::min)(PairDuration(),(m_PairTime==0?PairLeadSeconds():m_PairTime)+1.f/60);}
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) FocusSelectedJoint();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) DeleteSelectedKey();
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) TogglePlayback();
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
    { if (io.KeyShift) SeekKey(false); else { StepFrame(-1); } }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
    { if (io.KeyShift) SeekKey(true); else { StepFrame(1); } }
}

void AnimationEditorScene::Request(int action, int value)
{
    m_RequestedAction = action; m_RequestedValue = value;
    if (m_Dirty || m_PairDirty || m_ConnectionDirty || m_MotionDirty || PlannerTuning::Dirty(0)) m_ShowDiscardDialog = true;
    else ExecuteRequest();
}

void AnimationEditorScene::ExecuteRequest()
{
    if (m_RequestedAction == ChangeModel) m_PendingModel = m_RequestedValue;
    if (m_RequestedAction == ChangeClip) m_PendingClip = m_RequestedValue;
    if (m_RequestedAction == Leave) m_ExitRequested = true;
    if (m_RequestedAction == TestGame) m_TestRequested = true;
    if (m_RequestedAction == Reload) OpenClip(m_ClipIndex);
    if (m_RequestedAction == ChangeAnimationProfile) {
        GameTuning::Player().AnimationSourceMode=static_cast<float>(m_RequestedValue);
        m_PendingModel=m_Model;
    }
    m_RequestedAction = 0;
}

void AnimationEditorScene::EvaluatePose()
{
    if(m_GamePreviewMode){EvaluateGameplayPreview(Application::GetDeltaTime());return;}
    m_Mesh.SetNeutralPreview(m_NeutralPreview);
    m_CompareMesh.SetNeutralPreview(m_NeutralPreview);
    if (m_LocomotionPreview && m_CompareMesh.IsLoaded())
    {
        EvaluateLocomotionPreview(m_LocomotionPreviewPlaying?Application::GetDeltaTime():0.0f);
        return;
    }
    if (m_CompareMode && m_CompareMesh.IsLoaded()) {m_SwordDisplayVariant=0;EvaluatePair(); return; }
    if(m_EditingSword){RefreshSwordPoints();BuildSwordPreview();}
    const int variant=m_ShowBeforeSword&&m_HasSwordBefore?2:m_SwordPreviewReady&&m_ShowSwordPreview?1:0;
    if(variant!=m_SwordDisplayVariant || (variant==1&&m_SwordPreviewRenderDirty)){
        m_Mesh.SetPoseEdit(variant==2?m_SwordBeforeClip:variant==1?m_SwordPreviewClip:m_Clip);
        m_SwordDisplayVariant=variant;m_SwordPreviewRenderDirty=false;
    }
    m_Mesh.SetCrossFadeMethod(static_cast<int>(std::clamp(GameTuning::Animation().CrossFadeMethod,0.f,3.f)));
    if(!m_Playing)m_Mesh.ResetTransitionHistory();
    m_Mesh.SetWeaponCarryPoseEnabled(CanPreviewWeaponCarry());
    m_Mesh.SetEmbeddedWeaponVisible(m_ShowSword);
    m_Mesh.SetPoseEditsEnabled(!m_ShowOriginal);
    m_Mesh.Play(m_Clip.Name, false, 0.0f);
    m_Mesh.SetEditedNormalizedTime(m_Time / Duration());
    m_Mesh.Update(m_Playing?Application::GetDeltaTime():0.0f, (m_Model == 2 || m_Model == DungeonBossAssets::PoseModel) ? 0 : static_cast<int>(GameTuning::Player().SkinningMatrixMode));
}

void AnimationEditorScene::SetLocomotionPreview(bool active)
{
    if(active==m_LocomotionPreview || !m_CompareMesh.IsLoaded())return;
    m_LocomotionPreview=active;
    if(active)
    {
        m_CompareMode=m_Playing=m_PairPlaying=false;
        m_FocusJoint=false;
        m_ViewPan=Vector3::Zero;
        PlayerModelAssets::LoadBlendSpaceSamples(m_CompareMesh,m_Model);
    }
    // The trial comparison uses the same saved edit eligibility as the stage.
    m_CompareMesh.LoadPlayerPoseEdits(m_Model,HasMainMotionProfile(),!active);
    if(!active)m_CompareMesh.SetPoseEdit(m_Clip);
    m_CompareMesh.ClearLocomotionBlendSpace();
    m_CompareMesh.ResetTransitionHistory();
    m_LocomotionPreviewWeights={};
}

void AnimationEditorScene::EvaluateLocomotionPreview(float elapsed)
{
    if(!m_CompareMesh.IsLoaded())return;
    const auto& player=GameTuning::Player();
    const auto& animation=GameTuning::Animation();
    const float walkSpeed=(std::max)(.01f,player.WalkSpeed);
    const float runSpeed=(std::max)(walkSpeed+.01f,player.RunSpeed);
    const float speed=std::clamp(m_LocomotionPreviewSpeed,0.f,runSpeed);
    const float angle=DirectX::XMConvertToRadians(m_LocomotionPreviewDirection);
    const float right=std::sin(angle),forward=std::cos(angle);
    const float enter=std::clamp(player.RunAnimationEnterSpeedRatio,.05f,1.f);
    const float exit=std::clamp(player.RunAnimationExitSpeedRatio,.01f,enter-.01f);
    m_LocomotionPreviewRunning=speed>=runSpeed*(m_LocomotionPreviewRunning?exit:enter);
    m_LocomotionPreviewBackward=PlayerLocomotion::BackwardTravel(forward,right,m_LocomotionPreviewBackward);
    const bool moving=speed>.001f;
    const char* carrier=moving?PlayerLocomotion::MovingClipName(m_LocomotionPreviewRunning,m_LocomotionPreviewBackward):"Idle";
    if(!m_CompareMesh.HasAnimationClip(carrier))
        carrier=PlayerLocomotion::MovingClipName(m_LocomotionPreviewRunning,false);
    if(!m_CompareMesh.HasAnimationClip(carrier))carrier="Idle";

    const float duration=(std::max)(.01f,m_CompareMesh.GetClipDurationSeconds(carrier));
    const float rate=moving?std::clamp(speed/(m_LocomotionPreviewRunning?runSpeed:walkSpeed),.15f,1.5f):
        (std::max)(0.f,animation.IdleSpeed);
    if(elapsed>0)
        m_LocomotionPreviewPhase=std::fmod(m_LocomotionPreviewPhase+elapsed*rate/duration,1.f);
    m_CompareMesh.SetWeaponCarryPoseEnabled(m_Model==0 && m_CompareWeapon.IsLoaded() && m_PreviewWeaponPose);
    m_CompareMesh.SetEmbeddedWeaponVisible(m_ShowSword);
    m_CompareMesh.SetPoseEditsEnabled(!m_ShowOriginal);
    m_CompareMesh.Play(carrier,true,0.f);
    m_CompareMesh.SetCurrentNormalizedTime(m_LocomotionPreviewPhase);
    if(m_LocomotionPreviewBlend)
        m_CompareMesh.SetLocomotionBlendSpace({right,forward,speed,walkSpeed,runSpeed});
    else
        m_CompareMesh.ClearLocomotionBlendSpace();
    m_CompareMesh.Update(0,(m_Model==2 || m_Model==DungeonBossAssets::PoseModel)?0:static_cast<int>(player.SkinningMatrixMode));
    m_LocomotionPreviewWeights=m_CompareMesh.GetLocomotionBlendSpaceWeights();
}

void AnimationEditorScene::Update()
{
    if (m_ExitRequested || m_TestRequested)
    {
        if (m_TestRequested && m_Model < EnemyAnimationAssets::PoseModel)
            GameTuning::Player().UseTemporaryPlayerModel = static_cast<float>(m_Model);
        Game::GetInstance()->ChangeScene(m_TestRequested ? STAGE1 : TITLE);
        return;
    }
    if (m_PendingModel >= 0) { OpenModel(m_PendingModel); m_PendingModel = -1; }
    if (m_PendingClip >= 0) { OpenClip(m_PendingClip); m_PendingClip = -1; }
    if (m_Playing)
    {
        AdvancePreviewTime(Application::GetDeltaTime());
    }
    if (m_CompareMode && m_PairPlaying)
    {
        m_PairTime+=Application::GetDeltaTime()*m_Speed;
        if(m_PairTime>=PairDuration())
        {
            if(m_Loop)m_PairTime=std::fmod(m_PairTime,PairDuration());
            else {m_PairTime=PairDuration();m_PairPlaying=false;}
        }
    }
    EvaluatePose();
    Renderer::SetClearColor(Color(0.075f, 0.09f, 0.12f, 1.0f));
}

void AnimationEditorScene::Draw(Camera*)
{
    const float width = static_cast<float>(Application::GetWidth());
    const float height = static_cast<float>(Application::GetHeight());
    m_PanelWidth = (std::min)(420.0f, width * 0.43f);
    m_TimelineHeight = m_LocomotionPreview || m_GamePreviewMode || m_CompareMode?
        (std::min)(height*.53f,(std::max)(340.0f,ImGui::GetFontSize()*17.f)):(std::min)(240.0f,height*.38f);
    const float viewWidth = (std::max)(1.0f, width - m_PanelWidth);
    m_RenderViewportTop=std::clamp(m_ViewportTop,0.f,(std::max)(0.f,height-m_TimelineHeight-80.f));
    const float viewHeight = (std::max)(1.0f, height - m_TimelineHeight-m_RenderViewportTop);
    m_RenderViewportHeight=viewHeight;
    const auto& tuning = GameTuning::Player();
    const float scale = ModelScale();
    m_World = Matrix::CreateScale(scale) * Matrix::CreateFromYawPitchRoll(
        DirectX::XMConvertToRadians((m_Model == 2 || m_Model == DungeonBossAssets::PoseModel) ? 180.0f : tuning.AnimatedModelYawOffsetDeg),
        DirectX::XMConvertToRadians((m_Model == 2 || m_Model == DungeonBossAssets::PoseModel) ? 0.0f : tuning.AnimatedModelPitchOffsetDeg),
        DirectX::XMConvertToRadians((m_Model == 2 || m_Model == DungeonBossAssets::PoseModel) ? 0.0f : tuning.AnimatedModelRollOffsetDeg));
    if ((!m_Mesh.IsLastPoseDrawable() || m_Mesh.DidUseBasePoseFallback()) && m_FocusJoint)
    { m_FocusJoint=false; m_Distance=12; m_FocusHeight=3; m_ViewPan=Vector3::Zero; }
    const Vector3 focus = (m_FocusJoint
        ? m_FocusPoint + Vector3(0,m_FocusHeight-3.0f,0)
        : Vector3(0, m_FocusHeight, 0)) + m_ViewPan;
    const Vector3 eye = focus + Vector3(std::sin(m_Yaw)*std::cos(m_Pitch), std::sin(m_Pitch), -std::cos(m_Yaw)*std::cos(m_Pitch))*m_Distance;
    m_View = DirectX::XMMatrixLookAtLH(eye, focus, Vector3::UnitY);
    m_Projection = DirectX::XMMatrixPerspectiveFovLH(ViewportVerticalFov, viewWidth/viewHeight, 0.05f, 1000.0f);
    if(m_CompareMode)m_World*=Matrix::CreateTranslation(-2.6f,0,0);
    Renderer::SetWorldMatrix(&m_World);
    Renderer::SetViewMatrix(&m_View);
    Renderer::SetProjectionMatrix(&m_Projection);
    LIGHT light{}; light.Enable = TRUE; light.Direction = Vector4(-0.4f,-0.8f,0.4f,0);
    light.Diffuse = Color(0.85f,0.85f,0.85f,1); light.Ambient = Color(0.5f,0.5f,0.5f,1);
    PointLighting::Constants previewPoints{};
    if (m_LightPreview == 1)
    {
        light.Diffuse = Color(.36f,.39f,.47f,1);
        light.Ambient = Color(.10f,.11f,.14f,1);
    }
    else if (m_LightPreview == 2)
    {
        light.Diffuse = Color(.31f,.30f,.33f,1);
        light.Ambient = Color(.12f,.10f,.11f,1);
        previewPoints.Count = 1;
        previewPoints.Lights[0].PositionRange = {3.0f,3.5f,-1.5f,11.0f};
        previewPoints.Lights[0].ColorIntensity = {1.0f,.58f,.27f,2.0f};
    }
    else if (m_LightPreview == 3)
    {
        light.Direction = Vector4(.25f,-.25f,.93f,0);
        light.Diffuse = Color(.47f,.52f,.64f,1);
        light.Ambient = Color(.09f,.10f,.13f,1);
    }
    Renderer::SetLight(light);
    Renderer::SetPointLights(previewPoints);
    Renderer::SetDepthEnable(true);
    auto* context = Renderer::GetDeviceContext();
    D3D11_VIEWPORT previous[16]{};
    UINT count = 16; context->RSGetViewports(&count, previous);
    const D3D11_VIEWPORT viewport{m_PanelWidth,m_RenderViewportTop,viewWidth,viewHeight,0,1};
    context->RSSetViewports(1,&viewport);
    const auto armor = m_Model >= EnemyAnimationAssets::PoseModel ? ModelPbrTarget::EnemyArmor : ModelPbrTarget::PlayerArmor;
    if(m_GamePreviewMode && m_GamePreview && m_GamePreview->GetBloodMesh())
    {
        Matrix previewWorld=m_GamePreview->GetRenderWorld();Renderer::SetWorldMatrix(&previewWorld);
        m_GamePreview->GetBloodMesh()->Draw(armor);
        m_Weapon.Draw(*m_GamePreview->GetBloodMesh(),previewWorld,m_ShowSword);
        Renderer::SetWorldMatrix(&m_World);
    }
    else if(m_LocomotionPreview && m_CompareMesh.IsLoaded())
    {
        m_CompareMesh.Draw(armor);
        if(m_Model!=DungeonBossAssets::PoseModel)m_CompareWeapon.Draw(m_CompareMesh,m_World,m_ShowSword);
    }
    else
    {
        m_Mesh.Draw(armor);
        if(m_Model!=DungeonBossAssets::PoseModel)m_Weapon.Draw(m_Mesh,m_World,m_ShowSword);
    }
    if(m_CompareMode && m_CompareMesh.IsLoaded())
    {
        Matrix nextWorld=m_World*Matrix::CreateTranslation(5.2f,0,0);
        Renderer::SetWorldMatrix(&nextWorld);
        m_CompareMesh.Draw(armor);
        if(m_Model!=DungeonBossAssets::PoseModel)m_CompareWeapon.Draw(m_CompareMesh,nextWorld,m_ShowSword);
    }
    context->RSSetViewports(count,previous);
}

void AnimationEditorScene::DrawViewport()
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const Vector2 viewportSize(display.x,display.y);
    const auto& displayedMesh=m_GamePreviewMode && m_GamePreview && m_GamePreview->GetBloodMesh()?*m_GamePreview->GetBloodMesh():m_LocomotionPreview?m_CompareMesh:m_Mesh;
    const bool safePose=displayedMesh.IsLastPoseDrawable() && !displayedMesh.DidUseBasePoseFallback();
    // Changing display geometry invalidates the drag's screen-to-local conversion.
    // Keep the edit/history, but end the gesture before reading the new mouse position.
    if (!safePose || (m_LastViewportSize!=Vector2::Zero && viewportSize!=m_LastViewportSize))
    { m_DragAxis=-1; m_DragJoint=-1; m_DragChanged=false; }
    m_LastViewportSize=viewportSize;
    const float width = display.x - m_PanelWidth, height = display.y - m_TimelineHeight;
    ImGui::SetNextWindowPos(ImVec2(m_PanelWidth, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::Begin("##PoseViewport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    if(m_LocomotionPreview)ImGui::TextUnformatted("移動モーションの比較");
    else ImGui::Text("%s  |  %s", ClipLabel(m_ClipIndex), m_ShowOriginal ? "保存編集なし（比較中）" : "編集後の動き");
    ImGui::BeginDisabled(m_DragAxis>=0 || m_GamePreviewMode);
    ImGui::BeginDisabled(m_LocomotionPreview);
    if(ImGui::Checkbox("前後アクションの接続比較",&m_CompareMode))
    {SelectPlannerPage(m_CompareMode?3:1);m_Distance=15;m_ViewPan=Vector3::Zero;}
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_CompareMesh.IsLoaded() || m_Model >= EnemyAnimationAssets::PoseModel);
    bool locomotionPreview=m_LocomotionPreview;
    if(ImGui::Checkbox("移動方式の比較",&locomotionPreview))SetLocomotionPreview(locomotionPreview);
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if(m_CompareMode)
    {
        ImGui::Text("左：%s の末尾／接続再生   右：%s の始端",ClipLabel(m_ClipIndex),ClipLabel(m_NextClipIndex));
        ImGui::TextWrapped("FBXと保存した姿勢補正の比較です。本編の攻撃フェーズ・全身補正・判定・音は「本編へ」で別確認してください。");
    }
    ImGui::BeginDisabled(m_DragAxis>=0);
    if (ImGui::Button("正面")) { m_Yaw=FrontYaw(); m_Pitch=0.15f; }
    ImGui::SameLine(); if (ImGui::Button("右横")) { m_Yaw=FrontYaw()+DirectX::XM_PIDIV2; m_Pitch=0; }
    ImGui::SameLine(); if (ImGui::Button("左横")) { m_Yaw=FrontYaw()-DirectX::XM_PIDIV2; m_Pitch=0; }
    ImGui::SameLine(); if (ImGui::Button("背面")) { m_Yaw=FrontYaw()+DirectX::XM_PI; m_Pitch=0.15f; }
    ImGui::SameLine(); if (ImGui::Button("45度回る")) { m_Yaw+=DirectX::XM_PIDIV4; }
    ImGui::SameLine(); if (ImGui::Button("上")) { m_Yaw=FrontYaw(); m_Pitch=1.35f; }
    ImGui::SameLine(); if (ImGui::Button("視点リセット")) { m_Yaw=FrontYaw(); m_Pitch=0.15f; m_FocusHeight=3; m_Distance=12; m_FocusJoint=false; m_ViewPan=Vector3::Zero; }
    ImGui::SameLine();ImGui::BeginDisabled(m_CompareMode || m_LocomotionPreview || m_GamePreviewMode); ImGui::Checkbox("骨格", &m_ShowSkeleton);ImGui::EndDisabled();
    ImGui::SameLine();ImGui::BeginDisabled(m_GamePreviewMode); ImGui::Checkbox("保存編集なし", &m_ShowOriginal);ImGui::EndDisabled();
    Hint("保存編集だけを外して比較します。剣の握りと有効な構え補正は維持します。編集データは消えません。");
    ImGui::Checkbox("剣を表示", &m_ShowSword);
    Hint("剣だけを隠して手や身体の重なりを確認できます。握りと構えは維持します。プレビュー専用です。");
    ImGui::SameLine();ImGui::Checkbox("形状確認（グレー）",&m_NeutralPreview);
    Hint("腕・脚・関節の形を見やすいニュートラルな面で確認します。OFFで元の材質表示。本編・元メッシュ・UV・テクスチャは変更しません。");
    if (m_Model == 0 || m_Model == EnemyAnimationAssets::PoseModel)
    {
        ImGui::SameLine(); if(ImGui::Checkbox("武器の構え補正", &m_PreviewWeaponPose)){CancelSwordRange();m_SwordPointsDirty=true;}
        Hint("本編の標準モデル用の持ち手補正をプレビューします。攻撃のゲーム専用時間制御や全身補正は「保存して本編へ」で確認してください。");
    }
    ImGui::SameLine();ImGui::BeginDisabled(m_CompareMode || m_LocomotionPreview); ImGui::Checkbox("ギズモ", &m_ShowPositionGizmo);ImGui::EndDisabled();
    ImGui::BeginDisabled(!safePose || m_LocomotionPreview);
    ImGui::SameLine(); if (ImGui::Button("選択部位に寄る [F]")) FocusSelectedJoint();
    ImGui::EndDisabled();
    if (m_FocusJoint) { ImGui::SameLine(); if (ImGui::Button("全身")) { m_FocusJoint=false; m_Distance=12; m_FocusHeight=3; m_ViewPan=Vector3::Zero; } }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(m_DragAxis>=0 || m_CompareMode || m_LocomotionPreview);
    ImGui::BeginDisabled(!CanTranslateSelected());if(ImGui::Button("移動 [W]"))m_EditMode=0;ImGui::EndDisabled();
    ImGui::SameLine();ImGui::BeginDisabled(!HasSelection());if(ImGui::Button("回転 [E]"))m_EditMode=1;ImGui::EndDisabled();
    ImGui::SameLine();if(ImGui::Button("剣方向 [R]"))SelectSword();
    ImGui::SameLine();ImGui::SetNextItemWidth(150);ImGui::Combo("座標",&m_GizmoSpace,"ワールド\0ローカル\0");
    ImGui::EndDisabled();
    ImGui::Text("%s / %s / %s",m_GizmoSpace==0?"WORLD":"LOCAL",m_EditMode==0?"移動":m_EditMode==1?"回転":"剣方向",
        HasSelection()?(m_EditingSword?"剣（右手）":m_Mesh.GetNodeName(m_Joint).c_str()):"選択なし");
    ImGui::TextDisabled(m_LocomotionPreview?"下のグラフをドラッグ: 移動入力 / Space: 再生・停止 / Esc: 比較を閉じる":
        "ハンドル: 編集 / 右ドラッグ: 回転 / 中押しドラッグ: 左右上下 / ホイール: 拡大 / Esc: 解除");
    if (displayedMesh.DidUseBasePoseFallback())
        ImGui::TextColored(ImVec4(1,0.65f,0.35f,1),"位置・角度の補正が大きいため安全な元姿勢を表示中。値を戻してください。");
    const float overlayBottom = ImGui::GetCursorScreenPos().y;
    const float nextTop=std::clamp(overlayBottom,0.f,(std::max)(0.f,height-80.f));
    if(std::abs(nextTop-m_ViewportTop)>.5f && m_DragAxis>=0){m_DragAxis=-1;m_DragJoint=-1;m_DragChanged=false;}
    m_ViewportTop=nextTop;
    const bool hovered = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::GetIO().MousePos.y>overlayBottom;
    auto& io = ImGui::GetIO();
    if(m_GamePreviewMode){UpdateViewportNavigation(hovered);ImGui::End();return;}
    ImDrawList* draw = ImGui::GetWindowDrawList();
    auto project = [&](Vector3 p, bool model, ImVec2& result)
    {
        Vector4 h = Vector4::Transform(Vector4(p.x,p.y,p.z,1), model ? m_World*m_View*m_Projection : m_View*m_Projection);
        if (!std::isfinite(h.x) || !std::isfinite(h.y) || !std::isfinite(h.w) || h.w <= 0.05f) return false;
        result = ImVec2(m_PanelWidth+(h.x/h.w+1)*width*0.5f,m_RenderViewportTop+(1-h.y/h.w)*m_RenderViewportHeight*0.5f);
        return true;
    };
    draw->PushClipRect(ImVec2(m_PanelWidth,overlayBottom),ImVec2(display.x,height),true);
    // A subtle ground reference remains visible when editing foot contacts.
    for (int n=-5;n<=5;++n)
    {
        ImVec2 a,b;
        if (project(Vector3(static_cast<float>(n),0,-5),false,a) && project(Vector3(static_cast<float>(n),0,5),false,b))
            draw->AddLine(a,b,IM_COL32(140,160,180,45));
        if (project(Vector3(-5,0,static_cast<float>(n)),false,a) && project(Vector3(5,0,static_cast<float>(n)),false,b))
            draw->AddLine(a,b,IM_COL32(140,160,180,45));
    }
    float nearest = 100.0f; int picked = -1;
    if (m_ShowSkeleton && safePose && !m_CompareMode && !m_LocomotionPreview)
    {
        for (int i=0;i<static_cast<int>(m_Mesh.GetNodeCount());++i)
        {
            if (m_CommonJointsOnly && i != m_Joint && !DescribeJoint(m_Mesh.GetNodeName(i))) continue;
            ImVec2 a,b;
            if (!project(m_Mesh.GetNodeModelPosition(i),true,a)) continue;
            const int parent=m_Mesh.GetNodeParent(i);
            if (parent>=0 && project(m_Mesh.GetNodeModelPosition(parent),true,b))
                draw->AddLine(a,b,IM_COL32(100,205,230,150),1.5f);
            draw->AddCircleFilled(a,m_HasSelection && i==m_Joint?5.0f:2.5f,m_HasSelection && i==m_Joint?IM_COL32(255,185,65,255):IM_COL32(140,225,245,220));
            const float dx=io.MousePos.x-a.x,dy=io.MousePos.y-a.y,distance=dx*dx+dy*dy;
            if (distance<nearest) { nearest=distance; picked=i; }
            if (m_HasSelection && i==m_Joint) draw->AddText(ImVec2(a.x+8,a.y),IM_COL32(255,210,130,255),JointLabel(m_Mesh.GetNodeName(i)).c_str());
        }
    }
    if(m_CompareMode && m_MotionGhost &&
       MotionConnection::Supported(m_Clip.Name,PlayerModelAssets::Clips[m_NextClipIndex]) &&
       m_CompareMesh.IsLastPoseDrawable()){
        for(int i=0;i<static_cast<int>(m_CompareMesh.GetNodeCount());++i){
            if(!DescribeJoint(m_CompareMesh.GetNodeName(i)))continue;
            ImVec2 a,b;
            if(!project(m_CompareMesh.GetNodeModelPosition(i),true,a))continue;
            const int parent=m_CompareMesh.GetNodeParent(i);
            if(parent>=0 && project(m_CompareMesh.GetNodeModelPosition(parent),true,b))
                draw->AddLine(a,b,IM_COL32(105,230,255,105),1.5f);
            draw->AddCircleFilled(a,2.5f,IM_COL32(115,225,255,170));
        }
        draw->AddText(ImVec2(m_PanelWidth+12,overlayBottom+10),IM_COL32(115,225,255,225),
            "青: 接続先の開始姿勢（同じ位置）");
    }
    if(m_CompareMode && m_MotionCorrectionPreview && m_Mesh.IsMotionConnectionActive()){
        const int support=m_Mesh.GetMotionConnectionSupport();
        if(support>=0){
            Vector3 supportAnchor;
            if(m_Mesh.GetMotionConnectionAnchor(support,supportAnchor)){
                int supportFoot=-1;
                for(int i=0;i<static_cast<int>(m_Mesh.GetNodeCount());++i){
                    const auto& name=m_Mesh.GetNodeName(i);
                    if((support==0 && (name.find("LeftFoot")!=std::string::npos || name.find("Foot.L")!=std::string::npos)) ||
                       (support==1 && (name.find("RightFoot")!=std::string::npos || name.find("Foot.R")!=std::string::npos)))
                    {supportFoot=i;break;}
                }
                ImVec2 marker;
                if(project(supportAnchor,false,marker)){
                    draw->AddCircle(marker,7,IM_COL32(110,255,145,240),16,2.f);
                    Vector3 current;
                    if(supportFoot>=0 && m_Mesh.GetMotionConnectionCurrentContact(support,current)){
                        char label[100];
                        std::snprintf(label,sizeof(label),"支持足の接地点との差 %.3f",Vector3::Distance(current,supportAnchor));
                        draw->AddText(ImVec2(marker.x+9,marker.y-12),IM_COL32(150,255,170,240),label);
                    }
                }
            }
            const int swing=1-support;
            Vector3 start;
            if(m_Mesh.GetMotionConnectionAnchor(swing,start)){
                int foot=-1;
                for(int i=0;i<static_cast<int>(m_CompareMesh.GetNodeCount());++i){
                    const auto& name=m_CompareMesh.GetNodeName(i);
                    if((swing==0 && (name.find("LeftFoot")!=std::string::npos || name.find("Foot.L")!=std::string::npos)) ||
                       (swing==1 && (name.find("RightFoot")!=std::string::npos || name.find("Foot.R")!=std::string::npos)))
                    {foot=i;break;}
                }
                if(foot>=0){
                    Vector3 end=Vector3::Transform(m_CompareMesh.GetNodeModelPosition(foot),m_World);
                    const auto& v=m_MotionConnections.at(PlayerModelAssets::Clips[m_NextClipIndex]).Value;
                    if(!m_Mesh.GetMotionConnectionLanding(end))
                        end+=Vector3(v.LandingSide,0,v.LandingForward);
                    ImVec2 previous{};bool hasPrevious=false;
                    for(int sample=0;sample<=20;++sample){
                        const float u=sample/20.f;
                        Vector3 point=Vector3::Lerp(start,end,u);
                        const float arc=u<v.StepPeak?u/v.StepPeak:(1.f-u)/(1.f-v.StepPeak);
                        point.y+=v.StepLift*std::clamp(arc,0.f,1.f);
                        ImVec2 current;
                        if(project(point,false,current)){
                            if(hasPrevious)draw->AddLine(previous,current,IM_COL32(255,185,80,220),2.f);
                            previous=current;hasPrevious=true;
                        }
                    }
                    ImVec2 marker;
                    if(project(end,false,marker))draw->AddCircle(marker,6,IM_COL32(255,185,80,235),16,2.f);
                }
            }
        }
    }
    m_ViewportPickedJoint=picked;
    if(safePose && !m_CompareMode && !m_LocomotionPreview)DrawPoseGizmo(hovered,overlayBottom);
    draw->PopClipRect();
    ImGui::End();
}

void AnimationEditorScene::DrawLocomotionPreview()
{
    ImGui::TextUnformatted("移動モーション  Blend Space 比較");
    if(ImGui::RadioButton("現行方式",!m_LocomotionPreviewBlend))m_LocomotionPreviewBlend=false;
    ImGui::SameLine();
    if(ImGui::RadioButton("移動モーションの補間",m_LocomotionPreviewBlend))m_LocomotionPreviewBlend=true;
    ImGui::SameLine();
    if(ImGui::Button(m_LocomotionPreviewPlaying?"一時停止 [Space]":"再生 [Space]"))
        m_LocomotionPreviewPlaying=!m_LocomotionPreviewPlaying;
    ImGui::SameLine();ImGui::SetNextItemWidth(105);
    if(ImGui::SliderFloat("位相",&m_LocomotionPreviewPhase,0.f,1.f,"%.3f",ImGuiSliderFlags_AlwaysClamp))
        m_LocomotionPreviewPlaying=false;

    auto& animation=GameTuning::Animation();
    bool enabled=animation.UseLocomotionBlendSpace>=.5f;
    if(ImGui::Checkbox("本編の移動で試す",&enabled)){Remember();animation.UseLocomotionBlendSpace=enabled?1.f:0.f;}
    ImGui::SameLine();
    if(ImGui::Button("移動方式を保存")){
        const bool ok=GameTuning::SaveLocomotionBlendSpaceChoice();if(ok)PlannerTuning::MarkSavedField("Animation.UseLocomotionBlendSpace");
        m_Status=ok?"本編の移動方式を保存しました。":"移動方式を保存できませんでした。";
    }
    ImGui::SameLine();
    if(ImGui::Button("移動方式を読込"))
    {
        if(GameTuning::ReloadLocomotionBlendSpaceChoice())
        {
            PlannerTuning::MarkSavedField("Animation.UseLocomotionBlendSpace");
            m_LocomotionPreviewBlend=animation.UseLocomotionBlendSpace>=.5f;
            m_Status="保存した本編の移動方式を読み込みました。";
        }
        else m_Status="保存した移動方式を読み込めませんでした。";
    }

    const auto& player=GameTuning::Player();
    const float walkSpeed=(std::max)(.01f,player.WalkSpeed);
    const float runSpeed=(std::max)(walkSpeed+.01f,player.RunSpeed);
    ImGui::SetNextItemWidth(125);
    ImGui::SliderFloat("方向 [度]",&m_LocomotionPreviewDirection,-180.f,180.f,"%+.0f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();ImGui::SetNextItemWidth(120);
    ImGui::SliderFloat("速度",&m_LocomotionPreviewSpeed,0.f,runSpeed,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();ImGui::TextDisabled("キャラクター基準");

    const ImVec2 panel(ImGui::GetCursorScreenPos()), room(ImGui::GetContentRegionAvail());
    const float textHeight=ImGui::GetTextLineHeight();
    const float reserve=3.f*ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 size((std::max)(105.f,room.x),std::clamp(room.y-reserve,textHeight*4.5f,textHeight*8.f));
    const float margin=(std::min)(size.x*.24f,(std::max)(43.f,textHeight*2.8f));
    const ImVec2 from(panel.x+margin,panel.y+textHeight+4.f),to(panel.x+size.x-margin,panel.y+size.y-textHeight-8.f);
    const auto point=[&](float direction,float speed) {
        return ImVec2(std::lerp(from.x,to.x,(direction+180.f)/360.f),
            std::lerp(to.y,from.y,std::clamp(speed/runSpeed,0.f,1.f)));
    };
    ImGui::InvisibleButton("##LocomotionBlendGraph",size);
    if(ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const ImVec2 mouse=ImGui::GetIO().MousePos;
        m_LocomotionPreviewDirection=360.f*std::clamp((mouse.x-from.x)/(to.x-from.x),0.f,1.f)-180.f;
        m_LocomotionPreviewSpeed=runSpeed*std::clamp((to.y-mouse.y)/(to.y-from.y),0.f,1.f);
    }

    auto* draw=ImGui::GetWindowDrawList();
    draw->AddRectFilled(panel,ImVec2(panel.x+size.x,panel.y+size.y),IM_COL32(21,27,36,255),5.f);
    const ImU32 grid=IM_COL32(78,90,105,175), axis=IM_COL32(184,198,213,255);
    const char* directionLabels[]={"後 -180","左 -90","前 0","右 +90","後 +180"};
    for(int i=0;i<5;++i)
    {
        const float x=point(-180.f+90.f*i,0).x;
        draw->AddLine(ImVec2(x,from.y),ImVec2(x,to.y),grid);
        draw->AddText(ImVec2(x-ImGui::CalcTextSize(directionLabels[i]).x*.5f,to.y+6.f),axis,directionLabels[i]);
    }
    for(float speed:{0.f,walkSpeed,runSpeed})
    {
        const float y=point(0,speed).y;
        char label[24];
        std::snprintf(label,sizeof(label),"%.1f",speed);
        draw->AddText(ImVec2(panel.x+7.f,y-textHeight*.5f),axis,label);
        draw->AddLine(ImVec2(from.x,y),ImVec2(to.x,y),grid);
    }
    using LocomotionBlendSpace::Tier;
    for(const auto& site:LocomotionBlendSpace::Sites)
    {
        const bool loaded=m_CompareMesh.HasAnimationClip(site.Clip);
        const float speed=site.Lane==Tier::Run?runSpeed:site.Lane==Tier::Walk?walkSpeed:0.f;
        float weight=0;
        for(std::size_t i=0;i<m_LocomotionPreviewWeights.Count;++i)
        {
            const auto& sample=m_LocomotionPreviewWeights.Samples[i];
            if(std::string_view(sample.Clip)==site.Clip){weight=sample.Weight;break;}
        }
        const ImU32 color=weight>0.001f?IM_COL32(245,195,109,255):
            loaded?IM_COL32(126,176,226,255):IM_COL32(102,110,125,255);
        const auto drawSite=[&](float direction) {
            const ImVec2 pos=point(direction,speed);
            draw->AddCircleFilled(pos,3.f+weight*2.f,color);
            const float width=ImGui::CalcTextSize(site.Clip).x;
            const float x=std::clamp(pos.x-width*.5f,panel.x+4.f,(std::max)(panel.x+4.f,panel.x+size.x-width-4.f));
            draw->AddText(ImVec2(x,pos.y-textHeight-3.f),color,site.Clip);
        };
        drawSite(site.Direction);
        if(site.Direction==180.f)drawSite(-180.f);
    }
    const ImVec2 input=point(m_LocomotionPreviewDirection,m_LocomotionPreviewSpeed);
    draw->AddCircle(input,7.f,IM_COL32(133,254,202,255),0,2.f);
    draw->AddCircleFilled(input,2.f,IM_COL32(133,254,202,255));

    if(m_LocomotionPreviewBlend)
    {
        std::ostringstream samples;
        for(std::size_t i=0;i<m_LocomotionPreviewWeights.Count;++i)
        {
            const auto& sample=m_LocomotionPreviewWeights.Samples[i];
            samples<<(i?"  /  ":"")<<sample.Clip<<' '<<static_cast<int>(std::lround(sample.Weight*100.f))<<'%';
        }
        if(m_LocomotionPreviewWeights.UsedFallback)samples<<"  （未読込のサンプルは代替）";
        if(m_LocomotionPreviewWeights.Count==0)samples<<"利用できるサンプルがありません";
        ImGui::TextWrapped("%s",samples.str().c_str());
    }
    else ImGui::Text("現行のクリップ  %s",m_CompareMesh.GetCurrentClipName());

    ImGui::TextDisabled("灰色: 未読込  黄: 使用中  緑: 入力位置。表示方式の切替は本編の設定に反映しません。");
}

void AnimationEditorScene::DrawTimeline()
{
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(m_PanelWidth,display.y-m_TimelineHeight));
    ImGui::SetNextWindowSize(ImVec2(display.x-m_PanelWidth,m_TimelineHeight));
    const ImGuiWindowFlags flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("タイムライン",nullptr,m_LocomotionPreview || m_GamePreviewMode || m_CompareMode?flags & ~ImGuiWindowFlags_NoScrollbar:flags);
    if(m_GamePreviewMode){DrawGameplayPreview();ImGui::End();return;}
    if(m_LocomotionPreview) {DrawLocomotionPreview();ImGui::End();return;}
    if(m_CompareMode) {DrawPairTimeline();ImGui::End();return;}
    ImGui::BeginDisabled(m_DragAxis>=0);
    if (ImGui::Button(m_Playing?"一時停止 [Space]":"再生 [Space]")) TogglePlayback();
    ImGui::SameLine(); if (ImGui::Button("停止・先頭")) { m_Time=0; m_Playing=false; }
    ImGui::SameLine(); if (ImGui::Button("< 1コマ")) { StepFrame(-1); }
    ImGui::SameLine(); if (ImGui::Button("1コマ >")) { StepFrame(1); }
    ImGui::SameLine(); ImGui::Checkbox("ループ",&m_Loop);
    ImGui::SameLine();ImGui::Checkbox("区間のみ確認",&m_IntervalPreview);
    ImGui::SameLine(); if (ImGui::Button("末尾")) { m_Time=Duration(); m_Playing=false; }
    if(m_IntervalPreview){
        ImGui::SetNextItemWidth(100);ImGui::SliderFloat("始端 [比率]",&m_IntervalStart,0,(std::max)(0.f,m_IntervalEnd-.001f),"%.3f");
        ImGui::SameLine();if(ImGui::Button("ここを始端"))m_IntervalStart=(std::min)(m_Time/Duration(),m_IntervalEnd-.001f);
        ImGui::SameLine();ImGui::SetNextItemWidth(100);ImGui::SliderFloat("終端 [比率]",&m_IntervalEnd,m_IntervalStart+.001f,1,"%.3f");
        ImGui::SameLine();if(ImGui::Button("ここを終端"))m_IntervalEnd=(std::max)(m_Time/Duration(),m_IntervalStart+.001f);
        ImGui::TextDisabled("確認用の一時区間です。本編・FBX・保存した姿勢は変更しません。");
    }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##PoseTime",&m_Time,0,Duration(),"%.3f 秒",ImGuiSliderFlags_AlwaysClamp)) m_Playing=false;
    ImGui::SetNextItemWidth(95);
    float seconds = m_Time;
    if (ImGui::InputFloat("秒", &seconds, 0, 0, "%.3f") && std::isfinite(seconds))
    { m_Time = std::clamp(seconds, 0.0f, Duration()); m_Playing = false; }
    ImGui::SameLine(); ImGui::Text("/ %.3f 秒（%.1f コマ / %.0ffps）", Duration(), m_Time*m_TimelineFPS,m_TimelineFPS);
    ImGui::SameLine(); ImGui::SetNextItemWidth(105);
    int frame=static_cast<int>(std::lround(m_Time*m_TimelineFPS));
    if (ImGui::InputInt("コマへ移動",&frame,1,10))
    { m_Time=std::clamp(static_cast<float>(frame)/m_TimelineFPS,0.0f,Duration()); m_Playing=false; }
    ImGui::SameLine();ImGui::SetNextItemWidth(85);
    int fpsIndex=m_TimelineFPS==30?0:m_TimelineFPS==60?1:2;
    if(ImGui::Combo("編集fps",&fpsIndex,"30\0" "60\0" "120\0")){m_TimelineFPS=fpsIndex==0?30.f:fpsIndex==1?60.f:120.f;CancelSwordRange();m_SwordPointsDirty=true;}
    ImGui::SetNextItemWidth(115);
    ImGui::SliderFloat("確認用の再生速度",&m_Speed,0.1f,2.0f,"%.2fx",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine(); if (ImGui::Button("0.25倍")) m_Speed=0.25f;
    ImGui::SameLine(); if (ImGui::Button("0.5倍")) m_Speed=0.5f;
    ImGui::SameLine(); if (ImGui::Button("1倍")) m_Speed=1.0f;
    ImGui::TextDisabled("この倍率は確認用です。本編用の速度は左の「コマごとの再生速度」で調整します。");
    if (HasSelection())
    {
        const auto found=m_Clip.Tracks.find(m_Mesh.GetNodeName(m_Joint));
        if (ImGui::Button("< 前のキー")) SeekKey(false);
        ImGui::SameLine(); if (ImGui::Button("次のキー >")) SeekKey(true);
        ImGui::SameLine(); ImGui::TextDisabled("オレンジの点 = 選択中の関節の記録");
        const ImVec2 start=ImGui::GetCursorScreenPos();
        const float width=(std::max)(11.0f,ImGui::GetContentRegionAvail().x);
        ImGui::InvisibleButton("##PoseKeys",ImVec2(width,30));
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(start,ImVec2(start.x+width,start.y+30),IM_COL32(28,35,45,255),4);
        const auto timeMap=m_Mesh.GetClipTimeMap(m_Clip.Name);
        for(std::size_t index=0;index<m_Clip.TimeIntervals.size();++index){
            const auto& interval=m_Clip.TimeIntervals[index];
            if(!interval.Enabled || !timeMap.ContainsSource(interval.Begin))continue;
            const float a=static_cast<float>(timeMap.NormalizedAtSource(interval.Begin));
            const float b=static_cast<float>(timeMap.NormalizedAtSource(interval.End));
            const ImU32 color=static_cast<int>(index)==m_SelectedTimeInterval?
                IM_COL32(255,190,75,185):IM_COL32(88,174,220,120);
            draw->AddRectFilled(ImVec2(start.x+5+a*(width-10),start.y+2),
                ImVec2(start.x+5+b*(width-10),start.y+11),color);
        }
        if(m_SwordStart>=0&&m_SwordEnd>=0&&!m_SwordPoints.empty()){
            const float a=m_SwordPoints[(std::min)(m_SwordStart,m_SwordEnd)].Seconds/Duration();
            const float b=m_SwordPoints[(std::max)(m_SwordStart,m_SwordEnd)].Seconds/Duration();
            draw->AddRectFilled(ImVec2(start.x+5+a*(width-10),start.y),ImVec2(start.x+5+b*(width-10),start.y+30),IM_COL32(150,105,210,100));
        }
        for(int f:{m_SwordStart,m_SwordEnd})if(f>=0&&f<static_cast<int>(m_SwordPoints.size())){
            const float x=start.x+5+m_SwordPoints[f].Seconds/Duration()*(width-10);
            const ImU32 color=f==m_SwordStart?IM_COL32(100,255,150,255):IM_COL32(255,115,185,255);
            draw->AddLine(ImVec2(x,start.y),ImVec2(x,start.y+30),color,2);
            draw->AddText(ImVec2(x+3,start.y),color,std::to_string(f).c_str());
        }
        for (int n=0;n<=10;++n)
        {
            const float x=start.x+5+static_cast<float>(n)*0.1f*(width-10);
            draw->AddLine(ImVec2(x,start.y+22),ImVec2(x,start.y+30),IM_COL32(100,115,130,180));
        }
        if (found!=m_Clip.Tracks.end()) for (const auto& k:found->second)
        {
            const auto map=m_Mesh.GetClipTimeMap(m_Clip.Name);
            if(!map.ContainsSource(k.Time))continue;
            const float x=start.x+5+static_cast<float>(map.NormalizedAtSource(k.Time))*(width-10);
            draw->AddCircleFilled(ImVec2(x,start.y+15),5,IM_COL32(255,180,60,255));
        }
        const float cursor=start.x+5+(m_Time/Duration())*(width-10);
        draw->AddLine(ImVec2(cursor,start.y),ImVec2(cursor,start.y+30),IM_COL32(255,255,255,240),2);
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            float t=std::clamp((ImGui::GetIO().MousePos.x-start.x-5)/(width-10),0.0f,1.0f);
            if (found!=m_Clip.Tracks.end()) for (const auto& k:found->second)
                if (const auto map=m_Mesh.GetClipTimeMap(m_Clip.Name);map.ContainsSource(k.Time) && std::abs(map.NormalizedAtSource(k.Time)-t)*(width-10)<8) { t=static_cast<float>(map.NormalizedAtSource(k.Time)); break; }
            m_Time=t*Duration(); m_Playing=false;
        }
    }
    ImGui::EndDisabled();
    ImGui::End();
}

float AnimationEditorScene::PairLeadSeconds() const
{
    return (std::min)(.6f, EffectivePair().End*Duration());
}

float AnimationEditorScene::PairDuration() const
{
    const char* target = PlayerModelAssets::Clips[m_NextClipIndex];
    const auto pair = EffectivePair();
    float remaining = 0.0f;
    if (UsesSavedComboPair(target)) SampleComboDestination(target, pair.Start, 0.0f, &remaining);
    else remaining = (1.0f - pair.Start) * m_CompareMesh.GetEditedClipDurationSeconds(target);
    return (std::max)(.01f, PairLeadSeconds() + remaining);
}

MotionConnection::Context AnimationEditorScene::MotionContext(const char* target) const
{
    return {m_Model,m_Mesh.GetSkeletonSignature(),m_Clip.Name,target,
        m_Mesh.GetClipSourcePath(m_Clip.Name),m_CompareMesh.GetClipSourcePath(target),
        m_Mesh.GetClipDurationSeconds(m_Clip.Name),m_CompareMesh.GetClipDurationSeconds(target)};
}

void AnimationEditorScene::LoadMotionConnections()
{
    m_MotionConnections.clear();
    m_MotionCandidates.clear();
    if(m_Model<EnemyAnimationAssets::PoseModel){
        for(const char* target:PlayerModelAssets::Clips){
            if(!MotionConnection::Supported(m_Clip.Name,target))continue;
            const auto context=MotionContext(target);
            MotionConnection::Entry saved;
            std::string error;
            if(MotionConnection::Load(context,saved,error))m_MotionConnections.emplace(target,std::move(saved));
            else if(std::filesystem::exists(MotionConnection::Path(context)))m_Status=error;
        }
    }
    m_SavedMotionConnections=m_MotionConnections;
    m_MotionDirty=false;
}

bool AnimationEditorScene::SaveMotionConnections()
{
    for(const auto& [target,entry]:m_SavedMotionConnections){
        if(m_MotionConnections.contains(target))continue;
        std::string error;
        if(!MotionConnection::Remove(entry.Source,error)){m_Status=error;return false;}
    }
    for(const auto& [target,entry]:m_MotionConnections){
        const auto previous=m_SavedMotionConnections.find(target);
        if(previous!=m_SavedMotionConnections.end() && previous->second==entry)continue;
        std::string error;
        if(!MotionConnection::Save(entry,error)){m_Status=error;return false;}
    }
    m_SavedMotionConnections=m_MotionConnections;
    m_MotionDirty=false;
    return true;
}

void AnimationEditorScene::LoadPair()
{
    m_PairDrafts.clear();
    std::ifstream in(Pose::FilePath(PosePath(m_Clip.Name)+".pair"));
    ReadPair(in);
    SelectPair(m_NextClipIndex);
}

bool AnimationEditorScene::ReadPair(std::istream& in)
{
    std::string selected;
    if (!Pose::ReadPairs(in, m_Model, m_Mesh.GetSkeletonSignature(), PlayerModelAssets::Clips, selected, m_PairDrafts))
        return false;
    if(m_Model==DungeonBossAssets::PoseModel)
        std::erase_if(m_PairDrafts,[](const auto& pair){const auto& value=pair.second;
            return value.End!=1.f || value.Start!=0.f || value.Blend>.5f;});

    for(int next=0;next<ClipCount;++next)
        if(selected==PlayerModelAssets::Clips[next] && m_CompareMesh.HasAnimationClip(selected))
        {m_NextClipIndex=next;break;}
    return true;
}

bool AnimationEditorScene::UsesSavedComboPair(const char* target) const
{
    const auto source = m_Mesh.GetClipSourcePath(m_Clip.Name);
    return m_Model == 0 && PlayerCombo::TransitionAttack(m_Clip.Name, target) != 0 && !source.empty() &&
        !PlayerAnimationProfile::IsHistoricalSource(source) && m_CompareMesh.HasAnimationClip(target);
}

bool AnimationEditorScene::UsesSavedAttackIdlePair(const char* target) const
{
    if (m_Model >= EnemyAnimationAssets::PoseModel || !AnimationTransition::AttackToIdle(m_Clip.Name, target)) return false;
    const auto source = m_Mesh.GetClipSourcePath(m_Clip.Name);
    return !source.empty() && !PlayerAnimationProfile::IsHistoricalSource(source) && m_CompareMesh.HasAnimationClip(target);
}

AnimationTimeMap::Map AnimationEditorScene::ComboClipTimeMap(const CpuSkinnedMesh& mesh, const std::string& clip) const
{
    const auto* edit = mesh.GetPoseEdit(clip);
    std::string error;
    return edit && edit->EnabledInGame && Pose::CanApplyTimelineInGame(*edit, error) ? mesh.GetClipTimeMap(clip) : AnimationTimeMap::Map{};
}

AnimationEditorScene::PairSettings AnimationEditorScene::EffectivePair() const
{
    if(m_Model==DungeonBossAssets::PoseModel)return {1.f,0.f,m_PairBlend};
    const char* target = PlayerModelAssets::Clips[m_NextClipIndex];
    if(const auto motion=m_MotionConnections.find(target);motion!=m_MotionConnections.end() &&
       MotionConnection::Compatible(motion->second.Source,MotionContext(target))){
        const auto& value=motion->second.Value;
        return {value.SourceSeconds/(std::max)(.01f,Duration()),
            value.TargetSeconds/(std::max)(.01f,m_CompareMesh.GetEditedClipDurationSeconds(target)),
            value.BlendSeconds};
    }
    if (m_Model == 0 && m_Clip.Name == "Walk" && std::string_view(target) == "Attack01")
    {
        WalkAttackConnection::Key key;
        const float sourcePhase = static_cast<float>(m_Mesh.GetClipTimeMap("Walk").SourceAtFloatNormalized(m_PairEnd));
        if (WalkAttackConnection::Evaluate(m_Connections, sourcePhase, key))
        {
            const float end=WalkAttackStartupEnd();
            return {m_PairEnd, std::clamp(key.Target,0.f,end-.001f),
                (std::min)(key.Blend,WalkAttackStartupSeconds(m_Mesh))};
        }
        return {m_PairEnd,0.f,(std::min)(GameTuning::Action().WalkAttackBlendSec,
            WalkAttackStartupSeconds(m_Mesh))};
    }
    if (UsesSavedAttackIdlePair(target))
    {
        const auto& animation = GameTuning::Animation();
        const int attack = PlayerCombo::ClipAttack(m_Clip.Name);
        const auto& phase = attack == 1 ? animation.Attack1Phase : attack == 2 ? animation.Attack2Phase : animation.Attack3Phase;
        const float activeStart = std::clamp(phase.AEnd, .01f, .97f);
        const float activeEnd = std::clamp(phase.BEnd, activeStart + .01f, .99f);
        const auto map = m_Mesh.GetClipTimeMap(m_Clip.Name);
        return {(std::max)(m_PairEnd, static_cast<float>(map.NormalizedAtSource(activeEnd))), m_PairStart, m_PairBlend};
    }
    if (!UsesSavedComboPair(target)) return {m_PairEnd, m_PairStart, m_PairBlend};

    const auto& animation = GameTuning::Animation();
    const auto& action = GameTuning::Action();
    const auto& sourcePhase = m_Clip.Name == "Attack01" ? animation.Attack1Phase : animation.Attack3Phase;
    const bool toAttack2 = PlayerCombo::ClipAttack(target) == 2;
    const auto& targetPhase = toAttack2 ? animation.Attack2Phase : animation.Attack3Phase;
    const auto sourceMap = ComboClipTimeMap(m_Mesh, m_Clip.Name);
    const auto targetMap = ComboClipTimeMap(m_CompareMesh, target);
    const float activeStart = std::clamp(sourcePhase.AEnd, .01f, .97f);
    const auto cut = AnimationTransition::ProtectComboFrames({
        static_cast<float>(sourceMap.SourceAtFloatNormalized(m_PairEnd)),
        static_cast<float>(targetMap.SourceAtFloatNormalized(m_PairStart))},
        std::clamp(sourcePhase.BEnd, activeStart + .01f, .99f), std::clamp(targetPhase.AEnd, .01f, .97f));
    return {static_cast<float>(sourceMap.NormalizedAtSource(cut.SourceEnd)),
        static_cast<float>(targetMap.NormalizedAtSource(cut.TargetStart)),
        AnimationTransition::ComboBlendSeconds(m_PairBlend,
            toAttack2 ? action.Attack2AnticipationSec : action.Attack3AnticipationSec)};
}

float AnimationEditorScene::SampleComboDestination(const char* clip, float start, float elapsed, float* duration) const
{
    const auto& action = GameTuning::Action();
    const auto& animation = GameTuning::Animation();
    const int attack = PlayerCombo::ClipAttack(clip);
    const bool attack2 = attack == 2;
    const auto& phase = attack2 ? animation.Attack2Phase : animation.Attack3Phase;
    const auto& response = action.Response[attack - 1];
    const float a = std::clamp(phase.AEnd, .01f, .97f);
    const float b = std::clamp(phase.BEnd, a + .01f, .99f);
    const auto* speed = m_CompareMesh.GetGameplaySpeedMap(clip);
    const float originalStart = std::clamp(attack2 ? animation.Attack2StartNormalizedTime : animation.Attack3StartNormalizedTime,
        0.f, (std::min)(.40f, a - .001f));
    const float startup = (attack2 ? action.Attack2AnticipationSec : action.Attack3AnticipationSec) *
        AnimationTimeMap::PhaseDurationScale(speed, originalStart, a);
    const float active = (std::max)(.01f, (attack2 ? action.Attack2ActiveSec : action.Attack3ActiveSec) *
        AnimationTimeMap::PhaseDurationScale(speed, a, b));
    const float recovery = attack2 ? action.Attack2RecoverySec : action.Attack3RecoverySec;
    const float recoverySpeed = std::clamp(phase.CSpeed * response.RecoveryRate, .10f, 8.0f);
    AnimationTimeMap::Map recoveryMap;
    if (const auto* edit = m_CompareMesh.GetPoseEdit(clip); edit && edit->EnabledInGame && (speed || !edit->Timeline.IsIdentity()))
    {
        std::string error;
        AnimationTimeMap::Edit mapped;
        if (Pose::CanApplyTimelineInGame(*edit, error) && AnimationTimeMap::RecoveryEdit(edit->Timeline, b, recoverySpeed, mapped, error))
            recoveryMap.Set(mapped, speed ? AnimationTimeMap::RecoverySpeedKeys(edit->PlaybackKeys, b, recoverySpeed) :
                std::vector<AnimationTimeMap::SpeedKey>{},
                AnimationTimeMap::RecoveryIntervals(edit->TimeIntervals,b,recoverySpeed,edit->SourceDurationSeconds),
                1.,edit->SmoothTimeIntervals,error);
    }
    const float recoverySeconds = recovery * static_cast<float>(recoveryMap.Length());
    if (duration) *duration = startup + active + recoverySeconds;
    if (elapsed < startup)
    {
        const auto map = ComboClipTimeMap(m_CompareMesh, clip);
        const float cut = static_cast<float>(map.SourceAtFloatNormalized(start));
        return AnimationTimeMap::RetimePose(speed, cut, a, AnimationTransition::ComboStartupPose(cut, a,
            elapsed, startup, phase.ASpeed * response.StartupRate));
    }
    elapsed -= startup;
    if (elapsed < active)
        return AnimationTimeMap::RetimePose(speed, a, b, std::lerp(a, b, AnimationTransition::AttackPhaseProgress(elapsed / active,
            std::clamp(phase.BSpeed * response.SwingRate, .5f, 2.0f))));
    const auto progress = static_cast<float>(recoveryMap.SourceAtFloatNormalized((elapsed - active) / (std::max)(recoverySeconds, .001f)));
    return std::lerp(b, 1.0f, AnimationTransition::AttackPhaseProgress(progress, recoverySpeed));
}

void AnimationEditorScene::WritePair(std::ostream& out) const
{
    out<<"GLOAM_PAIR_2 "<<m_Model<<' '<<m_Mesh.GetSkeletonSignature()<<' '
        <<std::quoted(PlayerModelAssets::Clips[m_NextClipIndex])<<' '<<m_PairDrafts.size()<<'\n'
        <<std::setprecision(9);
    for(const auto& [clip,settings]:m_PairDrafts)
        out<<std::quoted(clip)<<' '<<settings.End<<' '<<settings.Start<<' '<<settings.Blend<<'\n';
}

void AnimationEditorScene::SelectPair(int nextClip)
{
    m_NextClipIndex=nextClip;
    m_PairTime=0;
    m_PairPlaying=false;
    const char* target=PlayerModelAssets::Clips[nextClip];
    if(const auto saved=m_PairDrafts.find(target);saved!=m_PairDrafts.end())
    {
        const auto& settings=saved->second;
        m_PairEnd=settings.End;
        m_PairStart=settings.Start;
        // Legacy .pair coordinates omit speed keys. Convert through source
        // frames so an edit to the speed curve cannot move a saved cut.
        if (!m_Clip.PlaybackKeys.empty())
            m_PairEnd = static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).NormalizedAtSource(
                m_Mesh.GetClipCutMap(m_Clip.Name).SourceAtFloatNormalized(settings.End)));
        if (const auto* edit = m_CompareMesh.GetPoseEdit(target); edit && !edit->PlaybackKeys.empty())
            m_PairStart = static_cast<float>(m_CompareMesh.GetClipTimeMap(target).NormalizedAtSource(
                m_CompareMesh.GetClipCutMap(target).SourceAtFloatNormalized(settings.Start)));
        m_PairBlend=settings.Blend;
        return;
    }

    const auto& animation=GameTuning::Animation();
    if(m_Model==DungeonBossAssets::PoseModel){
        m_PairEnd=1;m_PairStart=0;m_PairBlend=PairGameBlendSeconds();return;
    }
    const int comboAttack=PlayerCombo::TransitionAttack(m_Clip.Name,target);
    const bool parryFollowUp=AnimationTransition::ParryFollowUp(m_Clip.Name,target);
    m_PairEnd=1;
    if(parryFollowUp)
    {
        const float duration=(std::max)(.01f,m_Mesh.GetClipDurationSeconds(m_Clip.Name));
        const auto map=m_Mesh.GetClipTimeMap(m_Clip.Name);
        m_PairEnd=static_cast<float>(map.NormalizedAtSource(PlayerDefense::ParryCueDuration(duration)/duration));
    }
    m_PairStart=comboAttack==2?animation.Attack2StartNormalizedTime:
        comboAttack==3 || parryFollowUp?animation.Attack3StartNormalizedTime:0;
    m_PairBlend=PairGameBlendSeconds();
}

void AnimationEditorScene::RememberPairDraft()
{
    const char* target = PlayerModelAssets::Clips[m_NextClipIndex];
    PairSettings settings{m_PairEnd, m_PairStart, m_PairBlend};
    if (!m_Clip.PlaybackKeys.empty())
        settings.End = static_cast<float>(m_Mesh.GetClipCutMap(m_Clip.Name).NormalizedAtSource(
            m_Mesh.GetClipTimeMap(m_Clip.Name).SourceAtFloatNormalized(m_PairEnd)));
    if (const auto* edit = m_CompareMesh.GetPoseEdit(target); edit && !edit->PlaybackKeys.empty())
        settings.Start = static_cast<float>(m_CompareMesh.GetClipCutMap(target).NormalizedAtSource(
            m_CompareMesh.GetClipTimeMap(target).SourceAtFloatNormalized(m_PairStart)));
    m_PairDrafts[target] = settings;
    m_PairDirty=true;
}

bool AnimationEditorScene::SavePair()
{
    if(!m_Mesh.IsLoaded())return false;
    if(m_Model==DungeonBossAssets::PoseModel)
        for(const auto& [name,value]:m_PairDrafts)
            if(value.End!=1.f || value.Start!=0.f || !std::isfinite(value.Blend) || value.Blend<0 || value.Blend>.5f)
            {m_Status="ボスの接続時間は0～0.5秒です。不正な設定は保存せず、旧データを保持しました。";return false;}
    const auto path=Pose::FilePath(PosePath(m_Clip.Name)+".pair");
    std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);
    if(ec){m_Status="比較設定の保存先を作成できませんでした。";return false;}
    auto temporary=path;temporary+=L".tmp";
    std::ofstream out(temporary);
    WritePair(out);
    out.flush();
    if(!out){m_Status="比較設定の保存に失敗しました。前の比較設定は保持されます。";return false;}
    out.close();
    std::string backupError;const auto utf8=path.u8string();
    if(!Pose::BackupExistingFile(std::string(utf8.begin(),utf8.end()),backupError)){m_Status=backupError;return false;}
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
    {m_Status="比較設定の置き換えに失敗しました。前の比較設定は保持されます。";return false;}
    m_PairDirty=false;
    return true;
}

float* AnimationEditorScene::PairGameBlendValue() const
{
    if (m_Model >= EnemyAnimationAssets::PoseModel) return nullptr;
    if(m_NextClipIndex<0 || m_NextClipIndex>=ClipCount)return nullptr;
    const std::string source=m_Clip.Name,target=PlayerModelAssets::Clips[m_NextClipIndex];
    if(AnimationTransition::Locomotion(source) && AnimationTransition::Locomotion(target))
        return &GameTuning::Animation().LocomotionBlendSec;
    if(AnimationTransition::ParryFollowUp(source,target))
        return &PlayerDefense::ParryBlendSec();
    const int comboAttack=PlayerCombo::TransitionAttack(source,target);
    if(comboAttack==2)return &GameTuning::Animation().Attack3To2VisualBlendSec;
    if(comboAttack==3)return &GameTuning::Animation().Attack2To3BlendSec;
    if(source.starts_with("Attack") && target=="Idle")return &GameTuning::Action().AttackIdleBlendSec;
    if(source.starts_with("Dodge") && target=="Idle")return &GameTuning::Animation().DodgeExitBlendSec;
    return nullptr;
}

float AnimationEditorScene::PairGameBlendSeconds() const
{
    if(m_Model==DungeonBossAssets::PoseModel)return EnemyTransition::BossSeconds(m_Clip.Name,
        PlayerModelAssets::Clips[m_NextClipIndex],GameTuning::Animation(),GameTuning::Enemy(true),.16f);
    const auto& animation=GameTuning::Animation();
    const float* setting=PairGameBlendValue();
    if(setting==&animation.Attack3To2VisualBlendSec)return animation.GetAttack3To2VisualBlendSec();
    return setting?*setting:animation.ActionExitBlendSec;
}

void AnimationEditorScene::ApplyPairBlendToGame()
{
    Remember();
    float* value=PairGameBlendValue();
    if(!value){m_Status="この組合せの本編接続時間への反映は未対応です。";return;}
    if(!std::isfinite(m_PairBlend)){m_Status="接続時間が不正なため反映しませんでした。";return;}
    *value=m_PairBlend=std::clamp(m_PairBlend,0.f,1.f);
    if(value==&GameTuning::Animation().LocomotionBlendSec)
        m_Status="歩き・走り・後ろ移動・停止に共通の接続時間へ反映しました。保持する場合は本編の調整値を保存してください。";
    else if(value==&GameTuning::Animation().Attack3To2VisualBlendSec)
        m_Status="攻撃3から攻撃2への見た目の補間時間を反映しました。保持する場合は本編の調整値を保存してください。";
    else if(value==&PlayerDefense::ParryBlendSec())
    {
        *value=m_PairBlend=std::clamp(m_PairBlend,.02f,.20f);
        m_Status="パリィからコンボ2段目への接続時間を反映しました。保持する場合は本編の調整値を保存してください。";
    }
    else
        m_Status="本編の接続時間へ反映しました。保持する場合は本編の調整値を保存してください。";
}

void AnimationEditorScene::ApplyPairTrimToGame()
{
    Remember();
    const char* target=PlayerModelAssets::Clips[m_NextClipIndex];
    if(!AnimationTransition::SupportsGameplayTrim(m_Clip.Name,target))
    {
        m_Status="この組合せのカットは比較再生で確認できます。";
        return;
    }
    if(!std::isfinite(m_PairEnd) || !std::isfinite(m_PairStart))
    {
        m_Status="カットの時刻が不正です。";
        return;
    }
    const AnimationTransition::Trim trim{
        static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).SourceAtFloatNormalized(m_PairEnd)),
        static_cast<float>(m_CompareMesh.GetClipTimeMap(target).SourceAtFloatNormalized(m_PairStart))
    };
    if(GameTuning::SetTransitionTrim(m_Clip.Name,target,trim))
        m_Status="この接続のカットを本編へ反映しました。保持する場合は本編の調整値を保存してください。";
    else
        m_Status="本編に反映できる時刻の範囲を確認してください。";
}

void AnimationEditorScene::EvaluatePair()
{
    const int mode=(m_Model==2 || m_Model==DungeonBossAssets::PoseModel)?0:static_cast<int>(GameTuning::Player().SkinningMatrixMode);
    const char* next=PlayerModelAssets::Clips[m_NextClipIndex];
    WalkAttackConnection::Key connectionKey;
    const bool walkAttackPair=m_Model==0 && m_Clip.Name=="Walk" && std::string_view(next)=="Attack01";
    const bool keyedWalkAttack = walkAttackPair &&
        WalkAttackConnection::Evaluate(m_Connections,
            static_cast<float>(m_Mesh.GetClipTimeMap("Walk").SourceAtFloatNormalized(m_PairEnd)),connectionKey);
    const auto motion=m_MotionConnections.find(next);
    const bool motionPair=motion!=m_MotionConnections.end() &&
        MotionConnection::Compatible(motion->second.Source,MotionContext(next));
    const int blendMethod=m_Model==DungeonBossAssets::PoseModel ?
        EnemyTransition::BossMethod(m_Clip.Name,next,GameTuning::Animation()) : keyedWalkAttack ?
        (connectionKey.Method>=0?connectionKey.Method:AnimationTransition::WalkAttackQuintic) :
        (motionPair ? 1 : walkAttackPair ?
            AnimationTransition::WalkAttackQuintic:GameTuning::Animation().ResolveBlendMethod(m_Clip.Name,next));
    m_Mesh.SetPoseEdit(m_Clip);
    const auto pair = EffectivePair();
    const bool liveCombo = UsesSavedComboPair(next);
    for(auto* mesh:{&m_Mesh,&m_CompareMesh})
    {
        mesh->SetWeaponCarryPoseEnabled(CanPreviewWeaponCarry());
        mesh->SetEmbeddedWeaponVisible(m_ShowSword);
        mesh->SetPoseEditsEnabled(!m_ShowOriginal);
        mesh->SetCrossFadeMethod(blendMethod);
    }
    m_CompareMesh.Play(next,false,0,true,0);
    if (liveCombo) m_CompareMesh.SetCurrentNormalizedTime(SampleComboDestination(next, pair.Start, 0.0f));
    else if (walkAttackPair) m_CompareMesh.SetCurrentNormalizedTime(pair.Start);
    else m_CompareMesh.SetEditedNormalizedTime(pair.Start);
    m_CompareMesh.Update(0,mode);
    if(motionPair && m_MotionPreviewMode==1){
        m_Mesh.Play(next,false,0,true,0);
        const float duration=(std::max)(.01f,m_Mesh.GetEditedClipDurationSeconds(next));
        m_Mesh.SetEditedNormalizedTime(pair.Start+m_PairTime/duration);
        m_Mesh.Update(0,mode);
        return;
    }
    m_Mesh.Play(m_Clip.Name,false,0,true,0);
    const float lead=PairLeadSeconds();
    const bool sequential=m_PairTime>0;
    const float sourceTime=sequential && m_PairTime<lead?
        (std::max)(0.f,pair.End*Duration()-lead)+m_PairTime:pair.End*Duration();
    m_Time=sourceTime;
    const bool playingNext=sequential && m_PairTime>=lead;
    const bool offsetBlend=blendMethod==AnimationTransition::IncomingMotionOffset;
    const auto sourceMap = liveCombo ? ComboClipTimeMap(m_Mesh, m_Clip.Name) : m_Mesh.GetClipTimeMap(m_Clip.Name);
    const auto setSourceTime = [&](float seconds) {
        m_Mesh.SetCurrentNormalizedTime(static_cast<float>(sourceMap.SourceAtFloatNormalized(seconds / Duration())));
    };
    if(motionPair && m_MotionPreviewMode==0){
        setSourceTime(std::clamp(pair.End*Duration()-lead+m_PairTime,0.f,pair.End*Duration()));
        m_Mesh.Update(0,mode);
        return;
    }
    if(offsetBlend && playingNext)
    {
        m_Mesh.ResetTransitionHistory();
        if (liveCombo) { setSourceTime(sourceTime); m_Mesh.Update(0, mode); }
        else m_Mesh.SampleWorkshopPose(sourceTime/Duration(),mode);
    }
    else if(blendMethod==AnimationTransition::WalkAttackQuintic && playingNext){
        m_Mesh.ResetTransitionHistory();
        setSourceTime((std::max)(0.f,sourceTime-2.f/60.f));m_Mesh.Update(0,mode);
        setSourceTime((std::max)(0.f,sourceTime-1.f/60.f));m_Mesh.Update(1.f/60.f,mode);
        setSourceTime(sourceTime);m_Mesh.Update(1.f/60.f,mode);
    }
    else if(blendMethod==2 || blendMethod==3){
        m_Mesh.ResetTransitionHistory();
        setSourceTime((std::max)(0.f,sourceTime-1.f/60));m_Mesh.Update(0,mode);
        setSourceTime(sourceTime);m_Mesh.Update(1.f/60,mode);
    }else{setSourceTime(sourceTime);m_Mesh.Update(0,mode);}
    if(playingNext)
    {
        const float elapsed=m_PairTime-lead;
        if(motionPair && m_MotionCorrectionPreview){
            auto preview=motion->second;
            if(std::string_view(next)=="Attack01")
                MotionConnection::LimitToStartup(preview,WalkAttackStartupSeconds(m_CompareMesh));
            m_Mesh.BeginMotionConnection(m_World,preview,pair.End*Duration());
        }
        if (walkAttackPair)
        {
            const auto& footstep=GameTuning::Action();
            m_Mesh.BeginWalkAttackContact(m_World,
                static_cast<float>(m_Mesh.GetClipTimeMap("Walk").SourceAtFloatNormalized(m_PairEnd)),
                footstep.WalkLeftFootNormalizedTime,footstep.WalkRightFootNormalizedTime,
                WalkAttackStartupSeconds(m_Mesh),keyedWalkAttack?connectionKey.Support:-1,
                keyedWalkAttack?connectionKey.Lift:.12f);
        }
        if(walkAttackPair && blendMethod==AnimationTransition::WalkAttackQuintic){
            constexpr float h=1.f/240.f;
            const auto sampleAt=[&](float time){return WalkAttackPreviewSample(m_Mesh,pair.Start,time,keyedWalkAttack);};
            const float first=sampleAt(0),second=sampleAt(h),third=sampleAt(2*h);
            m_Mesh.SetTransitionPhaseDynamics((second-first)/h,(third-2.f*second+first)/(h*h));
        }
        m_Mesh.Play(next,false,0,true,pair.Blend);
        if(walkAttackPair && blendMethod==AnimationTransition::WalkAttackQuintic){
            m_Mesh.SetCurrentNormalizedTime(pair.Start);
            m_Mesh.Update(0,mode);
        }
        const float duration=(std::max)(.01f,m_CompareMesh.GetEditedClipDurationSeconds(next));
        // Initialize the pose-offset reference at the cut even when scrubbing into the blend.
        if (offsetBlend && pair.Blend > 0)
        {
            if (liveCombo)
            {
                m_Mesh.SetCurrentNormalizedTime(SampleComboDestination(next, pair.Start, 0.0f));
                m_Mesh.Update(0, mode);
            }
            else m_Mesh.SampleWorkshopPose(walkAttackPair ?
                static_cast<float>(m_Mesh.GetClipTimeMap(next).NormalizedAtSource(pair.Start)) : pair.Start,mode);
        }
        if (liveCombo) m_Mesh.SetCurrentNormalizedTime(SampleComboDestination(next, pair.Start, elapsed));
        else if (walkAttackPair)
        {
            const float startup=WalkAttackStartupSeconds(m_Mesh);
            const float end=WalkAttackStartupEnd();
            m_Mesh.SetCurrentNormalizedTime(elapsed<startup?
                WalkAttackPreviewSample(m_Mesh,pair.Start,elapsed,keyedWalkAttack):
                end+(1.f-end)*std::clamp((elapsed-startup)/duration,0.f,1.f));
        }
        else m_Mesh.SetEditedNormalizedTime(pair.Start+elapsed/duration);
        m_Mesh.Update(elapsed,mode);
        if(!offsetBlend)m_Mesh.Update(0,mode);
    }
}

void AnimationEditorScene::DrawWalkAttackConnections()
{
    ImGui::SeparatorText("歩き → 通常攻撃1 / 入力フレーム別の接続");
    const int sourceFrames=(std::max)(1,static_cast<int>(std::lround(m_Connections.Source.WalkSeconds*m_TimelineFPS)));
    const int targetFrames=(std::max)(1,static_cast<int>(std::lround(m_Connections.Source.AttackSeconds*m_TimelineFPS)));
    const auto sourceMap=m_Mesh.GetClipTimeMap("Walk");
    int frame=std::clamp(static_cast<int>(std::lround(
        sourceMap.SourceAtFloatNormalized(m_PairEnd)*sourceFrames)),0,sourceFrames-1);
    ImGui::SetNextItemWidth((std::max)(160.f,ImGui::GetContentRegionAvail().x-170.f));
    if(ImGui::SliderInt("入力フレーム",&frame,0,sourceFrames-1))
    {
        m_PairEnd=static_cast<float>(sourceMap.NormalizedAtSource(static_cast<double>(frame)/sourceFrames));
        m_PairPlaying=false;m_PairTime=0;
    }
    const float phase=static_cast<float>(sourceMap.SourceAtFloatNormalized(m_PairEnd));
    WalkAttackConnection::Key evaluated;
    const bool hasValue=WalkAttackConnection::Evaluate(m_Connections,phase,evaluated);
    ImGui::Text("入力 F%d / %.3f秒 / 位相 %.3f",frame,phase*m_Connections.Source.WalkSeconds,phase);
    if(hasValue)
        ImGui::Text("接続先 F%d / %.3f秒  補間 %.3f秒  %s",static_cast<int>(std::lround(evaluated.Target*targetFrames)),
            evaluated.Target*m_Connections.Source.AttackSeconds,evaluated.Blend,
            m_ConnectionDirty?"変更あり・未保存":"保存済み");
    else ImGui::TextDisabled("キーなし: 従来の接続を使用します。入力待ちはしません。");
    ImGui::TextDisabled("未設定フレームは前後のキーを周期の端まで補間。支え足と補間方式は近いキーを採用。");

    if(ImGui::Button("この入力フレームにキーを追加"))
    {
        const auto before=CaptureSnapshot();
        WalkAttackConnection::Key key=hasValue?evaluated:WalkAttackConnection::Key{};
        key.Input=static_cast<float>(frame)/sourceFrames;
        auto& keys=m_Connections.Keys;
        auto location=std::lower_bound(keys.begin(),keys.end(),key.Input,
            [](const auto& candidate,float value){return candidate.Input<value;});
        if(location!=keys.end() && std::abs(location->Input-key.Input)<.00001f)
            m_ConnectionSelected=static_cast<int>(location-keys.begin());
        else
        {
            Remember(before);
            m_ConnectionSelected=static_cast<int>(location-keys.begin());
            keys.insert(location,key);
            Changed();
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_Connections.Keys.empty());
    if(ImGui::Button("キーをすべて削除"))
    {
        Remember();m_Connections.Keys.clear();m_ConnectionSelected=-1;Changed();
    }
    ImGui::EndDisabled();
    for(int index=0;index<static_cast<int>(m_Connections.Keys.size());++index)
    {
        const auto& key=m_Connections.Keys[index];
        char label[100]{};
        std::snprintf(label,sizeof(label),"入力 F%03d → 攻撃 F%03d / %.3f秒##key%d",
            static_cast<int>(std::lround(key.Input*sourceFrames)),
            static_cast<int>(std::lround(key.Target*targetFrames)),key.Blend,index);
        if(ImGui::Selectable(label,m_ConnectionSelected==index))
        {
            m_ConnectionSelected=index;
            m_PairEnd=static_cast<float>(sourceMap.NormalizedAtSource(key.Input));
            m_PairStart=key.Target;m_PairBlend=key.Blend;
            m_PairTime=0;m_PairPlaying=false;
        }
    }
    if(m_ConnectionSelected>=0 && m_ConnectionSelected<static_cast<int>(m_Connections.Keys.size()))
    {
        auto& key=m_Connections.Keys[m_ConnectionSelected];
        ImGui::SeparatorText("選択中の接続キー");
        const float startupEnd=std::clamp(GameTuning::Animation().Attack1Phase.AEnd,.01f,.97f);
        const float maxStart=(std::min)(.20f,startupEnd-.001f);
        float target=key.Target*m_Connections.Source.AttackSeconds;
        const auto targetBefore=CaptureSnapshot();
        const bool targetChanged=ImGui::SliderFloat("攻撃の開始時刻 [秒]",&target,0.f,maxStart*m_Connections.Source.AttackSeconds,"%.3f");
        if(ImGui::IsItemActivated())Remember(targetBefore);
        if(targetChanged){key.Target=std::clamp(target/m_Connections.Source.AttackSeconds,0.f,maxStart);Changed();}
        ImGui::TextDisabled("攻撃 F%d / 正規化 %.3f。予備動作内のみ。攻撃判定の時刻は変更しません。",
            static_cast<int>(std::lround(key.Target*targetFrames)),key.Target);
        const auto blendBefore=CaptureSnapshot();
        const bool blendChanged=ImGui::SliderFloat("接続時間 [秒]",&key.Blend,0.f,.40f,"%.3f");
        if(ImGui::IsItemActivated())Remember(blendBefore);
        if(blendChanged)Changed();
        const auto methodBefore=CaptureSnapshot();
        int method=key.Method+1;
        const bool methodChanged=ImGui::Combo("補間方式",&method,
            "5次慣性補間（既定）\0頂点で混ぜる\0関節の姿勢を混ぜる\0動きの速さを引き継ぐ\0上半身の速度を引き継ぐ\0姿勢差を減衰\0" "5次慣性補間\0");
        if(methodChanged){Remember(methodBefore);key.Method=method-1;Changed();}
        const auto supportBefore=CaptureSnapshot();
        int support=key.Support+1;
        const bool supportChanged=ImGui::Combo("支え足",&support,"接地位相から自動\0左足\0右足\0");
        if(supportChanged){Remember(supportBefore);key.Support=support-1;Changed();}
        const auto liftBefore=CaptureSnapshot();
        const bool liftChanged=ImGui::SliderFloat("踏み替え足の高さ [ゲーム距離]",&key.Lift,0.f,.40f,"%.3f");
        if(ImGui::IsItemActivated())Remember(liftBefore);
        if(liftChanged)Changed();
        if(ImGui::Button("選択キーを削除"))
        {
            Remember();m_Connections.Keys.erase(m_Connections.Keys.begin()+m_ConnectionSelected);
            m_ConnectionSelected=-1;Changed();
        }
    }
    ImGui::Separator();
    if(ImGui::Button(m_PairPlaying?"接続プレビューを停止":"入力フレームから繰り返し再生"))
    {m_PairPlaying=!m_PairPlaying;if(m_PairPlaying)m_PairTime=.00001f;}
    ImGui::SameLine();if(ImGui::Button("< 1コマ"))
    {m_PairPlaying=false;m_PairTime=(std::max)(.00001f,m_PairTime-1.f/60.f);}
    ImGui::SameLine();if(ImGui::Button("1コマ >"))
    {m_PairPlaying=false;m_PairTime=(std::min)(PairDuration(),m_PairTime+1.f/60.f);}
    ImGui::SameLine();ImGui::Checkbox("反復",&m_Loop);
    ImGui::SetNextItemWidth(-1);
    if(ImGui::SliderFloat("##WalkAttackPairTime",&m_PairTime,.00001f,PairDuration(),"接続 %.3f秒"))m_PairPlaying=false;
    ImGui::TextDisabled("Ctrl+Z / Ctrl+Y: キーの追加・削除・値の編集を元に戻す・やり直す。");
}

void AnimationEditorScene::FindMotionCandidates()
{
    m_MotionCandidates.clear();
    const char* target=PlayerModelAssets::Clips[m_NextClipIndex];
    const auto found=m_MotionConnections.find(target);
    if(found==m_MotionConnections.end())return;
    const float previousTime=m_PairTime;
    const int previousMode=m_MotionPreviewMode;
    m_MotionPreviewMode=2;m_PairTime=0;
    EvaluatePair();
    const auto findJoint=[&](const CpuSkinnedMesh& mesh,const char* a,const char* b){
        for(int i=0;i<static_cast<int>(mesh.GetNodeCount());++i){
            const auto& name=mesh.GetNodeName(i);
            if(name.find(a)!=std::string::npos || name.find(b)!=std::string::npos)return i;
        }
        return -1;
    };
    const int root=findJoint(m_Mesh,"Hips","Pelvis");
    const int joints[4]={findJoint(m_Mesh,"LeftFoot","Foot.L"),
        findJoint(m_Mesh,"RightFoot","Foot.R"),
        findJoint(m_Mesh,"LeftLeg","Shin.L"),
        findJoint(m_Mesh,"RightLeg","Shin.R")};
    bool valid=root>=0;
    for(int joint:joints)valid&=joint>=0;
    Matrix sourceRootTransform;
    if(valid)valid=m_Mesh.GetNodeModelTransform(root,sourceRootTransform);
    if(valid){
        const float scale=ModelScale();
        Vector3 reference[4];
        const Matrix sourceToHip=sourceRootTransform.Invert();
        for(int j=0;j<4;++j)
            reference[j]=Vector3::Transform(m_Mesh.GetNodeModelPosition(joints[j]),sourceToHip)*scale;
        const float targetDuration=(std::max)(.01f,m_CompareMesh.GetEditedClipDurationSeconds(target));
        const float limit=(std::min)({targetDuration*.20f,.5f,targetDuration});
        m_CompareMesh.Play(target,false,0,true,0);
        for(float seconds=0;seconds<=limit+.0001f;seconds+=1.f/60.f){
            m_CompareMesh.SampleWorkshopPose(seconds/targetDuration);
            Matrix targetRootTransform;
            if(!m_CompareMesh.GetNodeModelTransform(root,targetRootTransform))continue;
            const Matrix targetToHip=targetRootTransform.Invert();
            float cost=0;
            for(int j=0;j<4;++j){
                const Vector3 relative=Vector3::Transform(
                    m_CompareMesh.GetNodeModelPosition(joints[j]),targetToHip)*scale;
                cost+=Vector3::DistanceSquared(relative,reference[j])*(j<2?1.f:.25f);
            }
            {
                Vector3 a=Vector3::TransformNormal(Vector3::UnitZ,sourceRootTransform);
                Vector3 b=Vector3::TransformNormal(Vector3::UnitZ,targetRootTransform);
                if(a.LengthSquared()>1e-6f && b.LengthSquared()>1e-6f){a.Normalize();b.Normalize();cost+=.25f*(1.f-a.Dot(b));}
            }
            // A low foot alone is not evidence of contact. Source contact is
            // authored; the target's horizontal velocity also enters cost.
            for(int side=0;side<2;++side){
                const bool sourceContact=found->second.Value.SourceSeconds>=found->second.Value.ContactStart[side] &&
                    found->second.Value.SourceSeconds<=found->second.Value.ContactEnd[side];
                const Vector3 foot=m_CompareMesh.GetNodeModelPosition(joints[side]);
                m_CompareMesh.SampleWorkshopPose((std::min)(targetDuration,seconds+1.f/120.f)/targetDuration);
                const Vector3 next=m_CompareMesh.GetNodeModelPosition(joints[side]);
                const float speed=Vector3::Distance(foot,next)*scale*120.f;
                if(sourceContact && speed>.35f)cost+=.08f*(std::min)(speed,4.f);
                m_CompareMesh.SampleWorkshopPose(seconds/targetDuration);
            }
            m_MotionCandidates.emplace_back(seconds,cost);
        }
        std::sort(m_MotionCandidates.begin(),m_MotionCandidates.end(),
            [](const auto& a,const auto& b){return a.second<b.second;});
        std::vector<std::pair<float,float>> separated;
        for(const auto& candidate:m_MotionCandidates){
            if(std::none_of(separated.begin(),separated.end(),[&](const auto& other){
                return std::abs(other.first-candidate.first)<2.f/60.f;}))
                separated.push_back(candidate);
            if(separated.size()==3)break;
        }
        m_MotionCandidates=std::move(separated);
    }
    m_PairTime=previousTime;m_MotionPreviewMode=previousMode;EvaluatePair();
}

void AnimationEditorScene::DrawMotionConnections()
{
    const char* target=PlayerModelAssets::Clips[m_NextClipIndex];
    const auto context=MotionContext(target);
    if(context.FromFile.empty() || context.ToFile.empty())return;
    ImGui::SeparatorText("モーション接続編集");
    auto found=m_MotionConnections.find(target);
    if(found==m_MotionConnections.end()){
        ImGui::TextWrapped("この組合せには接続設定がありません。本編は従来の補間を使います。");
        if(ImGui::Button("この組合せの接続設定を作成")){
            Remember();
            MotionConnection::Entry entry;entry.Source=context;
            entry.Value.SourceSeconds=(std::min)(context.FromDuration,m_PairEnd*Duration());
            entry.Value.TargetSeconds=(std::min)(context.ToDuration*.20f,m_PairStart*context.ToDuration);
            entry.Value.BlendSeconds=std::clamp(m_PairBlend,0.f,.5f);
            entry.Value.BodyAssistMax=.20f;
            for(int side=0;side<2;++side)entry.Value.ContactEnd[side]=context.FromDuration;
            m_MotionConnections[target]=entry;Changed();
        }
        return;
    }
    auto value=found->second.Value;
    const auto edit=[&](const char* label,float& field,float low,float high,float speed=.005f){
        const auto before=CaptureSnapshot();
        ImGui::SetNextItemWidth(170);
        const bool changed=ImGui::DragFloat(label,&field,speed,low,high,"%.3f",ImGuiSliderFlags_AlwaysClamp);
        if(ImGui::IsItemActivated())Remember(before);
        return changed;
    };
    bool changed=false;
    changed|=edit("遷移元の接続時刻 [秒]",value.SourceSeconds,0,context.FromDuration);
    ImGui::TextDisabled("本編では回避終了時の表示姿勢を接続元に使います。この時刻は工房の比較基準です。");
    const float targetLimit=(std::min)(context.ToDuration,.5f);
    changed|=edit("遷移先の開始時刻 [秒]",value.TargetSeconds,0,target==std::string_view("Attack01")?
        (std::min)(targetLimit,context.ToDuration*std::clamp(GameTuning::Animation().Attack1Phase.AEnd,.01f,.97f)-.001f):targetLimit);
    changed|=edit("接続時間 [秒]",value.BlendSeconds,0,.5f);
    const auto contactBefore=CaptureSnapshot();
    if(ImGui::Checkbox("接地補正を使う",&value.ContactEnabled)){
        Remember(contactBefore);changed=true;
    }
    ImGui::SameLine();ImGui::Checkbox("補正ありで比較",&m_MotionCorrectionPreview);
    ImGui::SameLine();ImGui::Checkbox("姿勢を重ねる",&m_MotionGhost);
    ImGui::TextDisabled("同じカメラ・再生時刻で補正を切り替えます。ゲームの回避・攻撃判定時刻は変えません。");
    int mode=m_MotionPreviewMode;
    if(ImGui::RadioButton("遷移元のみ",&mode,0) || ImGui::RadioButton("遷移先のみ",&mode,1) ||
       ImGui::RadioButton("接続を再生",&mode,2))m_MotionPreviewMode=mode;
    if(ImGui::Button(m_PairPlaying?"一時停止":"繰り返し再生")){
        m_PairPlaying=!m_PairPlaying;if(m_PairPlaying && m_PairTime>=PairDuration())m_PairTime=.00001f;
    }
    ImGui::SameLine();if(ImGui::Button("< 1コマ")){m_PairPlaying=false;m_PairTime=(std::max)(.00001f,m_PairTime-1.f/m_TimelineFPS);}
    ImGui::SameLine();if(ImGui::Button("1コマ >")){m_PairPlaying=false;m_PairTime=(std::min)(PairDuration(),m_PairTime+1.f/m_TimelineFPS);}
    ImGui::SameLine();ImGui::Checkbox("反復",&m_Loop);
    ImGui::SetNextItemWidth(-1);
    if(ImGui::SliderFloat("接続タイムライン [秒]",&m_PairTime,.00001f,PairDuration(),"%.3f"))m_PairPlaying=false;
    {
        const ImVec2 origin=ImGui::GetCursorScreenPos();
        const float width=(std::max)(80.f,ImGui::GetContentRegionAvail().x);
        const float duration=PairDuration();
        const float begin=PairLeadSeconds()/duration;
        const float finish=(std::min)(1.f,(PairLeadSeconds()+value.BlendSeconds)/duration);
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin,ImVec2(origin.x+width,origin.y+14),IM_COL32(38,48,62,255));
        draw->AddRectFilled(ImVec2(origin.x+width*begin,origin.y),
            ImVec2(origin.x+width*finish,origin.y+14),IM_COL32(220,145,75,210));
        draw->AddLine(ImVec2(origin.x+width*begin,origin.y-2),ImVec2(origin.x+width*begin,origin.y+16),IM_COL32(255,210,130,255),2);
        draw->AddLine(ImVec2(origin.x+width*finish,origin.y-2),ImVec2(origin.x+width*finish,origin.y+16),IM_COL32(255,210,130,255),2);
        ImGui::Dummy(ImVec2(width,18));
    }
    if(ImGui::InputFloat("時刻を直接指定 [秒]",&m_PairTime,.016667f,.1f,"%.3f")){
        m_PairTime=std::clamp(m_PairTime,.00001f,PairDuration());m_PairPlaying=false;
    }
    ImGui::TextDisabled("開始 %.3f秒 / 接続終了 %.3f秒",PairLeadSeconds(),PairLeadSeconds()+value.BlendSeconds);
    ImGui::SeparatorText("接地と支持足");
    for(int side=0;side<2;++side){
        ImGui::PushID(side);
        ImGui::TextUnformatted(side==0?"左足":"右足");ImGui::SameLine();
        changed|=edit("接地開始 [秒]",value.ContactStart[side],0,context.FromDuration);
        value.ContactEnd[side]=(std::max)(value.ContactEnd[side],value.ContactStart[side]);
        ImGui::SameLine();changed|=edit("接地終了 [秒]",value.ContactEnd[side],value.ContactStart[side],context.FromDuration);
        changed|=edit("接地点の足ボーンローカルX",value.ContactLocal[side][0],-20,20,.05f);
        changed|=edit("接地点の足ボーンローカルY",value.ContactLocal[side][1],-20,20,.05f);
        changed|=edit("接地点の足ボーンローカルZ",value.ContactLocal[side][2],-20,20,.05f);
        ImGui::PopID();
    }
    int support=value.Support+1;
    if(ImGui::Combo("支持足",&support,"自動\0左足\0右足\0固定しない\0")){Remember();value.Support=support-1;changed=true;}
    if(value.Support>=0 && value.Support<2 &&
       (value.SourceSeconds<value.ContactStart[value.Support] ||
        value.SourceSeconds>value.ContactEnd[value.Support]))
        ImGui::TextColored(ImVec4(1,.35f,.25f,1),"指定した支持足は接続開始時に接地指定外です。");
    changed|=edit("固定の強さ",value.Strength,0,1);
    changed|=edit("固定開始 [秒]",value.HoldStart,0,.5f);
    changed|=edit("解除開始 [秒]",value.ReleaseStart,0,.5f);
    changed|=edit("解除時間 [秒]",value.ReleaseSeconds,0,.5f);
    changed|=edit("最大補正距離 [ゲーム距離]",value.MaxCorrection,0,1.5f);
    changed|=edit("足裏の向き保持",value.SoleRotation,0,1);
    ImGui::SeparatorText("遊脚の踏み替え");
    changed|=edit("踏み替え開始 [秒]",value.StepStart,0,.5f);
    value.StepEnd=(std::max)(value.StepEnd,value.StepStart);
    changed|=edit("踏み替え終了 [秒]",value.StepEnd,value.StepStart,.5f);
    changed|=edit("持ち上げ高さ [ゲーム距離]",value.StepLift,0,.5f);
    changed|=edit("頂点位置 [0–1]",value.StepPeak,.05f,.95f);
    changed|=edit("着地の左右補正",value.LandingSide,-.5f,.5f);
    changed|=edit("着地の前後補正",value.LandingForward,-.5f,.5f);
    changed|=edit("足先の向き [度]",value.ToeYaw,-90,90,.5f);
    changed|=edit("踏み替えの入り",value.StepEaseIn,0,1);
    changed|=edit("踏み替えの抜け",value.StepEaseOut,0,1);
    ImGui::SeparatorText("腰の表示補正");
    changed|=edit("腰の高さ",value.HipHeight,-.25f,.25f);
    changed|=edit("腰の左右",value.HipSide,-.25f,.25f);
    changed|=edit("腰の前後",value.HipForward,-.25f,.25f);
    changed|=edit("腰の向き [度]",value.HipYaw,-20,20,.5f);
    changed|=edit("支持足へ寄せる体の最大補正 [ゲーム距離]",value.BodyAssistMax,0,.25f);
    if(m_MotionCorrectionPreview && m_Mesh.IsMotionConnectionActive()){
        const int selected=m_Mesh.GetMotionConnectionSupport();
        Vector3 anchor,current;
        if(selected>=0 && m_Mesh.GetMotionConnectionAnchor(selected,anchor) &&
           m_Mesh.GetMotionConnectionCurrentContact(selected,current)){
            const float error=Vector3::Distance(anchor,current);
            ImGui::Text("支持足の接地点誤差: %.3f ゲーム距離",error);
            if(error>.05f && m_PairTime-PairLeadSeconds()<=value.ReleaseStart)
                ImGui::TextColored(ImVec4(1,.35f,.25f,1),
                    "支持足が届きません。開始姿勢・腰・接続時間を再調整してください。");
        }
    }
    ImGui::SeparatorText("近い開始姿勢の候補");
    if(ImGui::Button("先頭0.5秒以内を検索"))FindMotionCandidates();
    for(size_t index=0;index<m_MotionCandidates.size();++index){
        const auto [seconds,cost]=m_MotionCandidates[index];
        ImGui::PushID(static_cast<int>(index));
        ImGui::Text("候補 %zu: %.3f秒 / 姿勢差 %.3f",index+1,seconds,cost);
        ImGui::SameLine();
        if(ImGui::Button("採用")){
            Remember();value.TargetSeconds=seconds;changed=true;
        }
        ImGui::PopID();
    }
    ImGui::TextDisabled("腰基準の左右の足・膝・向きと足速度を比較。候補は手動で再調整できます。");
    if(changed){
        auto entry=found->second;entry.Value=value;
        if(MotionConnection::Valid(entry)){m_MotionConnections[target]=entry;Changed();}
    }
    if(ImGui::Button("この接続を保存")){
        if(SaveMotionConnections())m_Status="モーション接続を保存しました。次のステージから本編に反映されます。";
    }
    ImGui::SameLine();
    if(ImGui::Button("この接続設定を解除")){
        Remember();m_MotionConnections.erase(target);Changed();
    }
    ImGui::TextDisabled("Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z。ドラッグ1回が1操作です。");
}

void AnimationEditorScene::DrawPairTimeline()
{
    if(m_Model < EnemyAnimationAssets::PoseModel && PlayerCombo::ClipAttack(m_Clip.Name)!=0)
        ImGui::TextDisabled("本編のコンボ順  攻撃1 → 攻撃3 → 攻撃2");
    ImGui::SetNextItemWidth(200);
    if(ImGui::BeginCombo("次の動作",ClipLabel(m_NextClipIndex)))
    {
        for(int i=0;i<ClipCount;++i)
        {
            const bool available=!m_CompareMesh.GetClipSourcePath(PlayerModelAssets::Clips[i]).empty();
            ImGui::BeginDisabled(!available);
            if(ImGui::Selectable(ClipLabel(i),i==m_NextClipIndex) && i!=m_NextClipIndex) {
                Remember();
                SelectPair(i);
                m_PairDirty=true;
            }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();if(ImGui::Button("静止姿勢を比較")){m_PairTime=0;m_PairPlaying=false;}
    const char* target=PlayerModelAssets::Clips[m_NextClipIndex];
    if(m_Model==DungeonBossAssets::PoseModel)
    {
        ImGui::TextWrapped("ボス専用の接続: %s → %s",ClipLabel(m_ClipIndex),ClipLabel(m_NextClipIndex));
        ImGui::TextDisabled("適用先: 次のステージのボス / %s",m_PairDirty?"未保存":"保存値または初期値");
        ImGui::TextWrapped("元の動作と攻撃判定の時刻は保ち、姿勢のずれだけを滑らかに解消します。長くするとゆっくりつながり、短くすると素早く切り替わります。");
        const auto before=CaptureSnapshot();
        const bool changed=ImGui::DragFloat("動作をつなぐ時間 [秒]",&m_PairBlend,.005f,0,.5f,"%.3f",ImGuiSliderFlags_AlwaysClamp);
        if(ImGui::IsItemActivated())Remember(before);
        if(changed){
            if(std::isfinite(m_PairBlend)){
                m_PairBlend=std::clamp(m_PairBlend,0.f,.5f);m_PairTime=0;m_PairPlaying=false;RememberPairDraft();
            }else{m_PairBlend=before.PairBlend;m_Status="接続時間に有限の数値を指定してください。変更前の値を保持しました。";}
        }
        ImGui::TextWrapped("本編の上限: 攻撃開始は予備動作の長さ / 被弾時は 0.06 秒。");
        ImGui::TextWrapped("ここでは接続を元モーションの秒数で確認します。戦闘の予備動作・振り・後隙は、左上の「攻撃の時間・入力の受け付けを調整」でボス専用に調整できます。");
        if(ImGui::Button("この接続を保存して本編へ")){
            RememberPairDraft();
            if(SavePair()){
                EnemyTransition::LoadBossPairs(m_Mesh,DungeonBossAssets::Clips);
                m_Status="ボスの接続を保存しました。次のステージで使用します。元アニメーションは変更していません。";
            }
        }
        ImGui::SameLine();if(ImGui::Button("最後の保存値へ戻す")){Remember();LoadPair();m_PairDirty=false;}
        if(ImGui::Button("この接続を初期値へ戻す")){
            Remember();m_PairEnd=1;m_PairStart=0;
            m_PairBlend=EnemyTransition::BossDefaultSeconds(m_Clip.Name,target);RememberPairDraft();
        }
        ImGui::TextWrapped("保存先: %s.pair",PosePath(m_Clip.Name).c_str());
        if(ImGui::Button(m_PairPlaying?"接続を停止":"前後を連続再生")){
            m_PairPlaying=!m_PairPlaying;
            if(m_PairPlaying && (m_PairTime==0 || m_PairTime>=PairDuration()))m_PairTime=.00001f;
        }
        ImGui::SameLine();if(ImGui::Button("1コマ進める [60fps]")){
            m_PairPlaying=false;m_PairTime=(std::min)(PairDuration(),(m_PairTime==0?PairLeadSeconds():m_PairTime)+1.f/60);
        }
        ImGui::SameLine();if(ImGui::Button("0.25倍"))m_Speed=.25f;
        ImGui::SameLine();if(ImGui::Button("1倍"))m_Speed=1;
        ImGui::SameLine();ImGui::Checkbox("反復",&m_Loop);
        if(ImGui::SliderFloat("接続の確認位置 [秒]",&m_PairTime,.00001f,PairDuration(),"%.3f"))m_PairPlaying=false;
        ImGui::TextDisabled("Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z。元モーションのカットやキーは接続保存に含めません。");
        return;
    }
    const bool savedCombo = UsesSavedComboPair(target);
    const bool savedIdle = UsesSavedAttackIdlePair(target);
    const bool keyedPair = m_Model == 0 && m_Clip.Name == "Walk" && std::string_view(target) == "Attack01";
    const bool motionEligible=m_Model!=EnemyAnimationAssets::PoseModel &&
        MotionConnection::Supported(m_Clip.Name,target);
    const bool savedGameplayPair = savedCombo || savedIdle || keyedPair || motionEligible;
    ImGui::SameLine();
    if (ImGui::Button(savedGameplayPair ? "接続を保存して本編に反映" : "比較設定を保存"))
    {
        if (savedGameplayPair && !keyedPair && !motionEligible) RememberPairDraft();
        if (savedGameplayPair ? Save() : SavePair())
            m_Status = savedGameplayPair ? "接続を保存しました。次のステージ開始時に反映されます。" : "動作の組合せごとの比較設定を保存しました。";
    }
    if (keyedPair) { DrawWalkAttackConnections(); return; }
    if (motionEligible) { DrawMotionConnections(); return; }
    const float sourceDuration=Duration();
    const float targetDuration=(std::max)(.01f,m_CompareMesh.GetEditedClipDurationSeconds(target));
    float sourceTrim=(1-m_PairEnd)*sourceDuration, targetTrim=m_PairStart*targetDuration;
    ImGui::SetNextItemWidth(110);
    const auto sourceBefore=CaptureSnapshot();
    const bool sourceChanged=ImGui::DragFloat("前動作の末尾カット [秒]",&sourceTrim,.005f,0,.95f*sourceDuration,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    if(ImGui::IsItemActivated())Remember(sourceBefore);
    if(sourceChanged)
    {
        m_PairEnd=std::clamp(1-sourceTrim/sourceDuration,.05f,1.f);
        m_PairTime=0;m_PairPlaying=false;RememberPairDraft();
    }
    ImGui::SameLine();ImGui::SetNextItemWidth(110);
    const auto targetBefore=CaptureSnapshot();
    const bool targetChanged=ImGui::DragFloat("次動作の先頭カット [秒]",&targetTrim,.005f,0,.95f*targetDuration,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    if(ImGui::IsItemActivated())Remember(targetBefore);
    if(targetChanged)
    {
        m_PairStart=std::clamp(targetTrim/targetDuration,0.f,.95f);
        m_PairTime=0;m_PairPlaying=false;RememberPairDraft();
    }
    const bool gameplayTrim=m_Model != EnemyAnimationAssets::PoseModel && AnimationTransition::SupportsGameplayTrim(m_Clip.Name,target);
    if (savedGameplayPair)
    {
        const auto pair = EffectivePair();
        ImGui::Text("適用範囲  末尾 %.3f 秒をカット / 先頭 %.3f 秒をカット / 補間 %.3f 秒",
            (1.0f - pair.End) * sourceDuration, pair.Start * targetDuration, pair.Blend);
        if (std::abs(pair.End - m_PairEnd) > .0001f || std::abs(pair.Start - m_PairStart) > .0001f ||
            std::abs(pair.Blend - m_PairBlend) > .0001f)
            ImGui::TextWrapped(savedIdle ? "剣の振りと命中判定が終わった後から末尾をカットできます。" :
                "剣の振りと命中判定を保つため、カットを予備動作・振り終わりの範囲に、補間を次段の振り始めまでに収めています。");
        if (savedIdle) ImGui::TextDisabled("移動・回避・次段の入力がないとき、この位置からIdleへ接続します。");
    }
    else if(gameplayTrim)
    {
        if(ImGui::Button("この接続のカットを本編へ反映"))ApplyPairTrimToGame();
        const char* cutHint="前動作の終端を補間の基準にし、次の移動を指定した位置から再生します。移動入力はその場で反映します。";
        if(PlayerCombo::TransitionAttack(m_Clip.Name,target)!=0)
            cutHint="次段を予約したあとの振り終わりと、次の攻撃の予備動作に適用します。振り・攻撃判定は保護され、再生済みの姿勢は巻き戻しません。";
        else if(PlayerCombo::ClipAttack(target)==1)
            cutHint="前動作の終端は補間の基準姿勢です。攻撃1の先頭カットは予備動作の範囲で適用し、振りや判定の時刻を維持します。";
        else if(AnimationTransition::Dodge(m_Clip.Name))
            cutHint="回避を終える時の補間と、次の移動の開始位置に適用します。回避時間・無敵時間は変わりません。";
        else if(PlayerCombo::ClipAttack(m_Clip.Name)!=0)
            cutHint="攻撃を終える時の補間と、次の移動の開始位置に適用します。振りや判定の時刻を維持します。";
        Hint(cutHint);
        ImGui::SameLine();
        ImGui::BeginDisabled(!GameTuning::FindTransitionTrim(m_Clip.Name,target));
        if(ImGui::Button("この接続のカットを解除"))
        {
            GameTuning::RemoveTransitionTrim(m_Clip.Name,target);
            m_Status="この接続を本編の既定のカットへ戻しました。比較用の値は保持しています。";
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    if((gameplayTrim || PairGameBlendValue()) && ImGui::Button("本編の調整値を保存"))
        m_Status=GameTuning::SaveToFile()?"本編の調整値を保存しました。":"本編の調整値の保存に失敗しました。";
    if(const auto* trim=savedGameplayPair ? nullptr : GameTuning::FindTransitionTrim(m_Clip.Name,target))
        ImGui::TextDisabled("本編への指定  前動作の末尾 %.3f 秒 / 次動作の先頭 %.3f 秒",
            (1.f-trim->SourceEnd)*m_Mesh.GetClipDurationSeconds(m_Clip.Name),
            trim->TargetStart*m_CompareMesh.GetClipDurationSeconds(target));
    ImGui::SetNextItemWidth(145);
    const auto blendBefore=CaptureSnapshot();
    const bool pairBlendChanged=ImGui::SliderFloat("接続時間 [秒]",&m_PairBlend,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    if(ImGui::IsItemActivated())Remember(blendBefore);
    if(pairBlendChanged)RememberPairDraft();
    if (!savedGameplayPair && m_Model != EnemyAnimationAssets::PoseModel)
    {
        ImGui::SameLine();if(ImGui::Button("接続時間だけ本編へ反映"))ApplyPairBlendToGame();
    }
    if(!savedGameplayPair && PairGameBlendValue())
    {
        const float shared=PairGameBlendSeconds();
        ImGui::SameLine();if(ImGui::Button("本編値を比較へ")){
            Remember();
            m_PairBlend=shared;m_PairTime=0;m_PairPlaying=false;RememberPairDraft();
        }
        ImGui::TextDisabled("本編の接続時間設定 %.3f 秒。",shared);
    }
    const int category=m_Model == EnemyAnimationAssets::PoseModel ? -1 : AnimationTransition::Category(m_Clip.Name,target);
    if(category>=0)
    {
        auto& sharedMethod=GameTuning::Animation().TransitionBlendMethod[category];
        int selected=std::clamp(static_cast<int>(sharedMethod),-1,AnimationTransition::IncomingMotionOffset)+1;
        ImGui::SetNextItemWidth(215);
        if(ImGui::Combo("本編と共通のつなぎ方",&selected,
            "既定の方式を使う\0頂点で混ぜる（旧方式）\0関節の姿勢を混ぜる\0動きの速さを引き継ぐ\0動きを減衰してつなぐ\0姿勢差だけを減衰してつなぐ\0"))
        {
            sharedMethod=static_cast<float>(selected-1);m_PairTime=0;m_PairPlaying=false;
            m_Status="本編とプレビューに共通のつなぎ方を変更しました。保持する場合は調整値を保存してください。";
        }
        const bool comboOffset=PlayerCombo::TransitionAttack(m_Clip.Name,target)!=0 &&
            GameTuning::Animation().ResolveBlendMethod(m_Clip.Name,target)==AnimationTransition::IncomingMotionOffset;
        Hint(comboOffset?
            "姿勢差を減衰する方式では、本編のコンボは次の攻撃の振り始めまでに補間を終えます。":
            "この種類の接続に共通です。姿勢差を減衰する方式では、次のモーションを再生しながら接続点の関節のずれを解消します。");
    }
    if(ImGui::Button(m_PairPlaying?"接続を停止":"前後を連続再生")){m_PairPlaying=!m_PairPlaying;if(m_PairPlaying && (m_PairTime==0 || m_PairTime>=PairDuration()))m_PairTime=.00001f;}
    ImGui::SameLine();if(ImGui::Button("< 1コマ")){m_PairPlaying=false;m_PairTime=(std::max)(.00001f,(m_PairTime==0?PairLeadSeconds():m_PairTime)-1.f/60);}
    ImGui::SameLine();if(ImGui::Button("1コマ >")){m_PairPlaying=false;m_PairTime=(std::min)(PairDuration(),(m_PairTime==0?PairLeadSeconds():m_PairTime)+1.f/60);}
    ImGui::SameLine();if(ImGui::Button("0.25倍"))m_Speed=.25f;ImGui::SameLine();if(ImGui::Button("1倍"))m_Speed=1;
    ImGui::SameLine();ImGui::Checkbox("反復",&m_Loop);
    ImGui::SetNextItemWidth(-1);if(ImGui::SliderFloat("##PairTime",&m_PairTime,.00001f,PairDuration(),"接続 %.3f 秒"))m_PairPlaying=false;
    float gap=0;DirectX::SimpleMath::Matrix a,b;
    if(m_Mesh.GetBoneModelTransform(m_Model==2?"Pelvis":"mixamorig:Hips",a) &&
        m_CompareMesh.GetBoneModelTransform(m_Model==2?"Pelvis":"mixamorig:Hips",b))
        gap=Vector3::Distance(a.Translation(),b.Translation())*ModelScale();
    ImGui::Text("接続点 %.3f 秒 / 骨盤の姿勢差 %.3f [ゲーム距離] / %s",PairLeadSeconds(),gap,m_Mesh.GetCrossFadeMethodName());
    if(!gameplayTrim)ImGui::TextDisabled("この組合せのカットは比較再生用です。");
}

void AnimationEditorScene::DrawJointPicker()
{
    ImGui::TextUnformatted("2. 動かす部位を選ぶ");
    auto quickJoint=[&](const char* label,const char* mixamo,const char* hunter)
    {
        if (ImGui::Button(label))
        {
            for (int i=0;i<static_cast<int>(m_Mesh.GetNodeCount());++i)
            {
                const auto* joint=DescribeJoint(m_Mesh.GetNodeName(i));
                if (joint && (std::string(joint->Mixamo)==mixamo || (*hunter && std::string(joint->Hunter)==hunter)))
                { SelectJoint(i); m_Filter[0]='\0'; m_JointGroup=joint->Group; break; }
            }
        }
    };
    quickJoint("右手", "RightHand", "Hand.R"); ImGui::SameLine();
    quickJoint("左手", "LeftHand", "Hand.L"); ImGui::SameLine();
    quickJoint("右足", "RightFoot", "Foot.R"); ImGui::SameLine();
    quickJoint("左足", "LeftFoot", "Foot.L"); ImGui::SameLine();
    quickJoint("腰", "Hips", "Pelvis"); ImGui::SameLine();
    if(ImGui::Button("剣 / R"))SelectSword();
    Hint("右手の回転キーで手と剣を一緒に回します。独立した剣補正は二重適用しません。");
    ImGui::SameLine();if(ImGui::Button("選択解除")){m_HasSelection=false;m_EditingSword=false;}
    ImGui::SetNextItemWidth(-1);
    const std::string selected=HasSelection()?(m_EditingSword?"剣（右手と一緒に編集）":JointLabel(m_Mesh.GetNodeName(m_Joint))):"選択なし";
    if (ImGui::BeginCombo("##Bones",selected.c_str(),ImGuiComboFlags_HeightLarge))
    {
        ImGui::Checkbox("よく使う関節だけ", &m_CommonJointsOnly);
        Hint("指や補助関節を隠します。検索時は全関節から探します。骨格の点をクリックしても選べます。");
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##JointGroup", &m_JointGroup, "全部の部位\0体・頭\0右腕\0左腕\0右脚\0左脚\0");
        ImGui::SetNextItemWidth((std::max)(60.0f,ImGui::GetContentRegionAvail().x-34.0f));
        ImGui::InputTextWithHint("##BoneFilter", "検索: 右腕 / 腰 / hand", m_Filter, sizeof(m_Filter));
        ImGui::SameLine(); if (ImGui::Button("×##ClearSearch")) m_Filter[0]='\0';
        ImGui::Separator();
        int shown = 0;
        for (int i=0;i<static_cast<int>(m_Mesh.GetNodeCount());++i)
        {
            const auto& name=m_Mesh.GetNodeName(i);
            const auto* joint=DescribeJoint(name);
            const std::string label=JointLabel(name);
            if (*m_Filter)
            { if (!MatchesFilter(label,m_Filter)) continue; }
            else
            {
                if (m_CommonJointsOnly && !joint) continue;
                if (m_JointGroup && (!joint || joint->Group!=m_JointGroup)) continue;
            }
            ++shown;
            const auto track=m_Clip.Tracks.find(name);
            const bool edited=track!=m_Clip.Tracks.end() && !track->second.empty();
            ImGui::PushID(i);
            if (ImGui::Selectable(((edited?"* ":"")+label).c_str(),m_HasSelection && i==m_Joint)) SelectJoint(i);
            if (i==m_Joint) ImGui::SetItemDefaultFocus();
            Hint(name.c_str());
            ImGui::PopID();
        }
        if (!shown) ImGui::TextWrapped("見つかりません。検索や部位の絞り込みを変えてください。");
        ImGui::EndCombo();
    }
}

void AnimationEditorScene::DrawJointEditor()
{
    if (!m_Mesh.GetNodeCount()) { ImGui::TextWrapped("モデルを読み込めませんでした。"); return; }
    ImGui::Separator();
    ImGui::TextUnformatted("3. 時刻を選んで姿勢を直す");
    if(!HasSelection()){ImGui::TextWrapped("ボーンの点、部位リスト、または剣を選択してください。");return;}
    if(m_EditingSword){
        DrawSwordRangeEditor();
        if(!ImGui::CollapsingHeader("右手のFK補正（手動の角度編集）"))return;
    }
    const auto& name=m_Mesh.GetNodeName(m_Joint);
    ImGui::TextColored(ImVec4(1,0.76f,0.35f,1), "%s", DescribeJoint(name)?DescribeJoint(name)->Label:name.c_str());
    Hint(name.c_str());
    ImGui::SameLine(); ImGui::Text("/ %.3f 秒",m_Time);
    if (m_Playing)
    {
        if (ImGui::Button("止めて調整",ImVec2(-1,0))) m_Playing=false;
    }
    else ImGui::TextDisabled("数値・矢印を動かすと、この時刻に自動で記録。");

    const float time=SourceTimeNormalized();
    const auto track=m_Clip.Tracks.find(name);
    const std::vector<Pose::Key> empty;
    // Widgets below can erase/replace a track before the interpolation section
    // is drawn. Keep a value snapshot rather than a dangling track reference.
    const auto keys=track==m_Clip.Tracks.end()?empty:track->second;
    const bool hasKey=std::any_of(keys.begin(),keys.end(),[time](const auto& k){return std::abs(k.Time-time)<0.00001f;});
    // Copy the sample before mutating the track; references must not survive erase/undo.
    Pose::Key key=Pose::SampleKey(keys,time); key.Time=time;if(keys.empty())key.Interpolation=2;
    const int keyCount=static_cast<int>(keys.size());
    ImGui::TextColored(hasKey?ImVec4(0.5f,0.9f,0.65f,1):ImVec4(1,0.76f,0.35f,1),
        hasKey?"この時刻にキーあり / 記録 %d 個":(keyCount?"キーの間の姿勢 / 記録 %d 個":"未編集の関節 / 記録 %d 個"),keyCount);
    if (m_Mesh.DidUseBasePoseFallback())
    {
        ImGui::TextColored(ImVec4(1,0.65f,0.35f,1),"補正が大きいため安全な元姿勢を表示中");
        ImGui::TextWrapped("移動・回転の値を小さくするか、元に戻す [Ctrl+Z] で修正してください。");
    }
    auto commit=[&] { Pose::SetKey(m_Clip.Tracks[name],key); Changed(); };
    ImGui::BeginDisabled(m_Playing);
    const ImVec4 colors[]={ImVec4(1,0.45f,0.45f,1),ImVec4(0.45f,0.9f,0.55f,1),ImVec4(0.45f,0.7f,1,1)};
    const float half=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*0.5f;
    for (int mode=0;mode<2;++mode)
    {
        if (mode) ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(m_EditMode==mode?ImGuiCol_ButtonActive:ImGuiCol_Button));
        ImGui::BeginDisabled(mode==0 && !CanTranslateSelected());
        if (ImGui::Button(mode==0?"位置 X / Y / Z":"角度 X / Y / Z",ImVec2(half,0))) m_EditMode=mode;
        ImGui::EndDisabled();
        ImGui::PopStyleColor();
    }
    if (m_EditMode==0)
    {
    ImGui::BeginDisabled(!CanTranslateSelected());
    ImGui::Checkbox("表示距離", &m_PositionInWorldUnits);
    Hint("オン: 表示スケール換算のゲーム距離。オフ: FBXモデル内の単位。単位切替は保存値や姿勢に影響しません。XYZは親ボーンの軸です。");
    ImGui::SameLine();
    int positionStep=m_PositionStep<0.02f?0:(m_PositionStep<0.1f?1:2);
    ImGui::SetNextItemWidth(145);
    if (ImGui::Combo("刻み", &positionStep,"細かく 0.01\0標準 0.05\0大きく 0.25\0"))
        m_PositionStep=positionStep==0?0.01f:(positionStep==1?0.05f:0.25f);
    Hint("+ / - ボタン1回の表示中の単位です。Shiftを押している間は1/10に細かく動かせます。");
    ImGui::SameLine(); ImGui::TextDisabled(m_PositionInWorldUnits?"ゲーム単位":"モデル単位");
    const float unit=m_PositionInWorldUnits?ModelScale():1.0f;
    const float localStep=m_PositionStep/unit;
    ImGui::TextDisabled("親のXYZ軸へ移動 / 子の関節と剣も追従");
    Hint("腕を動かすと手と剣も一緒に移動します。位置を大きく変えると関節が離れるため、少しずつ確認してください。画面のXYZ矢印でも移動できます。");
    float* positions[]={&key.Position.x,&key.Position.y,&key.Position.z};
    for (int axis=0;axis<3;++axis)
    {
        ImGui::PushID(100+axis);
        ImGui::TextColored(colors[axis],"%c",'X'+axis); ImGui::SameLine();
        const float fine=ImGui::GetIO().KeyShift?0.1f:1.0f;
        if (ImGui::Button("-",ImVec2(28,0)))
        { Remember(); *positions[axis]=std::clamp(*positions[axis]-localStep*fine,-1000.0f,1000.0f); commit(); }
        ImGui::SameLine(); ImGui::SetNextItemWidth((std::max)(65.0f,ImGui::GetContentRegionAvail().x-100.0f));
        float value=*positions[axis]*unit;
        const bool edited=ImGui::DragFloat("##Position",&value,localStep*unit*0.2f,-1000*unit,1000*unit,"%.3f",ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) m_NumericGestureRemembered=false;
        if (edited && std::isfinite(value))
        { if (!m_NumericGestureRemembered) { Remember(); m_NumericGestureRemembered=true; } *positions[axis]=value/unit; commit(); }
        Hint("左右へドラッグ。Ctrl+クリックまたはダブルクリックで直接入力。位置は親ボーンのローカル軸に加算され、子ボーンも一緒に移動します。");
        ImGui::SameLine(); if (ImGui::Button("+",ImVec2(28,0)))
        { Remember(); *positions[axis]=std::clamp(*positions[axis]+localStep*fine,-1000.0f,1000.0f); commit(); }
        ImGui::SameLine(); ImGui::BeginDisabled(*positions[axis]==0);
        if (ImGui::Button("0",ImVec2(28,0))) { Remember(); *positions[axis]=0; commit(); }
        ImGui::EndDisabled(); Hint("この位置軸だけゼロにします。角度は維持します。");
        ImGui::PopID();
    }
    ImGui::BeginDisabled(key.Position==Vector3::Zero);
    if (ImGui::Button("位置だけリセット",ImVec2(-1,0))) { Remember(); key.Position=Vector3::Zero; commit(); }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    }
    else
    {
    int step=m_AngleStep==1.0f?0:(m_AngleStep==5.0f?1:2);
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("ボタン1回の角度",&step,"1度\0 5度\0 15度\0")) m_AngleStep=step==0?1.0f:(step==1?5.0f:15.0f);
    float* angles[]={&key.Degrees.x,&key.Degrees.y,&key.Degrees.z};
    for (int axis=0;axis<3;++axis)
    {
        ImGui::PushID(axis);
        ImGui::TextColored(colors[axis],"%c",'X'+axis); ImGui::SameLine();
        const float fine=ImGui::GetIO().KeyShift?0.1f:1.0f;
        if (ImGui::Button("-",ImVec2(28,0))) { Remember(); *angles[axis]=std::clamp(*angles[axis]-m_AngleStep*fine,-180.0f,180.0f); commit(); }
        ImGui::SameLine(); ImGui::SetNextItemWidth((std::max)(65.0f,ImGui::GetContentRegionAvail().x-100.0f));
        const bool edited=ImGui::DragFloat("##Angle",angles[axis],0.25f,-180,180,"%.2f 度",ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) m_NumericGestureRemembered=false;
        if (edited) { if (!m_NumericGestureRemembered) { Remember(); m_NumericGestureRemembered=true; } commit(); }
        Hint("左右にドラッグして回します。ダブルクリックで角度を直接入力できます。軸の向きは関節ごとに異なります。");
        ImGui::SameLine(); if (ImGui::Button("+",ImVec2(28,0))) { Remember(); *angles[axis]=std::clamp(*angles[axis]+m_AngleStep*fine,-180.0f,180.0f); commit(); }
        ImGui::SameLine(); ImGui::BeginDisabled(*angles[axis]==0);
        if (ImGui::Button("0",ImVec2(28,0))) { Remember(); *angles[axis]=0; commit(); }
        ImGui::EndDisabled();
        Hint("この軸だけ補正をゼロにします。");
        ImGui::PopID();
    }
    ImGui::BeginDisabled(key.Degrees==Vector3::Zero);
    if (ImGui::Button("角度だけリセット",ImVec2(-1,0))) { Remember(); key.Degrees=Vector3::Zero; commit(); }
    ImGui::EndDisabled();
    }
    if(!CanTranslateSelected()){
        ImGui::TextWrapped("腕・脚は回転で編集します。位置変更はルート/腰だけです。数値角度は親基準の補正値です。");
        if(key.Position.LengthSquared()>1e-8f){
            ImGui::TextColored(ImVec4(1,.65f,.25f,1),"既存の位置補正があります。手足が離れていないか確認してください。");
            if(ImGui::Button("このコマの位置補正を解除")){Remember();key.Position=Vector3::Zero;commit();}
        }
    }
    if (ImGui::Button(hasKey?"この記録を更新":"この姿勢を記録")) { Remember(); commit(); }
    ImGui::SameLine(); ImGui::BeginDisabled(!hasKey);
    if (ImGui::Button("削除 [Delete]")) DeleteSelectedKey();
    ImGui::EndDisabled();
    if (ImGui::CollapsingHeader("キーのコピー・つなぎ方・全補正リセット"))
    {
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##Interpolation",&key.Interpolation,"次の記録まで同じ姿勢\0次の記録へ一定の速さでつなぐ\0次の記録へゆっくり開始・停止\0"))
    { Remember(); commit(); }
    Hint("元のアニメーションに加える補正を、次のキーまでどう変化させるか選びます。");
    if(hasKey){
        auto next=std::upper_bound(keys.begin(),keys.end(),time+.00001f,[](float value,const Pose::Key& k){return value<k.Time;});
        if(next!=keys.end()){
            const size_t index=static_cast<size_t>(next-keys.begin());
            const auto map=m_Mesh.GetClipTimeMap(m_Clip.Name);
            float seconds=static_cast<float>(map.NormalizedAtSource(next->Time)-map.NormalizedAtSource(time))*Duration();
            ImGui::SetNextItemWidth(120);
            const bool edited=ImGui::DragFloat("次のキーまで [秒]",&seconds,.01f,1.f/m_TimelineFPS,Duration(),"%.3f",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemActivated())m_NumericGestureRemembered=false;
            if(edited && std::isfinite(seconds)){
                const float target=static_cast<float>(map.SourceAtFloatNormalized(std::clamp(m_Time+seconds,0.f,Duration())/Duration()));
                if(target>time+.00001f && (index+1>=keys.size() || target<keys[index+1].Time-.00001f)){
                    auto updated=keys;updated[index].Time=target;
                    if(!m_NumericGestureRemembered){Remember();m_NumericGestureRemembered=true;}
                    m_Clip.Tracks[name]=std::move(updated);Changed();
                }
            }
            Hint("次の姿勢キーの時刻を動かします。FBXの長さや攻撃判定時刻は変えません。");
        }
    }

    if (ImGui::Button("コピー [Ctrl+C]")) CopySelectedKey();
    ImGui::SameLine(); ImGui::BeginDisabled(!m_HasCopiedKey);
    if (ImGui::Button("貼り付け [Ctrl+V]")) PasteSelectedKey();
    ImGui::EndDisabled();
    Hint("コピーした回転・位置の補正を選択中の関節に適用します。全身の姿勢のコピーではありません。");
    if (ImGui::Button("この時刻を元の姿勢に",ImVec2(-1,0)))
    { Remember(); key={}; key.Time=time; commit(); }
    Hint("選択中の関節だけ、現在時刻の補正をゼロにします。直したい区間の前後に置くと、その間だけ修正できます。");
    if (keyCount==1) ImGui::TextWrapped("記録が1つだけだと全時間に補正がかかります。直したい区間の前後で「元の姿勢に」を押してください。");
        ImGui::TextDisabled("保存するモデル内位置: %.3f / %.3f / %.3f",key.Position.x,key.Position.y,key.Position.z);
        ImGui::BeginDisabled(keyCount==0);
        if (ImGui::Button("この関節の全記録を消す")) { Remember(); m_Clip.Tracks.erase(name); Changed(); }
        ImGui::EndDisabled();
        Hint("選択中の関節だけ、全時刻の編集を消します。「元に戻す」で取り消せます。");
    }
    ImGui::EndDisabled();
}

void AnimationEditorScene::DrawTimeEditor()
{
    if(!ImGui::TreeNode("不要区間の編集"))return;
    const float sourceDuration=m_Mesh.GetClipDurationSeconds(m_Clip.Name);
    const float source=SourceTimeNormalized();
    ImGui::Text("元 %.3f 秒 → 編集後 %.3f 秒 / 元時刻 %.3f 秒",sourceDuration,Duration(),source*sourceDuration);
    if (m_Model == EnemyAnimationAssets::PoseModel)
        ImGui::TextWrapped("待機・移動・被弾・死亡は区間編集を本編にも使えます。通常攻撃と横斬りでは、振り終わりだけを編集できます。");
    else
    {
        ImGui::TextWrapped("先頭・末尾・途中を除外できます。元のFBXと姿勢キーは保持します。本編ではメインモデルの攻撃1～3の振り終わりに適用できます。");
        auto& tuning=GameTuning::Animation();
        const auto minimumBefore=CaptureSnapshot();
        ImGui::SliderFloat("本編の最低硬直 [秒]",&tuning.TimelineMinimumRecoverySec,.04f,.4f,"%.3f");
        if(ImGui::IsItemActivated())Remember(minimumBefore);
        const int step=m_Clip.Name=="Attack01"?0:m_Clip.Name=="Attack02"?1:m_Clip.Name=="Attack03"?2:-1;
        if(step>=0){const auto before=CaptureSnapshot();ImGui::SliderFloat("本編・切断境界の補間 [秒]",&tuning.TimelineSpliceBlendSec[step],0,.2f,"%.3f");if(ImGui::IsItemActivated())Remember(before);}
        ImGui::TextDisabled("境界補間は本編のみ。工房のキー確認は元時刻の姿勢です。");
        if(ImGui::Button("区間調整を初期値へ")){
            Remember();
            tuning.TimelineMinimumRecoverySec=.08f;if(step>=0)tuning.TimelineSpliceBlendSec[step]=.06f;
        }
        ImGui::SameLine();if(ImGui::Button("全体の調整値をINI保存")){
            const bool ok=GameTuning::SaveToFile();if(ok)PlannerTuning::MarkSaved(0);
            m_Status=ok?"全体の調整値を保存しました。区間と姿勢は別途 [保存] してください。":"調整値の保存に失敗しました。";
        }
    }
    ImGui::BeginDisabled(m_Playing || m_PairPlaying || m_DragAxis>=0);
    if(ImGui::Button("ここまで先頭を除外")){
        auto edit=m_Clip.Timeline;edit.Start=source;
        std::erase_if(edit.Removed,[source](const auto& cut){return cut.End<=source;});
        for(auto& cut:edit.Removed)cut.Begin=(std::max)(cut.Begin,static_cast<double>(source));
        ApplyTimeline(edit);
    }
    ImGui::SameLine();if(ImGui::Button("ここから末尾を除外")){
        auto edit=m_Clip.Timeline;edit.End=source;
        std::erase_if(edit.Removed,[source](const auto& cut){return cut.Begin>=source;});
        for(auto& cut:edit.Removed)cut.End=(std::min)(cut.End,static_cast<double>(source));
        ApplyTimeline(edit);
    }
    ImGui::SetNextItemWidth(130);ImGui::SliderFloat("除外開始（元比率）",&m_CutStart,0,.999f,"%.4f");
    ImGui::SameLine();if(ImGui::Button("現在位置を開始"))m_CutStart=source;
    ImGui::SetNextItemWidth(130);ImGui::SliderFloat("除外終了（元比率）",&m_CutEnd,.001f,1,"%.4f");
    ImGui::SameLine();if(ImGui::Button("現在位置を終了"))m_CutEnd=source;
    if(ImGui::Button("指定した途中区間を除外")){
        auto edit=m_Clip.Timeline;edit.Removed.push_back({m_CutStart,m_CutEnd});
        std::sort(edit.Removed.begin(),edit.Removed.end(),[](const auto& a,const auto& b){return a.Begin<b.Begin;});
        ApplyTimeline(edit);
    }
    for(size_t i=0;i<m_Clip.Timeline.Removed.size();++i){
        const auto cut=m_Clip.Timeline.Removed[i];ImGui::PushID(static_cast<int>(i));
        ImGui::Text("除外: %.3f → %.3f 秒",cut.Begin*sourceDuration,cut.End*sourceDuration);
        ImGui::SameLine();if(ImGui::Button("この区間を復元")){
            auto edit=m_Clip.Timeline;edit.Removed.erase(edit.Removed.begin()+i);ApplyTimeline(edit);ImGui::PopID();break;
        }
        ImGui::PopID();
    }
    if(ImGui::Button("全区間を元に戻す"))ApplyTimeline({});
    ImGui::EndDisabled();ImGui::TreePop();
}
bool AnimationEditorScene::SetPlaybackSpeedKey(double source, double rate)
{
    if (m_Clip.SmoothTimeIntervals && !m_Clip.TimeIntervals.empty())
    {m_Status="滑らかな時間区間を使う間は旧速度キーを編集できません。";return false;}
    auto keys = m_Clip.PlaybackKeys;
    if (keys.empty()) keys = {{0.0, 1.0}, {1.0, 1.0}};
    const auto at = std::lower_bound(keys.begin(), keys.end(), source,
        [](const auto& key, double time) { return key.Source < time - 1e-7; });
    if (at != keys.end() && std::abs(at->Source - source) < 1e-7) at->Rate = rate;
    else keys.insert(at, {source, rate});
    std::string error;
    if (!AnimationTimeMap::ValidateSpeedKeys(keys, error))
    {
        m_Status = "速度キーを追加できませんでした。";
        return false;
    }
    Remember();
    m_Clip.PlaybackKeys = std::move(keys);
    Changed();
    return true;
}

void AnimationEditorScene::DrawPlaybackSpeedEditor()
{
    if (!ImGui::TreeNode("コマごとの再生速度")) return;
    const float duration = m_Mesh.GetClipDurationSeconds(m_Clip.Name);
    const double frames = (std::max)(1.0, static_cast<double>(duration) * m_TimelineFPS);
    const auto source = SourceTimeNormalized();
    const double frameSource = std::clamp(std::round(source * frames) / frames, 0.0, 1.0);
    const auto map = m_Mesh.GetClipTimeMap(m_Clip.Name);
    auto& keys = m_Clip.PlaybackKeys;
    const float rate = static_cast<float>(AnimationTimeMap::SpeedAt(keys, source));
    ImGui::Text("元 F%03d / %.2f倍　再生 %.3f秒", static_cast<int>(std::lround(source * frames)), rate, Duration());
    ImGui::TextWrapped("再生位置に速度キーを置き、キー間の速度を滑らかに変えます。1.00倍が元の速度です。");

    if (!keys.empty())
    {
        std::array<float, 81> samples{};
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = static_cast<float>(AnimationTimeMap::SpeedAt(keys, static_cast<double>(i) / (samples.size() - 1)));
        ImGui::PlotLines("##PlaybackSpeedCurve", samples.data(), static_cast<int>(samples.size()), 0, "左が先頭、右が末尾",
            AnimationTimeMap::MinRate, AnimationTimeMap::MaxRate, ImVec2(-1, 66));
    }
    ImGui::BeginDisabled(m_Playing || m_PairPlaying || m_DragAxis >= 0 || duration <= 0.0f);
    ImGui::BeginDisabled(m_Clip.SmoothTimeIntervals && !m_Clip.TimeIntervals.empty());
    if (ImGui::Button("現在のコマに速度キー"))
    {
        const double time = map.ContainsSource(frameSource) ? frameSource : source;
        if (SetPlaybackSpeedKey(time, AnimationTimeMap::SpeedAt(keys, time)))
            m_Time = static_cast<float>(m_Mesh.GetClipTimeMap(m_Clip.Name).NormalizedAtSource(time)) * Duration();
    }
    if (!keys.empty())
    {
        ImGui::SameLine();
        if (ImGui::Button("速度をすべて元に戻す"))
        {
            Remember();
            keys.clear();
            Changed();
        }
    }
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        const double time = keys[i].Source;
        char label[32];
        std::snprintf(label, sizeof(label), "F%03d", static_cast<int>(std::lround(time * frames)));
        if (ImGui::Button(label))
        {
            m_Time = static_cast<float>(map.NormalizedAtSource(time)) * Duration();
            m_PairTime = 0.0f;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(145);
        float value = static_cast<float>(keys[i].Rate);
        const bool edited = ImGui::SliderFloat("##Rate", &value,
            AnimationTimeMap::MinRate, AnimationTimeMap::MaxRate, "%.2f倍", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) Remember();
        if (edited && std::isfinite(value))
        {
            keys[i].Rate = std::clamp(value, AnimationTimeMap::MinRate, AnimationTimeMap::MaxRate);
            Changed();
        }
        ImGui::SameLine();
        if (ImGui::Button("削除"))
        {
            Remember();
            keys.erase(keys.begin() + i);
            Changed();
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::SeparatorText("複数区間の指定再生時間");
    ImGui::TextDisabled("元の位置は表示fpsで示します。区間内は指定秒数を優先し、区間外は速度キーを使います。");
    ImGui::Text("元 %.3f秒 / 編集 %.3f秒 / 全体 %.3f秒",
        source*duration,map.EditedAtSource(source)*duration,Duration());
    ImGui::SetNextItemWidth(115);
    ImGui::SliderFloat("範囲開始 [元比率]",&m_TimeRangeBegin,0,1,"%.4f");
    ImGui::SameLine();if(ImGui::Button("現在を開始"))m_TimeRangeBegin=static_cast<float>(frameSource);
    ImGui::SetNextItemWidth(115);
    ImGui::SliderFloat("範囲終了 [元比率]",&m_TimeRangeEnd,0,1,"%.4f");
    ImGui::SameLine();if(ImGui::Button("現在を終了"))m_TimeRangeEnd=static_cast<float>(frameSource);
    const auto applyIntervals=[&](std::vector<AnimationTimeMap::Interval> candidate,bool smooth,bool remember){
        std::sort(candidate.begin(),candidate.end(),[](const auto& a,const auto& b){return a.Begin<b.Begin;});
        std::string error;AnimationTimeMap::Map trial;
        if(!trial.Set(m_Clip.Timeline,keys,candidate,duration,smooth,error)){
            m_Status="時間区間を適用できません: "+error;return false;
        }
        if(remember)Remember();
        m_Clip.SourceDurationSeconds=candidate.empty()?0:duration;
        m_Clip.TimeIntervals=std::move(candidate);
        m_Clip.SmoothTimeIntervals=smooth;
        Changed();return true;
    };
    if(ImGui::Button("選択範囲を時間変更区間として追加")){
        auto candidate=m_Clip.TimeIntervals;
        const double begin=std::min<double>(m_TimeRangeBegin,m_TimeRangeEnd);
        const double end=std::max<double>(m_TimeRangeBegin,m_TimeRangeEnd);
        candidate.push_back({begin,end,(end-begin)*duration,true});
        if(applyIntervals(candidate,m_Clip.SmoothTimeIntervals,true))
            for(std::size_t i=0;i<m_Clip.TimeIntervals.size();++i)
                if(std::abs(m_Clip.TimeIntervals[i].Begin-begin)<1e-7)m_SelectedTimeInterval=static_cast<int>(i);
    }
    bool smooth=m_Clip.SmoothTimeIntervals;
    if(ImGui::Checkbox("区間境界の速度を滑らかにする",&smooth))
        applyIntervals(m_Clip.TimeIntervals,smooth,true);
    ImGui::TextDisabled("滑らかさは両端姿勢と指定時間を保持。旧速度キーとの併用や速度上限超過は拒否します。");
    for(std::size_t i=0;i<m_Clip.TimeIntervals.size();++i){
        const auto interval=m_Clip.TimeIntervals[i];
        char label[150];std::snprintf(label,sizeof(label),"%zu: 元 F%d–F%d / %.3f秒 / %.2f倍##interval%zu",
            i+1,static_cast<int>(std::lround(interval.Begin*frames)),
            static_cast<int>(std::lround(interval.End*frames)),interval.Seconds,
            (interval.End-interval.Begin)*duration/interval.Seconds,i);
        if(ImGui::Selectable(label,m_SelectedTimeInterval==static_cast<int>(i)))m_SelectedTimeInterval=static_cast<int>(i);
    }
    if(m_SelectedTimeInterval>=0 && m_SelectedTimeInterval<static_cast<int>(m_Clip.TimeIntervals.size())){
        const int index=m_SelectedTimeInterval;
        const auto current=m_Clip.TimeIntervals[index];
        ImGui::PushID("SelectedInterval");
        const auto field=[&](const char* label,double value,double low,double high,auto setter){
            float input=static_cast<float>(value);ImGui::SetNextItemWidth(150);
            const bool edited=ImGui::DragFloat(label,&input,.002f,static_cast<float>(low),static_cast<float>(high),"%.4f",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemActivated())Remember();
            if(edited){auto candidate=m_Clip.TimeIntervals;setter(candidate[index],input);
                applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,false);}
        };
        field("開始 [元比率]",current.Begin,0,1,[](auto& v,float x){v.Begin=x;});
        field("終了 [元比率]",current.End,0,1,[](auto& v,float x){v.End=x;});
        field("再生時間 [秒]",current.Seconds,.001,100,[](auto& v,float x){v.Seconds=x;});
        float average=static_cast<float>((current.End-current.Begin)*duration/current.Seconds);
        ImGui::SetNextItemWidth(150);
        const bool rateEdited=ImGui::DragFloat("平均倍率",&average,.01f,
            AnimationTimeMap::MinRate,AnimationTimeMap::MaxRate,"%.3fx",ImGuiSliderFlags_AlwaysClamp);
        if(ImGui::IsItemActivated())Remember();
        if(rateEdited){auto candidate=m_Clip.TimeIntervals;
            candidate[index].Seconds=(candidate[index].End-candidate[index].Begin)*duration/average;
            applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,false);}
        bool enabled=current.Enabled;
        if(ImGui::Checkbox("この区間を有効",&enabled)){auto candidate=m_Clip.TimeIntervals;
            candidate[index].Enabled=enabled;applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,true);}
        if(ImGui::Button("複製")){auto candidate=m_Clip.TimeIntervals;
            const double size=current.End-current.Begin;auto copy=current;
            copy.Begin=current.End;copy.End=current.End+size;
            candidate.push_back(copy);if(applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,true))++m_SelectedTimeInterval;}
        ImGui::SameLine();if(ImGui::Button("元の速度へ戻す")){auto candidate=m_Clip.TimeIntervals;
            candidate[index].Seconds=(current.End-current.Begin)*duration;
            applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,true);}
        ImGui::SameLine();if(ImGui::Button("削除")){auto candidate=m_Clip.TimeIntervals;
            candidate.erase(candidate.begin()+index);
            if(applyIntervals(std::move(candidate),m_Clip.SmoothTimeIntervals,true))m_SelectedTimeInterval=-1;}
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::TreePop();
}

void AnimationEditorScene::DrawSavePanel()
{
    ImGui::Separator();
    ImGui::TextUnformatted("4. 保存して確認");
    ImGui::SameLine();
    ImGui::TextColored((m_Dirty || m_PairDirty || m_ConnectionDirty || m_MotionDirty || PlannerTuning::Dirty(0))?ImVec4(1,0.72f,0.3f,1):ImVec4(0.5f,0.9f,0.65f,1),(m_Dirty || m_PairDirty || m_ConnectionDirty || m_MotionDirty || PlannerTuning::Dirty(0))?"変更あり / 未保存":"未保存の変更なし");
    ImGui::BeginDisabled(m_Undo.empty());
    if (ImGui::Button("元に戻す")) Undo();
    ImGui::EndDisabled(); Hint("Ctrl+Z。保存した状態まで戻すと、未保存の表示も消えます。");
    ImGui::SameLine(); ImGui::BeginDisabled(m_Redo.empty());
    if (ImGui::Button("やり直す")) Redo();
    ImGui::EndDisabled(); Hint("Ctrl+Y または Ctrl+Shift+Z。");
    ImGui::SameLine(); if (ImGui::Button("保存を読込")) Request(Reload);
    bool enabled=m_Clip.EnabledInGame;
    std::string timelineError;const bool canApply=Pose::CanApplyTimelineInGame(m_Clip,timelineError);
    ImGui::BeginDisabled(!canApply);
    if (ImGui::Checkbox("姿勢・区間を保存後に本編へ適用",&enabled)) { Remember(); m_Clip.EnabledInGame=enabled; Changed(); }
    ImGui::EndDisabled();
    if (!canApply && !timelineError.empty()) ImGui::TextWrapped("本編に適用できない区間です。攻撃の振り始めから命中判定が終わるまでを残してください。");
    const float half=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*0.5f;
    ImGui::BeginDisabled(!m_Mesh.IsLoaded());
    if (ImGui::Button("保存 [Ctrl+S]",ImVec2(half,0))) Save();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canApply);
    if (ImGui::Button("保存して本編へ",ImVec2(half,0)))
    {
        // This explicitly labelled action opts in and persists before changing scenes.
        PreparePoseForGameplayTest();
        if (Save()) m_TestRequested=true;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    Hint("姿勢・区間の作業では本編適用をオンにして保存します。時間や接続だけの作業では、姿勢の適用状態を維持します。敵・ボスを選んでもプレイヤーのモデルは変わりません。");
    if (ImGui::Button("タイトルへ戻る")) Request(Leave);
    ImGui::SameLine();ImGui::BeginDisabled(!canApply);
    if(ImGui::Button("保存状態で本編へ"))Request(TestGame);
    ImGui::EndDisabled();
    ImGui::SameLine(); ImGui::TextDisabled("元のFBXは保持されます");
    const char* status=m_Status.empty()?"姿勢の修正は元の動きに重ねて保存します。":m_Status.c_str();
    ImGui::TextWrapped("%s",status);
}

void AnimationEditorScene::DrawEditorUI()
{
#if defined(_DEBUG)
    #include "../../Tools/Validation/MotionConnectionReview.inl"
    #include "../../Tools/Validation/PlayerPoseWorkshopReview.inl"
    #include "../../Tools/Validation/WorkshopUsabilityCapture.inl"
    #include "../../Tools/Validation/WorkshopTrajectoryCapture.inl"
    #include "../../Tools/Validation/WorkshopTrajectoryInput.inl"
#endif
    DrawViewport();
    DrawTimeline();
    HandleShortcuts();
#if defined(_DEBUG)
    #include "../../Tools/Validation/WorkshopTrajectoryInputResults.inl"
    #include "../../Tools/Validation/WorkshopSwordFrameInput.inl"
    if(std::wstring(GetCommandLineW()).find(L"--review-workshop-trajectory")!=std::wstring::npos){
        static std::ofstream trace(WorkshopEvidencePath("workshop-trajectory-ui.csv"));static std::string previous;
        std::ostringstream row;row<<m_Time<<','<<m_Clip.SwordPaths.size()<<','<<m_Undo.size()<<','<<m_Redo.size()<<','<<m_SwordStart<<','<<m_SwordEnd<<','<<m_SwordPreviewReady<<','<<m_Playing<<','<<m_Dirty<<','<<m_EditingSword;
        if(row.str()!=previous){previous=row.str();trace<<previous<<'\n';trace.flush();}
    }
    if(std::wstring(GetCommandLineW()).find(L"--review-workshop-gizmo")!=std::wstring::npos){
        // Passive observation only; UI input must use the real window.
        static std::ofstream observation("workshop-gizmo-ui.csv");
        static std::string previous;
        std::ostringstream row;
        const auto k=SelectedKey();
        row<<m_Clip.Name<<','<<m_Joint<<','<<m_HasSelection<<','<<m_EditMode<<','<<m_GizmoSpace<<','<<m_DragAxis<<','<<m_Yaw<<','<<m_Pitch<<','<<m_Time<<','<<m_TimelineFPS<<','<<m_Undo.size()<<','<<m_Dirty<<','<<k.Degrees.x<<','<<k.Degrees.y<<','<<k.Degrees.z<<','<<k.Position.x<<','<<k.Position.y<<','<<k.Position.z<<','<<m_Playing<<','<<m_ShowSwordSphere;
        if(row.str()!=previous){previous=row.str();observation<<previous<<'\n';observation.flush();}
    }
#endif
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0,0));
    ImGui::SetNextWindowSize(ImVec2(m_PanelWidth,display.y));
    ImGui::Begin("アニメーション工房",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextWrapped("対象: %s / %s",ModelLabels[m_Model],ClipLabel(m_ClipIndex));
    ImGui::TextWrapped("接続先: %s / %s",ClipLabel(m_NextClipIndex),m_GamePreviewMode?"本編秒数で確認中":"元モーションと編集時間で確認中");
    DrawPlannerNavigation();
    // Only the editing area scrolls. Saving and undo stay within reach at 720p too.
    const float footerHeight=ImGui::GetFrameHeightWithSpacing()*5.0f+ImGui::GetTextLineHeightWithSpacing()*3.0f;
    ImGui::BeginChild("##EditingSteps",ImVec2(0,-footerHeight));
#if defined(_DEBUG)
    if (workshopReviewFrame == 55) ImGui::SetScrollY(240.0f);
#endif
    if(ImGui::CollapsingHeader("素材の切替・照明・表示の詳細")){
        ImGui::Checkbox("素材のない動作も一覧に表示",&m_ShowUnavailableMotions);
        if(m_Model==0){
            int source=GameTuning::Player().AnimationSourceMode>=.5f?1:0;
            ImGui::SetNextItemWidth(-1);
            if(ImGui::Combo("アニメーション素材",&source,"現在のアニメーション\0 10月10日のアニメーション（保存版）\0"))Request(ChangeAnimationProfile,source);
            ImGui::TextWrapped("素材を切り替えても、追加したガード・反撃・後退は両方に残ります。");
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("確認用の照明", &m_LightPreview,"従来の工房照明\0暗い壁を想定した低照度\0松明の近く\0逆光\0");
        Hint("プレビューだけの照明です。本編のライトは変更しません。");
    }
    ImGui::Separator();
    ImGui::BeginDisabled(m_LocomotionPreview);
    const bool attackPreviewAvailable=m_Model<3 && PlayerCombo::ClipAttack(m_Clip.Name)!=0;
    ImGui::BeginDisabled(!attackPreviewAvailable);
    if(ImGui::Button("本編と同じ攻撃時間で確認"))StartGameplayPreview();
    ImGui::EndDisabled();
    if(!attackPreviewAvailable)ImGui::TextWrapped(m_Model==DungeonBossAssets::PoseModel?
        "ボスは下の接続再生と姿勢・区間の再生で確認できます。実際の攻撃判定と後隙は本編で確認してください。":
        "本編の攻撃時間での確認は、プレイヤーの攻撃1～3を選んでください。");
    if(m_PlannerPage==0){
        if(m_Model==DungeonBossAssets::PoseModel){
            ImGui::TextWrapped("使用モーション: プレイヤーの動きをボスの骨格へ変換した専用素材。姿勢・接続の保存はボス専用で、プレイヤーの設定には影響しません。");
            ImGui::TextWrapped("適用先: ボスのみ。攻撃を選ぶと、この動作を使う攻撃種類の時間・判定・威力を個別に調整できます。体力・判断はF1の「敵」で調整します。");
            if(GameTuning::Enemy(true).EnemyAttackVariationEnabled<.5f)
                ImGui::TextWrapped("攻撃の種類が無効なため、種類別の値は現在の本編では使用しません。F1のボス設定で攻撃の種類を有効にしてください。");
        }
        if(m_Model==EnemyAnimationAssets::PoseModel){
            ImGui::TextWrapped("適用先: 通常敵のみ。攻撃を選ぶと、この動作を使う攻撃種類の時間・判定・威力を個別に調整できます。ボスの同名動作は別設定です。");
            if(GameTuning::Enemy(false).EnemyAttackVariationEnabled<.5f)
                ImGui::TextWrapped("攻撃の種類が無効なため、種類別の値は現在の本編では使用しません。F1の通常敵設定で攻撃の種類を有効にしてください。");
        }
        const auto before=CaptureSnapshot();
        const bool bodyAvailable=m_Model==0 && !m_Mesh.ClipHasBakedAttackPose("Attack01") &&
            !PlayerAnimationProfile::IsOriginalMotionSource(m_Mesh.GetClipSourcePath("Attack01"));
        if(DebugTuningOverlay::DrawPlannerSettings(m_Clip.Name.c_str(),m_Model,[&]{Remember(before);},bodyAvailable))Changed();
    }
    if(m_PlannerPage==1){
        ImGui::BeginDisabled(m_GamePreviewMode);
        DrawJointPicker();ImGui::BeginDisabled(m_CompareMode);DrawJointEditor();ImGui::EndDisabled();
        ImGui::EndDisabled();
        if(m_GamePreviewMode)ImGui::TextWrapped("姿勢を編集するには、下の「姿勢・区間編集へ戻る」を押してください。");
    }
    if(m_PlannerPage==3){
        ImGui::TextWrapped(m_Model==DungeonBossAssets::PoseModel?
            "下の「次の動作」で接続先を選び、接続時間を調整します。ボスは元の動作を保ち、姿勢差の補間だけを保存します。":
            "下の接続タイムラインで「次の動作」を選び、接続時間、支持足、踏み替えを調整します。接続欄はスクロールできます。");
        if(ImGui::Button("Idleへの接続を表示")){
            for(int i=0;i<ClipCount;++i)if(std::string_view(PlayerModelAssets::Clips[i])=="Idle"){SelectPair(i);break;}
            m_GamePreviewMode=false;m_CompareMode=true;m_Playing=false;
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(m_LocomotionPreview);
    if(m_PlannerPage==2){DrawPlaybackSpeedEditor();DrawTimeEditor();}
    ImGui::EndDisabled();
    DrawPlannerSaveSummary();
    if (ImGui::CollapsingHeader("詳しい操作・技術情報"))
    {
        ImGui::TextWrapped("時刻を選び、関節の位置・角度を調整します。数値のドラッグ、直接入力、XYZ位置ハンドルを使えます。別の時刻にもキーを作ると間を補間します。最初・最後に補正ゼロのキーを置けば、一部分だけ修正できます。最初と最後のキーの外側では、そのキーの補正を維持します。");
        ImGui::TextWrapped("保存先: %s",PosePath(m_Clip.Name).c_str());
        ImGui::TextWrapped("保存して本編へ: 姿勢・区間の作業では本編適用をオンにして保存します。時間・接続だけの作業では姿勢の適用を維持します。編集データはモデルごとに独立し、元のFBXは保持されます。");
        ImGui::TextWrapped("Space: 再生/停止、左右: 1コマ、Shift+左右: 前後のキー、F: 選択部位に寄る、Ctrl+C/V: 補正コピー/貼付、Delete: 現在キー削除、Ctrl+S: 保存、Ctrl+Z/Y: 戻す/やり直す。文字入力とハンドル操作中はショートカットを止めます。");
        ImGui::TextWrapped("「確認用の再生速度」はプレビューに使います。「コマごとの再生速度」は、編集の本編適用をオンにして保存すると次のステージから使えます。");
    }
    ImGui::EndChild();
    DrawSavePanel();
    if (m_ShowDiscardDialog) { ImGui::OpenPopup("未保存の編集"); m_ShowDiscardDialog=false; }
    if (ImGui::BeginPopupModal("未保存の編集",nullptr,ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("変更を保存してから移動しますか？");
        if (ImGui::Button("保存して続ける")) { if (Save()) { ExecuteRequest(); ImGui::CloseCurrentPopup(); } }
        ImGui::SameLine(); if (ImGui::Button("破棄して続ける")) { PlannerTuning::RestoreSaved(0);ExecuteRequest(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if (ImGui::Button("キャンセル")) { m_RequestedAction=0; ImGui::CloseCurrentPopup(); }
        ImGui::TextWrapped("%s",m_Status.c_str());
        ImGui::EndPopup();
    }
    ImGui::End();
}
