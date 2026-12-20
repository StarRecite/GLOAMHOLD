#pragma once
#include "Scene.h"
#include "CpuSkinnedMesh.h"
#include "PlayerWeaponVisual.h"
#include "WalkAttackConnection.h"
#include "MotionConnection.h"
#include "development/PlannerTuning.h"
#include <iosfwd>
#include <map>
#include <utility>
#include <vector>
#include <memory>
class Player;

class AnimationEditorScene final : public Scene
{
#if defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
public:
    AnimationEditorScene();
    ~AnimationEditorScene() override;
    void Update() override;
    void Draw(Camera*) override;
    bool DrawsWorldObjects() const override { return true; }
    void DrawEditorUI();
    static void RequestPlannerMotion(std::string_view key);

private:
    CpuSkinnedMesh m_Mesh;
    CpuSkinnedMesh m_CompareMesh;
    PlayerWeaponVisual m_Weapon;
    PlayerWeaponVisual m_CompareWeapon;
    PlayerPoseAnimation::Clip m_Clip;
    PlayerPoseAnimation::Clip m_SavedClip;
    struct EditorSnapshot
    {
        PlayerPoseAnimation::Clip Clip;
        WalkAttackConnection::Table Connections;
        std::map<std::string,MotionConnection::Entry> MotionConnections;
        std::map<std::string, PlayerPoseAnimation::PairSettings> PairDrafts;
        float PairEnd=1, PairStart=0, PairBlend=.08f;
        bool PairDirty=false;
        PlannerTuning::Snapshot Tuning;
    };
    std::vector<EditorSnapshot> m_Undo, m_Redo;
    WalkAttackConnection::Table m_Connections, m_SavedConnections;
    std::map<std::string,MotionConnection::Entry> m_MotionConnections,m_SavedMotionConnections;
    bool m_MotionDirty=false,m_MotionCorrectionPreview=true,m_MotionGhost=false;
    int m_MotionPreviewMode=2; // source, target, connected.
    std::vector<std::pair<float,float>> m_MotionCandidates; // Target seconds and pose cost.
    bool m_ConnectionDirty=false;
    int m_ConnectionSelected=-1;
    PlayerPoseAnimation::Key m_CopiedKey;
    bool m_HasCopiedKey = false, m_CommonJointsOnly = true;
    int m_JointGroup = 0;
    float m_AngleStep = 5.0f;
    float m_PositionStep = 0.05f;
    int m_EditMode = 1; // Translation / rotation / sword direction; FK rotation is the default.
    bool m_HasSelection = true, m_EditingSword = false;
    int m_GizmoSpace = 1; // 0 world, 1 selected-node local axes.
    bool m_ShowSwordSphere = true;
    float m_TimelineFPS = 60.f;
    struct SwordPoint
    {
        float Seconds=0, Source=0, Length=0, Error=0, GripError=0;
        DirectX::SimpleMath::Vector3 Direction{},Grip{},Tip{},Elbow{},Pole{},Target{};
        bool Limited=false;
        SwordTrajectory::Chain Arm;
    };
    std::vector<SwordPoint> m_SwordPoints,m_SwordPreviewPoints;
    int m_SwordStart=-1,m_SwordEnd=-1,m_SwordHot=-1;
    bool m_SwordPointsDirty=true,m_SwordPreviewDirty=true,m_SwordPreviewReady=false;
    bool m_ShowSwordPreview=true,m_ShowBeforeSword=false,m_HasSwordBefore=false;
    bool m_SwordCommitTabRequested=false;
    int m_SwordDisplayVariant=0;
    bool m_SwordPreviewRenderDirty=true;
    SwordTrajectory::Settings m_SwordSettings;
    PlayerPoseAnimation::Clip m_SwordPreviewClip,m_SwordBeforeClip;
    SwordTrajectory::Segment m_SwordDraft;
    void CancelSwordRange();
    void RefreshSwordPoints();
    void BuildSwordPreview();
    void MarkSwordRange();
    bool CommitSwordRange();
    int CurrentSwordPoint() const;
    void SelectSwordPoint(int frame);
    bool SwordGeometry(SwordTrajectory::Segment& geometry) const;
    std::vector<SwordPoint> SampleSwordPoints(const PlayerPoseAnimation::Clip& clip);
    void DrawSwordRangeEditor();
    int m_DragKind = 0, m_DragButton = 0;
    float m_DragAngle = 0.f;
    int m_ViewportPickedJoint = -1;
    DirectX::SimpleMath::Vector3 m_DragWorldAxis{},m_DragOrigin{},m_DragRadial{};
    DirectX::SimpleMath::Vector3 m_DragParentMove{};
    DirectX::SimpleMath::Vector3 m_DragSwordDirection{};
    float m_DragSwordRadius = 0.0f;
    int m_DragSwordFrame = -1, m_DragSwordClick = -1;
    bool m_DragSwordStarted = false, m_DragSwordFarSide = false;
    DirectX::SimpleMath::Matrix m_DragNodeMatrix{},m_DragParentMatrix{},m_DragWorldMatrix{};
    bool m_ShowSword = true, m_PreviewWeaponPose = true, m_ShowPositionGizmo = true;
    bool m_PositionInWorldUnits = true, m_FocusJoint = false;
    int m_DragAxis = -1, m_DragJoint = -1;
    bool m_DragChanged = false, m_NumericGestureRemembered = false;
    PlayerPoseAnimation::Key m_DragKey;
    DirectX::SimpleMath::Vector2 m_DragMouse, m_DragScreenUnit;
    DirectX::SimpleMath::Vector2 m_LastViewportSize = DirectX::SimpleMath::Vector2::Zero;
    DirectX::SimpleMath::Vector3 m_FocusPoint = DirectX::SimpleMath::Vector3::Zero;
    DirectX::SimpleMath::Vector3 m_ViewPan = DirectX::SimpleMath::Vector3::Zero;
    int m_Model = 0, m_ClipIndex = 0, m_Joint = 0;
    int m_LightPreview = 0;
    int m_PendingModel = -1, m_PendingClip = -1;
    bool m_ExitRequested = false, m_TestRequested = false;
    bool m_Playing = false, m_Loop = true, m_ShowSkeleton = true, m_ShowOriginal = false;
    std::unique_ptr<Player> m_GamePreview;
    bool m_GamePreviewMode=false,m_GamePreviewPlaying=false,m_GamePreviewCharged=false,m_GamePreviewSaved=false;
    float m_GamePreviewTime=0,m_GamePreviewRelease=.6f,m_GamePreviewSpeed=1;
    int m_PlannerPage=0;
    char m_MotionSearch[96]{};
    bool m_ShowUnavailableMotions=false;
    void SelectPlannerPage(int page);
    void PreparePoseForGameplayTest();
    bool MatchesMotionSearch(int index) const;
    void DrawPlannerNavigation();
    void DrawPlannerSaveSummary();
    void DrawGameplayPreview();
    void EvaluateGameplayPreview(float dt);
    void StartGameplayPreview();
    void UpdateViewportNavigation(bool hovered);
    bool m_Dirty = false, m_ShowDiscardDialog = false;
    float m_Time = 0.0f, m_Speed = 1.0f;
    bool m_IntervalPreview=false;
    float m_IntervalStart=0.f,m_IntervalEnd=1.f;
    float m_TimeRangeBegin=0.f,m_TimeRangeEnd=.1f;
    int m_SelectedTimeInterval=-1;
    float m_CutStart=.25f,m_CutEnd=.35f;
    bool m_CompareMode = false, m_PairPlaying = false, m_PairDirty = false;
    bool m_LocomotionPreview=false, m_LocomotionPreviewBlend=false, m_LocomotionPreviewPlaying=true;
    bool m_LocomotionPreviewRunning=false, m_LocomotionPreviewBackward=false;
    float m_LocomotionPreviewDirection=0.f, m_LocomotionPreviewSpeed=0.f, m_LocomotionPreviewPhase=0.f;
    LocomotionBlendSpace::Weights m_LocomotionPreviewWeights;
    bool m_NeutralPreview=true;
    int m_NextClipIndex = 1;
    float m_PairEnd = 1.0f, m_PairStart = 0.0f, m_PairBlend = 0.08f, m_PairTime = 0.0f;
    using PairSettings = PlayerPoseAnimation::PairSettings;
    std::map<std::string, PairSettings> m_PairDrafts;
    float m_Distance = 12.0f, m_Yaw = 3.14159265f, m_Pitch = 0.15f, m_FocusHeight = 3.0f;
    float m_PanelWidth = 420.0f, m_TimelineHeight = 240.0f;
    float m_ViewportTop=180.f,m_RenderViewportTop=180.f,m_RenderViewportHeight=300.f;
    DirectX::SimpleMath::Matrix m_World, m_View, m_Projection;
    std::string m_Status;
    char m_Filter[128]{};
    int m_RequestedAction = 0, m_RequestedValue = 0;

