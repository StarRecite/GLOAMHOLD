#pragma once

#include <SimpleMath.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>

enum class ModelPbrTarget;
struct MATERIAL;

namespace PbrTuning
{
    using DirectX::SimpleMath::Vector4;

    enum class Map { BaseColor, Normal, Roughness, Metallic, Specular, AO, Emissive, CoatNormal, BentNormal, Count };
    enum class Surface { Wall, Floor, Ceiling };
    enum class Scope { Asset, Role, Instance };
    enum class Page { Basic, Coating, Transmission, Lights, Post };
    enum class Control { Number, Toggle, Color, Vector, MapBlend, MapToggle, Model, Alpha, ToneMap, Environment, Bloom };

    struct alignas(16) MaterialValues
    {
#define PBR_VECTOR(name) Vector4 name{};
#include "../../Shader/pbrTuningMaterialLayout.hlsli"
#undef PBR_VECTOR
        bool operator==(const MaterialValues&) const = default;
    };

    struct alignas(16) SceneValues
    {
#define PBR_VECTOR(name) Vector4 name{};
#include "../../Shader/pbrTuningSceneLayout.hlsli"
#undef PBR_VECTOR
        bool operator==(const SceneValues&) const = default;
    };
    struct EditorMaterialOverride{
        MaterialValues Values{};uint64_t Fields=0;
        bool operator==(const EditorMaterialOverride&) const = default;
    };
    using EditorMaterials=std::map<std::string,EditorMaterialOverride>;
    EditorMaterials CaptureEditorMaterials();
    void RestoreEditorMaterials(const EditorMaterials& values);

    struct MaterialSource
    {
        std::string Asset;
        std::string Name;
        std::string Key;
        std::array<std::string, static_cast<size_t>(Map::Count)> Textures;
        MaterialValues Defaults;
        uint32_t AvailableMaps = 0;

        void SetIdentity(std::string_view asset, std::string_view name, unsigned int index);
        void SetMap(Map map, std::string path);
    };

    template<class Values>
    struct Field
    {
        std::string_view Key;
        const char* Label;
        const char* Help;
        Page Tab;
        Control Widget;
        Vector4 Values::* Row;
        int Component;
        float Min;
        float Max;
        Map Texture = Map::Count;
    };

    struct DrawnMaterial
    {
        MaterialSource Source;
        std::string SharedKey;
        std::string Instance;
        std::string Scope;
        uint64_t Seen = 0;
    };

    struct MaterialSelection
    {
        MaterialValues Values;
        bool Overridden = false;
    };

    MaterialValues MaterialDefaults();
    SceneValues SceneDefaults(bool title=false);
    SceneValues& Scene();
    SceneValues& Scene(bool title);
    class SceneScope
    {
    public:
        explicit SceneScope(bool title);
        ~SceneScope();
        SceneScope(const SceneScope&)=delete;
        SceneScope& operator=(const SceneScope&)=delete;
    private:
        bool m_Previous;
    };
    const MaterialSource& StageMaterial(Surface surface);
    MaterialValues StageValues(Surface surface);
    void SetStageNormalEnabled(Surface surface,bool enabled);
    void SetStageNormalStrength(Surface surface,float strength);
    const std::map<std::string, DrawnMaterial>& DrawnMaterials();
    uint64_t Frame();

    std::span<const Field<MaterialValues>> MaterialFields();
    std::span<const Field<SceneValues>> SceneFields();
    std::string EditKey(const DrawnMaterial& entry, Scope scope);
    MaterialValues EditValues(const DrawnMaterial& entry, Scope scope);
    bool HasOverride(const std::string& key);
    void SetField(const std::string& key, size_t index, const MaterialValues& values);
    void ResetField(const std::string& key, size_t index);
    void ResetMaterial(const std::string& key);

    bool Save(const std::filesystem::path& path);
    bool Load(const std::filesystem::path& path);
    const char* FileMessage();

    class ObjectScope
    {
    public:
        explicit ObjectScope(std::string_view object);
        ~ObjectScope();
        ObjectScope(const ObjectScope&) = delete;
        ObjectScope& operator=(const ObjectScope&) = delete;
    private:
        std::string_view m_Previous;
    };

    void BeginFrame(bool world);
    void PrepareWorld(bool world);
    bool HasAlphaOverrides();
    void EndFrame();
    void SetTarget(ModelPbrTarget target);
    bool WantsWeaponSubsets();
    MaterialSelection Resolve(const MaterialSource& source);
    int& DiagnosticView();
    bool& FixedComparison();
    float ShadowMultiplier();
}
