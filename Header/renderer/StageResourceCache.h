#pragma once
#include <assimp/Importer.hpp>
#include "MainPlayerMotionPaths.h"
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include "stb_image.h"
#include <atomic>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

// CPU-only cache. Importer owns its immutable scene; shared_ptr keeps it alive
// through main-thread consumption. No D3D device/context or Game access here.
namespace StageResourceCache
{
struct Image {
    int width = 0, height = 0, channels = 0;
    std::shared_ptr<unsigned char> pixels;
};
inline thread_local bool PreparingCpu = false;
inline std::mutex mutex;
inline std::unordered_map<std::string, std::vector<unsigned char>> shaders;
inline std::vector<unsigned char> Compile(const std::string& filename) {
    { std::lock_guard<std::mutex> lock(mutex);
      auto it = shaders.find(filename); if(it != shaders.end()) return it->second; }
    Microsoft::WRL::ComPtr<ID3DBlob> code, error;
    const auto wide = std::filesystem::path(filename).wstring();
    const char* profile = filename.find("VS") != std::string::npos ? "vs_5_0" : "ps_5_0";
    HRESULT hr = D3DCompileFromFile(wide.c_str(),nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,
        "main",profile,D3DCOMPILE_ENABLE_STRICTNESS,0,code.GetAddressOf(),error.GetAddressOf());
    if(FAILED(hr)) throw std::runtime_error(error ? std::string((char*)error->GetBufferPointer(),error->GetBufferSize()) : filename);
    auto* bytes = static_cast<unsigned char*>(code->GetBufferPointer());
    std::vector<unsigned char> result(bytes, bytes + code->GetBufferSize());
    std::lock_guard<std::mutex> lock(mutex); shaders[filename] = result; return result;
}
inline std::unordered_map<std::string, std::shared_ptr<Assimp::Importer>> scenes;
inline std::unordered_map<std::string, Image> images;
inline std::unordered_map<const unsigned char*, Image> embeddedImages;
inline Image DecodeMemory(const unsigned char* data, int length) {
    { std::lock_guard<std::mutex> lock(mutex);
      auto it = embeddedImages.find(data); if(it != embeddedImages.end()) return it->second; }
    Image img;
    img.pixels = std::shared_ptr<unsigned char>(
        stbi_load_from_memory(data,length,&img.width,&img.height,&img.channels,4),stbi_image_free);
    if(!img.pixels) throw std::runtime_error("Embedded image decode failed");
    return img; // Cache only importer-owned memory below; arbitrary callers may reuse addresses.
}
inline std::string Key(const std::string& p) {
    return std::filesystem::path(p).lexically_normal().generic_string();
}
inline std::shared_ptr<Assimp::Importer> Model(const std::string& filename) {
    const auto key = Key(filename);
    { std::lock_guard<std::mutex> lock(mutex);
      auto it = scenes.find(key); if (it != scenes.end()) return it->second; }
    auto importer = std::make_shared<Assimp::Importer>();
    const bool staticModel = filename.find("PaladinStatic") != std::string::npos;
    const bool compiledModel = std::filesystem::path(filename).extension() == ".assbin";
    if (!staticModel) importer->SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
    const unsigned int flags = aiProcess_ConvertToLeftHanded | aiProcess_Triangulate |
        (staticModel ? 0u : (compiledModel ? 0u : aiProcess_GenSmoothNormals) | aiProcess_LimitBoneWeights);
    // Indexed assbin meshes already contain offline-generated normals. Assimp's
    // normal generator requires verbose vertices and rejects compact scenes.
    const auto* scene = importer->ReadFile(filename, flags);
    if (!scene || !scene->mRootNode) throw std::runtime_error(filename + ": " + importer->GetErrorString());
    if (filename.find("Anim_") != std::string::npos && !scene->HasAnimations())
        throw std::runtime_error("Missing animation: " + filename);
    if (filename.find("Character.fbx") != std::string::npos && !scene->HasMeshes())
        throw std::runtime_error("Missing mesh: " + filename);
    for(unsigned int i=0; i<scene->mNumTextures; ++i) {
        const auto* texture = scene->mTextures[i];
        if(texture->mHeight == 0) {
            const auto* data = reinterpret_cast<const unsigned char*>(texture->pcData);
            auto image = DecodeMemory(data,static_cast<int>(texture->mWidth));
            std::lock_guard<std::mutex> lock(mutex); embeddedImages.emplace(data,std::move(image));
        }
    }
    std::lock_guard<std::mutex> lock(mutex);
    return scenes.emplace(key, importer).first->second;
}
inline Image Decode(const std::string& filename) {
    const auto key = Key(filename);
    { std::lock_guard<std::mutex> lock(mutex);
      auto it = images.find(key); if (it != images.end()) return it->second; }
    Image img;
    img.pixels = std::shared_ptr<unsigned char>(
        stbi_load(filename.c_str(), &img.width, &img.height, &img.channels, 4), stbi_image_free);
    if (!img.pixels) throw std::runtime_error("Image decode failed: " + filename);
    std::lock_guard<std::mutex> lock(mutex);
    return images.emplace(key, img).first->second;
}
inline std::vector<std::string> Manifest(bool mainMotions = false, bool includeStageTextures = true) {
    std::vector<std::string> jobs{"Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl", "assets/model/PlayerAnimated/Model/Character.fbx", "assets/model/PaladinStatic/paladin_static_idle.fbx"};
    for (const char* clip : {"Idle","Walk","Run","Jump","Attack01","Attack02","Attack03",
                            "DodgeForward","DodgeBack","DodgeLeft","DodgeRight","Hit","Death"})
        jobs.push_back(std::string("assets/model/PlayerAnimated/Animations/Anim_") + clip + ".fbx");
    if(mainMotions)
    {
        for(const char* clip:MainPlayerMotionPaths::Replacements)jobs.push_back(MainPlayerMotionPaths::File(clip));
        for(const char* clip:MainPlayerMotionPaths::Extras)
            if(std::filesystem::exists(MainPlayerMotionPaths::File(clip)))jobs.push_back(MainPlayerMotionPaths::File(clip));
    }
    if (includeStageTextures)
        for (const char* surface : {"Wall", "Floor", "Ceiling"})
        {
            jobs.push_back(std::string("assets/Generated/Environment/") + surface + "/" + surface + "_BaseColor.png");
            jobs.push_back(std::string("assets/Generated/Environment/") + surface + "/" + surface + "_Normal.png");
        }
    for (const auto& entry : std::filesystem::recursive_directory_iterator("assets/model/PlayerAnimated/Model"))
        if (entry.is_regular_file()) {
            const auto ext = entry.path().extension().string();
            if (ext == ".png" || ext == ".jpg" || ext == ".tga")
                jobs.push_back(entry.path().generic_string());
        }
    return jobs;
}
inline void Clear() {
    std::lock_guard<std::mutex> lock(mutex);
    embeddedImages.clear(); scenes.clear(); images.clear(); shaders.clear();
}
}