    void OpenModel(int model);
    void OpenClip(int index);
    void AdvancePreviewTime(float deltaTime);
    bool Save();
    void LoadSaved();
    void Remember();
    EditorSnapshot CaptureSnapshot() const;
    void Remember(const EditorSnapshot& before);
    void ApplySnapshot(const EditorSnapshot& snapshot);
    void Changed();
    void Undo();
    void Redo();
    void TogglePlayback();
    void SeekKey(bool next);
    void HandleShortcuts();
    PlayerPoseAnimation::Key SelectedKey() const;
    void CopySelectedKey();
    void PasteSelectedKey();
    void DeleteSelectedKey();
    void FocusSelectedJoint();
    bool HasSelection() const;
    bool CanTranslateSelected() const;
    void SelectJoint(int joint,bool sword=false);
    void SelectSword();
    void StepFrame(int direction);
    bool SwordFrame(DirectX::SimpleMath::Vector3& grip,DirectX::SimpleMath::Vector3& tip,bool& measured) const;
    void DrawPoseGizmo(bool hovered,float overlayBottom);
    bool ApplyWorldGizmoRotation(const DirectX::SimpleMath::Matrix& delta);
    bool ApplySwordFrameRotation(const DirectX::SimpleMath::Matrix& delta);
    float ModelScale() const;
    bool CanPreviewWeaponCarry() const;
    const char* ClipLabel(int index) const;
    void DrawJointPicker();
    void DrawJointEditor();
    void DrawSavePanel();
    void DrawTimeEditor();
    void DrawPlaybackSpeedEditor();
    bool SetPlaybackSpeedKey(double source, double rate);
    bool ApplyTimeline(const AnimationTimeMap::Edit& edit);
    float SourceTimeNormalized() const;
    void Request(int action, int value = 0);
    void ExecuteRequest();
    void DrawViewport();
    void DrawTimeline();
    void DrawLocomotionPreview();
    void SetLocomotionPreview(bool active);
    void EvaluateLocomotionPreview(float elapsed=0.0f);
    void DrawPairTimeline();
    void DrawWalkAttackConnections();
    void DrawMotionConnections();
    void FindMotionCandidates();
    void LoadMotionConnections();
    bool SaveMotionConnections();
    MotionConnection::Context MotionContext(const char* target) const;
    void EvaluatePair();
    void LoadPair();
    bool SavePair();
    bool ReadPair(std::istream& in);
    void WritePair(std::ostream& out) const;
    void SelectPair(int nextClip);
    void RememberPairDraft();
    float* PairGameBlendValue() const;
    float PairGameBlendSeconds() const;
    void ApplyPairBlendToGame();
    void ApplyPairTrimToGame();
    bool UsesSavedComboPair(const char* target) const;
    bool UsesSavedAttackIdlePair(const char* target) const;
    PairSettings EffectivePair() const;
    AnimationTimeMap::Map ComboClipTimeMap(const CpuSkinnedMesh& mesh, const std::string& clip) const;
    float SampleComboDestination(const char* clip, float start, float elapsed, float* duration = nullptr) const;
    float PairLeadSeconds() const;
    float PairDuration() const;
    void EvaluatePose();
    float Duration() const;
    bool HasMainMotionProfile() const;
    std::string PosePath(const std::string& clip) const;
    float FrontYaw() const;
};
