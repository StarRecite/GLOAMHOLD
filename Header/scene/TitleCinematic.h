#pragma once

#include "Camera.h"
#include "CpuSkinnedMesh.h"
#include "FlameTorch.h"
#include "GameTuning.h"
#include "PbrTuning.h"
#include "PlayerWeaponVisual.h"
#include "PresentationTrial.h"
#include "Renderer.h"
#include <algorithm>
#include <array>
#include <memory>

class FieldGround;

// A title-only camera path. The preview actor remains in Idle throughout.
class TitleCinematic final
{
    using V = DirectX::SimpleMath::Vector3;
    using M = DirectX::SimpleMath::Matrix;
    Camera camera;
    M playerWorld = M::Identity;
    float time = 0.f;
    bool paused = false;

    static float Smooth(float value)
    {
        value = std::clamp(value, 0.f, 1.f);
        return value * value * (3.f - 2.f * value);
    }

    void UpdateWorld()
    {
        const auto& s = PresentationTrial::Current();
        const auto& tuning = GameTuning::Player();
        playerWorld = M::CreateScale(tuning.AnimatedModelScale) * M::CreateFromYawPitchRoll(
            DirectX::XMConvertToRadians(tuning.AnimatedModelYawOffsetDeg + s.ModelYawDeg),
            DirectX::XMConvertToRadians(tuning.AnimatedModelPitchOffsetDeg),
            DirectX::XMConvertToRadians(tuning.AnimatedModelRollOffsetDeg)) *
            M::CreateTranslation(V(s.ModelPosition[0], s.ModelPosition[1], s.ModelPosition[2]));
    }

    void UpdateCamera(bool starting, float startElapsed)
    {
        const auto& s = PresentationTrial::Current();
        const V front(s.TitleEye[0], s.TitleEye[1], s.TitleEye[2]);
        const V focus(s.TitleFocus[0], s.TitleFocus[1], s.TitleFocus[2]);
        const V actor(s.ModelPosition[0], s.ModelPosition[1], s.ModelPosition[2]);
        const std::array<V, 6> eyes = {
            front + V(-1.8f,1.1f,1.8f), front,
            actor + V(-4.4f,2.7f,-6.5f), actor + V(-5.8f,3.7f,-5.4f),
            front + V(0,.4f,1.f), front + V(-1.8f,1.1f,1.8f)
        };
        const std::array<V, 6> targets = {
            focus + V(0,0,2), focus,
            actor + V(-1.f,2.4f,1.f), actor + V(-.6f,2.3f,2.f),
            focus, focus + V(0,0,2)
        };
        constexpr std::array<float, 6> marks = {0,5,10,20,25,30};
        int segment = 0;
        while (segment < 4 && time >= marks[segment + 1]) ++segment;
        auto sample = [&](const std::array<V, 6>& points) {
            const float t = std::clamp((time-marks[segment]) /
                (marks[segment+1]-marks[segment]), 0.f, 1.f);
            return V::CatmullRom(points[segment==0?4:segment-1], points[segment],
                points[segment+1], points[segment==4?1:segment+2], t);
        };
        V eye = sample(eyes);
        V aim = sample(targets);
        eye.x = std::clamp(eye.x, -6.f, 6.f);
        eye.z = std::clamp(eye.z, -33.f, 16.f);
        if (starting)
        {
            const float t = Smooth(startElapsed / (std::max)(s.CameraMoveSec, .05f));
            eye = V::Lerp(eye, actor + V(0,3.3f,9.f), t);
            aim = V::Lerp(aim, focus, t);
        }
        const float wide = 20.f * (1.f - Smooth(time / 8.f));
        camera.SetTitlePose(eye, aim, s.TitleFovDeg + wide);
    }

public:
    void Init(CpuSkinnedMesh& player, FieldGround*)
    {
        camera.Init();
        Restart(player);
    }
    bool IsReady() const { return true; }
    bool IsPaused() const { return paused; }
    void SetPaused(bool value) { paused = value; }
    float GetTime() const { return time; }
    float GetResetFade() const { return (std::max)(1.f-Smooth(time/.75f),Smooth((time-28.5f)/1.2f)); }
    const char* GetSegmentName() const
    {
        if (time < 5.f) return "全景";
        if (time < 25.f) return "カメラ移動";
        return "復帰";
    }
    void Restart(CpuSkinnedMesh& player)
    {
        time = 0.f;
        paused = false;
        player.ResetTransitionHistory();
        player.Play("Idle", true, GameTuning::Animation().IdleSpeed, true);
        player.Update(0.f, static_cast<int>(GameTuning::Player().SkinningMatrixMode));
        UpdateWorld();
    }
    void Update(CpuSkinnedMesh& player, PlayerWeaponVisual&, float delta, bool starting)
    {
        const float dt = paused ? 0.f : std::clamp(delta, 0.f, .1f);
        time += dt;
        if (time >= 30.f && !starting) Restart(player);
        if (starting) time = (std::min)(time, 29.9f);
        UpdateWorld();
        player.Update(dt, static_cast<int>(GameTuning::Player().SkinningMatrixMode));
    }
    Camera* PrepareCamera(bool starting, float elapsed)
    {
        UpdateCamera(starting, elapsed);
        return &camera;
    }
    const M& PlayerWorld() const { return playerWorld; }
    void DrawShadows(CpuSkinnedMesh&, PlayerWeaponVisual&) {}
    void DrawActors(CpuSkinnedMesh& player, PlayerWeaponVisual& weapon)
    {
        M world = playerWorld;
        Renderer::SetWorldMatrix(&world);
        const PbrTuning::ObjectScope scope("Player");
        player.Draw(ModelPbrTarget::PlayerArmor);
        weapon.Draw(player,world,GameTuning::Player().ShowSwordModel>=.5f);
    }
    void DrawEffects(bool, std::array<std::unique_ptr<FlameTorch>,2>& torches)
    {
        camera.SetCamera();
        for (auto& torch : torches)
            if (torch) torch->DrawTitlePreview(camera.GetViewMatrix(),camera.GetProjectionMatrix(),camera.GetPosition());
    }
};
