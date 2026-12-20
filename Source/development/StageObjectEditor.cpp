#include "development/StageObjectEditor.h"

#include "Camera.h"
#include "GameTuning.h"
#include "PointLighting.h"
#include "Game.h"
#include "HunterPlayer.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <map>
#include <array>

using namespace DirectX;
using namespace DirectX::SimpleMath;

namespace
{
	using EditorTransform = StageObjectEditor::Transform;
	using EditorEntry = StageObjectEditor::Entry;
	std::vector<EditorEntry> g_Entries;
	std::unordered_map<std::string, EditorEntry> g_Loaded;
	unsigned long long g_NextId = 1;
	std::uint64_t g_Revision = 1;
	std::array<int,PointLighting::MaxLights> g_TorchEntryIndices{};
	int g_Selected = -1;
	char g_Search[96]{};
	int g_Category = 0;
	bool g_ShowGuide = true;
	std::string g_Status;
	std::filesystem::path SavePath()
	{

		const auto* text = reinterpret_cast<const char8_t*>(GameTuning::GetTuningFilePath());
		return std::filesystem::path(std::u8string(text)).parent_path() / "StageObjectTransforms.tsv";
	}
	constexpr const char* LogPath = "stage-object-editor.log";
	void WriteLog(const std::string& message)
	{
		std::ofstream log(LogPath, std::ios::app); if (log) log << message << '\n';
	}

	bool NearlyEqual(const Vector3& a, const Vector3& b)
	{
		return (a - b).LengthSquared() < 0.000001f;
	}

	bool Equals(const EditorTransform& a, const EditorTransform& b)
	{
		return NearlyEqual(a.Position, b.Position) && NearlyEqual(a.Rotation, b.Rotation) && NearlyEqual(a.Scale, b.Scale);
	}

	bool Matches(const EditorEntry& e)
	{
		if (!e.Enabled) return false;
		static const char* categories[] = { "すべて", "床", "壁", "天井", "柱", "階段", "松明", "その他" };
		if (g_Category > 0 && e.Category != categories[g_Category]) return false;
		if (!g_Search[0]) return true;
		const std::string needle(g_Search);
		return e.JapaneseName.find(needle) != std::string::npos || e.Id.find(needle) != std::string::npos ||
			e.Resource.find(needle) != std::string::npos;
	}

#ifndef STAGE_EDITOR_HEADLESS
	bool Project(const Vector3& point, Camera* camera, ImVec2& out)
	{
		if (!camera) return false;
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		const XMMATRIX view = XMLoadFloat4x4(&camera->GetViewMatrix());
		const XMMATRIX projection = XMLoadFloat4x4(&camera->GetProjectionMatrix());
		const XMVECTOR projected = XMVector3Project(XMLoadFloat3(&point), 0.0f, 0.0f, display.x, display.y,
			0.0f, 1.0f, projection, view, XMMatrixIdentity());
		XMFLOAT3 p{}; XMStoreFloat3(&p, projected);
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.z < 0.0f || p.z > 1.0f) return false;
		out = ImVec2(p.x, p.y);
		return true;
	}

	void DrawSelectionGuide(const EditorEntry& entry, Camera* camera)
	{
		if (!g_ShowGuide || !camera) return;
		const Vector3 center = entry.Current.Position;
		const float axisLength = (std::max)(1.0f, entry.LocalHalfExtent.Length() * 0.18f);
		const Matrix rotation = Matrix::CreateFromYawPitchRoll(entry.Current.Rotation.y, entry.Current.Rotation.x, entry.Current.Rotation.z);
		const Vector3 axes[3] = {
			Vector3::Transform(Vector3::UnitX * axisLength, rotation) + center,
			Vector3::Transform(Vector3::UnitY * axisLength, rotation) + center,
			Vector3::Transform(Vector3::UnitZ * axisLength, rotation) + center };
		ImVec2 c{}; if (!Project(center, camera, c)) return;
		ImDrawList* draw = ImGui::GetForegroundDrawList();
		const ImU32 colors[3] = { IM_COL32(255,70,70,255), IM_COL32(80,255,100,255), IM_COL32(80,150,255,255) };
		for (int i = 0; i < 3; ++i) { ImVec2 p{}; if (Project(axes[i], camera, p)) draw->AddLine(c, p, colors[i], 3.0f); }
		const Vector3 h(entry.LocalHalfExtent.x * std::fabs(entry.Current.Scale.x),
			entry.LocalHalfExtent.y * std::fabs(entry.Current.Scale.y), entry.LocalHalfExtent.z * std::fabs(entry.Current.Scale.z));
		ImVec2 corners[8]{}; bool valid[8]{};
		for (int i = 0; i < 8; ++i) {
			Vector3 local((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z);
			valid[i] = Project(Vector3::Transform(local, rotation) + center, camera, corners[i]);
		}
		const int edges[12][2] = {{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
		for (auto& edge : edges) if (valid[edge[0]] && valid[edge[1]]) draw->AddLine(corners[edge[0]], corners[edge[1]], IM_COL32(255,210,70,220), 1.5f);
	}
#endif
}

void StageObjectEditor::Initialize()
{
	g_Entries.clear(); g_Loaded.clear(); g_Selected = -1; g_Revision = 1; g_Status.clear(); g_TorchEntryIndices.fill(-1);
	PointLighting::Count = PointLighting::DefaultCount;
	Load();
}

void StageObjectEditor::Shutdown() { g_Entries.clear(); g_Loaded.clear(); g_Selected = -1; }

const EditorTransform& StageObjectEditor::Ensure(const char* id, const char* japaneseName, const char* category,
	const char* resource, const EditorTransform& initial, const Vector3& localHalfExtent, bool initiallyEnabled)
{
	auto found = std::find_if(g_Entries.begin(), g_Entries.end(), [id](const EditorEntry& e) { return e.Id == id; });
	if (found != g_Entries.end()) return found->Current;
	EditorEntry entry{};
	entry.Id = id; entry.JapaneseName = japaneseName; entry.Category = category; entry.Resource = resource;
	entry.Initial = initial; entry.Current = initial; entry.LocalHalfExtent = localHalfExtent;
	entry.InitiallyEnabled = entry.Enabled = initiallyEnabled;
	entry.InstanceId = entry.Id;
	if (auto loaded = g_Loaded.find(entry.Id); loaded != g_Loaded.end()) {
		const auto& saved = loaded->second;
		entry.Current = saved.Current; entry.Enabled = saved.Enabled;
		entry.InstanceId = saved.InstanceId.empty() ? entry.Id : saved.InstanceId;
		entry.LightIntensity = saved.LightIntensity; entry.LightRange = saved.LightRange; entry.LightFlicker = saved.LightFlicker;
		if (!saved.JapaneseName.empty()) entry.JapaneseName = saved.JapaneseName;
		WriteLog("APPLY " + entry.Id);
	}
	entry.Dirty = !Equals(entry.Initial, entry.Current);
	g_Entries.emplace_back(entry);
	return g_Entries.back().Current;
}

const EditorTransform* StageObjectEditor::FindTransform(const std::string& id)
{
	auto found = std::find_if(g_Entries.begin(), g_Entries.end(), [&id](const EditorEntry& e) { return e.Id == id; });
	return found == g_Entries.end() ? nullptr : &found->Current;
}

const EditorTransform& StageObjectEditor::GetTorchTransform(int lightIndex, const Vector3& fallbackPosition)
{
	const int safeIndex=std::clamp(lightIndex,0,PointLighting::MaxLights-1);
	if (g_TorchEntryIndices[safeIndex]>=0 && g_TorchEntryIndices[safeIndex]<static_cast<int>(g_Entries.size()))
		return g_Entries[g_TorchEntryIndices[safeIndex]].Current;
	char id[32]{}; sprintf_s(id, "stage.torch.%02d", safeIndex + 1);
	EditorTransform initial{}; initial.Position = fallbackPosition;
	const auto& transform=Ensure(id, (std::string("松明_") + (lightIndex + 1 < 10 ? "0" : "") + std::to_string(lightIndex + 1)).c_str(),
		"松明", "Procedural/WallTorch", initial, Vector3(0.7f, 1.25f, 0.7f), safeIndex < PointLighting::DefaultCount);
	// Resolve once; subsequent light/flame updates avoid strings and a full registry scan.
	for(int i=0;i<static_cast<int>(g_Entries.size());++i) if(&g_Entries[i].Current==&transform){g_TorchEntryIndices[safeIndex]=i;break;}
	return transform;
}

Vector3 StageObjectEditor::GetTorchPosition(int lightIndex, const Vector3& fallbackPosition)
{
	return GetTorchTransform(lightIndex,fallbackPosition).Position;
}

std::uint64_t StageObjectEditor::GetRevision() { return g_Revision; }

std::vector<StageObjectEditor::Entry> StageObjectEditor::Instances(const std::string& prototype)
{
    std::vector<Entry> result;
    for (const auto& e : g_Entries) if (e.Enabled && (e.Id == prototype || (e.Added && e.Prototype == prototype))) result.push_back(e);
    return result;
}
bool StageObjectEditor::IsEnabled(const std::string& id)
{
    for (const auto& e : g_Entries) if(e.Id == id) return e.Enabled;
    return true;
}
const StageObjectEditor::Entry& StageObjectEditor::TorchEntry(int index)
{
    index = std::clamp(index, 0, PointLighting::MaxLights - 1);
    GetTorchTransform(index, PointLighting::Positions[index] + Vector3(0, GameTuning::Torch().TorchHeightOffset, 0));
    return g_Entries[g_TorchEntryIndices[index]];
}
bool StageObjectEditor::TorchEnabled(int index)
{
    return index >= 0 && index < std::clamp(PointLighting::Count,0,PointLighting::MaxLights) && TorchEntry(index).Enabled;
}
bool StageObjectEditor::Add(const std::string& category, const Vector3& position)
{
    // Register the whole pool before retaining iterators into the editor registry.
    if (category=="松明") for(int i=0;i<PointLighting::MaxLights;++i) TorchEntry(i);
    if (std::count_if(g_Entries.begin(),g_Entries.end(),[](const Entry& e){return e.Enabled;}) >= 512) {
        g_Status="配置上限（512個）に達しました"; return false;
    }
    auto source=std::find_if(g_Entries.begin(),g_Entries.end(),[&](const Entry& e){return !e.Added && e.Category==category;});
    if(source==g_Entries.end()){g_Status="この種類のリソースがありません";return false;}
    const std::string id="instance."+std::to_string(g_NextId++);
    if(category=="松明") {
        int slotIndex=-1;
        for(int i=0;i<PointLighting::MaxLights;++i) if(!TorchEntry(i).Enabled){slotIndex=i;break;}
        if(slotIndex<0){g_Status="松明の配置上限（"+std::to_string(PointLighting::MaxLights)+"基）に達しました";return false;}
        auto slot=g_Entries.begin()+g_TorchEntryIndices[slotIndex];
        slot->Enabled=true; slot->Current=slot->Initial; slot->Current.Position=position;
        slot->InstanceId=id; slot->JapaneseName="松明_追加"+id.substr(9); slot->LightIntensity=slot->LightRange=slot->LightFlicker=-1;
        slot->Dirty=true; g_Selected=static_cast<int>(slot-g_Entries.begin());
        PointLighting::Count=(std::max)(PointLighting::Count,slotIndex+1);
    } else {
        Entry e=*source; e.Id=id; e.InstanceId=id; e.Prototype=source->Id; e.Added=true; e.Enabled=true; e.Dirty=true;
        e.JapaneseName=category+"_追加"+id.substr(9); e.Current=e.Initial; e.Current.Position=position;
        // New instances start at a manageable size, while reusing the existing geometry/material recipe.
        Vector3 size=category=="床" || category=="天井" ? Vector3(2,.1f,2) : category=="柱" ? Vector3(.7f,2,.7f) : category=="階段" ? Vector3(2,.25f,1) : Vector3(2,2,.45f);
        e.Current.Scale=Vector3(size.x/(std::max)(e.LocalHalfExtent.x,.01f),size.y/(std::max)(e.LocalHalfExtent.y,.01f),size.z/(std::max)(e.LocalHalfExtent.z,.01f));
        e.Initial=e.Current; g_Entries.push_back(e);g_Selected=static_cast<int>(g_Entries.size())-1;
    }
    g_Category=0;g_Search[0]=0;++g_Revision;g_Status="追加しました: "+g_Entries[g_Selected].JapaneseName;return true;
}
bool StageObjectEditor::Remove(const std::string& instanceId)
{
    for(auto& e:g_Entries) if(e.InstanceId==instanceId && e.Enabled) {
        e.Enabled=false;e.Dirty=true;++g_Revision;g_Selected=-1;g_Status="削除しました: "+e.JapaneseName;return true;
    }
    return false;
}
void StageObjectEditor::ResetLayout()
{
    g_Entries.erase(std::remove_if(g_Entries.begin(),g_Entries.end(),[](const Entry& e){return e.Added;}),g_Entries.end());
    for(auto& e:g_Entries){e.Enabled=e.InitiallyEnabled;e.Current=e.Initial;e.InstanceId=e.Id;e.LightIntensity=e.LightRange=e.LightFlicker=-1;e.Dirty=true;}
    g_Loaded.clear();g_TorchEntryIndices.fill(-1);g_Selected=-1;PointLighting::Count=PointLighting::DefaultCount;++g_Revision;
    g_Status="初期配置へ戻しました（保存するまでファイルは変更されません）";
}
bool StageObjectEditor::Save()
{
    // Save is also available before the stage registers all of its objects.
    // Keep loaded, not-yet-registered entries instead of erasing their layout.
    std::map<std::string,Entry> snapshot(g_Loaded.begin(),g_Loaded.end());
    for(const auto& e:g_Entries) snapshot[e.Id]=e;
    if(snapshot.empty()){
        g_Status="配置はまだ未編集のため、既存の保存ファイルをそのまま保持しました";
        return true;
    }
    const auto path=SavePath();std::error_code error;std::filesystem::create_directories(path.parent_path(),error);
    if(error){g_Status="配置の保存先フォルダーを作成できませんでした";return false;}
    auto temporary=path;temporary += ".tmp";
    std::ofstream file(temporary,std::ios::trunc);
    if(!file){g_Status="保存に失敗しました";return false;}
    file<<"# GLOAMHOLD Stage Instances v2\n# next "<<g_NextId<<'\n'<<std::setprecision(9);
    for(const auto& [id,e]:snapshot){const auto& t=e.Current;
        file<<e.Id<<'\t'<<t.Position.x<<'\t'<<t.Position.y<<'\t'<<t.Position.z<<'\t'
            <<XMConvertToDegrees(t.Rotation.x)<<'\t'<<XMConvertToDegrees(t.Rotation.y)<<'\t'<<XMConvertToDegrees(t.Rotation.z)<<'\t'
            <<t.Scale.x<<'\t'<<t.Scale.y<<'\t'<<t.Scale.z<<'\t'<<e.Enabled<<'\t'<<e.Added<<'\t'
            <<std::quoted(e.Prototype)<<'\t'<<std::quoted(e.InstanceId)<<'\t'<<std::quoted(e.JapaneseName)<<'\t'
            <<std::quoted(e.Category)<<'\t'<<std::quoted(e.Resource)<<'\t'
            <<e.LocalHalfExtent.x<<'\t'<<e.LocalHalfExtent.y<<'\t'<<e.LocalHalfExtent.z<<'\t'
            <<e.LightIntensity<<'\t'<<e.LightRange<<'\t'<<e.LightFlicker<<'\n';
    }
    file.close();if(!file){g_Status="保存に失敗しました";return false;}
    // Replace atomically on the same volume; retain a backup of the last saved layout.
    if(std::filesystem::exists(path)) std::filesystem::copy_file(path,path.wstring()+L".bak",std::filesystem::copy_options::overwrite_existing,error);
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){g_Status="保存ファイルの置換に失敗しました";return false;}
    for(auto& e:g_Entries)e.Dirty=false;
    g_Loaded.clear();for(const auto& [id,e]:snapshot)g_Loaded.emplace(id,e);
    g_Status="配置・削除状態・ライト設定を保存しました";WriteLog("SAVE v2 entries="+std::to_string(snapshot.size()));return true;
}
std::string StageObjectEditor::GetSaveFilePath()
{
    const auto path=SavePath().generic_u8string();
    return std::string(reinterpret_cast<const char*>(path.data()),path.size());
}
const char* StageObjectEditor::GetLastFileMessage() { return g_Status.c_str(); }
bool StageObjectEditor::Load()
{
    std::ifstream file(SavePath());if(!file){g_Status="保存データなし（初期配置を使用）";return false;}
    std::unordered_map<std::string,Entry> loaded;std::string line;unsigned long long next=g_NextId;int invalid=0;bool v2=false;
    while(std::getline(file,line)){
        if(line.find("Instances v2")!=std::string::npos){v2=true;continue;}
        if(line.rfind("# next ",0)==0){std::istringstream n(line.substr(7));n>>next;continue;}
        if(line.empty()||line[0]=='#')continue;
        std::istringstream s(line);Entry e;Vector3 degrees;auto& t=e.Current;
        if(!(s>>e.Id>>t.Position.x>>t.Position.y>>t.Position.z>>degrees.x>>degrees.y>>degrees.z>>t.Scale.x>>t.Scale.y>>t.Scale.z)){++invalid;continue;}
        e.InstanceId=e.Id;
        if(v2 && !(s>>e.Enabled>>e.Added>>std::quoted(e.Prototype)>>std::quoted(e.InstanceId)>>std::quoted(e.JapaneseName)>>std::quoted(e.Category)>>std::quoted(e.Resource)
            >>e.LocalHalfExtent.x>>e.LocalHalfExtent.y>>e.LocalHalfExtent.z>>e.LightIntensity>>e.LightRange>>e.LightFlicker)){++invalid;continue;}
        if(!std::isfinite(t.Position.x+t.Position.y+t.Position.z+degrees.x+degrees.y+degrees.z+t.Scale.x+t.Scale.y+t.Scale.z+e.LightIntensity+e.LightRange+e.LightFlicker)||t.Scale.x<=0||t.Scale.y<=0||t.Scale.z<=0||loaded.count(e.Id)||loaded.size()>=4096){++invalid;continue;}
        t.Rotation=Vector3(XMConvertToRadians(degrees.x),XMConvertToRadians(degrees.y),XMConvertToRadians(degrees.z));
        e.LightIntensity=std::clamp(e.LightIntensity,-1.f,10.f);e.LightRange=std::clamp(e.LightRange,-1.f,25.f);e.LightFlicker=std::clamp(e.LightFlicker,-1.f,.15f);
        if(e.Added && (e.Prototype.rfind("stage.",0)!=0 || e.Category=="松明" || e.Id.rfind("instance.",0)!=0)){++invalid;continue;}
        if(e.Added)e.Initial=e.Current;
        loaded.emplace(e.Id,e);
    }
    if(std::count_if(loaded.begin(),loaded.end(),[](const auto& p){return p.second.Enabled;})>512)++invalid;
    if(invalid){g_Status="不正な配置データのため読込を中止しました";return false;}
    g_Loaded=std::move(loaded);g_NextId=(std::max)(next,g_NextId);
    g_Entries.erase(std::remove_if(g_Entries.begin(),g_Entries.end(),[](const Entry&e){return e.Added;}),g_Entries.end());
    for(auto& e:g_Entries){e.Current=e.Initial;e.Enabled=e.InitiallyEnabled;e.InstanceId=e.Id;e.LightIntensity=e.LightRange=e.LightFlicker=-1;
        if(auto i=g_Loaded.find(e.Id);i!=g_Loaded.end()){auto initial=e.Initial;auto defaults=e; e=i->second;e.Initial=initial;
            e.InitiallyEnabled=defaults.InitiallyEnabled;
            if(e.Category.empty()){e.Category=defaults.Category;e.Resource=defaults.Resource;e.JapaneseName=defaults.JapaneseName;e.LocalHalfExtent=defaults.LocalHalfExtent;}}
        e.Dirty=false;
    }
    for(const auto& p:g_Loaded)if(p.second.Added)g_Entries.push_back(p.second);
    // Avoid reuse even if a hand-edited save omitted its sequence header.
    for(const auto& e:g_Entries)if(e.InstanceId.rfind("instance.",0)==0){std::istringstream n(e.InstanceId.substr(9));unsigned long long value=0;if(n>>value)g_NextId=(std::max)(g_NextId,value+1);}
    // Include saved additions above slot 10 on startup as well as manual reload.
    PointLighting::Count=PointLighting::DefaultCount;
    for(int i=0;i<PointLighting::MaxLights;++i){
        char id[32]{};sprintf_s(id,"stage.torch.%02d",i+1);
        if(auto saved=g_Loaded.find(id);saved!=g_Loaded.end() && saved->second.Enabled)
            PointLighting::Count=(std::max)(PointLighting::Count,i+1);
    }
    g_TorchEntryIndices.fill(-1);g_Selected=-1;++g_Revision;g_Status="配置・削除状態・ライト設定を読み込みました";return true;
}
#ifndef STAGE_EDITOR_HEADLESS
void StageObjectEditor::DrawImGui(Camera* camera)
{
	static const char* categories[] = { "すべて", "床", "壁", "天井", "柱", "階段", "松明", "その他" };
	    ImGui::TextUnformatted("配置を追加・削除し、座標と松明ライトをリアルタイム編集します。");
    int total=0;for(int c=1;c<IM_ARRAYSIZE(categories);++c){int n=0;for(const auto& e:g_Entries)if(e.Enabled && e.Category==categories[c])++n;total+=n;ImGui::Text("%s: %d",categories[c],n);ImGui::SameLine();}ImGui::Text("合計: %d",total);
    static int addType=1;ImGui::SetNextItemWidth(150);ImGui::Combo("追加する種類",&addType,categories+1,IM_ARRAYSIZE(categories)-2);
    ImGui::SameLine();if(ImGui::Button("オブジェクトを追加")){
        Player* player=Game::GetInstance()?Game::GetInstance()->GetFirstObject<Player>():nullptr;
        if(player && camera){Vector3 pos=player->GetPosition()+camera->GetForwardXZ()*6.f;
            if(std::string(categories[addType+1])=="松明")pos.y+=3.35f+GameTuning::Torch().TorchHeightOffset;
            else if(std::string(categories[addType+1])=="天井")pos.y+=8.f;
            else if(std::string(categories[addType+1])!="床")pos.y+=2.f;
            Add(categories[addType+1],pos);
        }else g_Status="ステージ内で追加してください";
    }
    ImGui::TextDisabled("プレイヤーから視線方向へ6先に追加し、自動選択します。松明は配置後に壁へ合わせてください。");
    const int torchCount=static_cast<int>(std::count_if(g_Entries.begin(),g_Entries.end(),[](const Entry& e){return e.Category=="松明" && e.Enabled;}));
    ImGui::Text("松明の配置数: %d / %d",torchCount,PointLighting::MaxLights);
    if(!g_Status.empty()) ImGui::TextWrapped("%s",g_Status.c_str());
    ImGui::Separator();
	ImGui::SetNextItemWidth(230.0f); ImGui::InputTextWithHint("##ObjectSearch", "名前 / ID / リソース検索", g_Search, sizeof(g_Search));
	ImGui::SameLine(); ImGui::SetNextItemWidth(120.0f); ImGui::Combo("カテゴリ", &g_Category, categories, IM_ARRAYSIZE(categories));
	ImGui::BeginChild("ObjectList", ImVec2(285.0f, 410.0f), true);
	for (int i = 0; i < static_cast<int>(g_Entries.size()); ++i) {
		const EditorEntry& e = g_Entries[i]; if (!Matches(e)) continue;
		const std::string label = std::string(e.Dirty ? "* " : "  ") + e.JapaneseName + "##" + e.Id;
		if (ImGui::Selectable(label.c_str(), g_Selected == i)) g_Selected = i;
	}
	ImGui::EndChild(); ImGui::SameLine();
	ImGui::BeginGroup();
	if (g_Selected >= 0 && g_Selected < static_cast<int>(g_Entries.size())) {
		ImGui::PushItemWidth((std::max)(180.0f, ImGui::GetContentRegionAvail().x - 170.0f));
		EditorEntry& e = g_Entries[g_Selected]; ImGui::Text("%s%s", e.Dirty ? "* " : "", e.JapaneseName.c_str());
		ImGui::TextDisabled("ID: %s", e.InstanceId.c_str()); ImGui::TextDisabled("リソース: %s", e.Resource.c_str()); ImGui::Separator();
		float position[3] = {e.Current.Position.x,e.Current.Position.y,e.Current.Position.z};
		float rotation[3] = {XMConvertToDegrees(e.Current.Rotation.x),XMConvertToDegrees(e.Current.Rotation.y),XMConvertToDegrees(e.Current.Rotation.z)};
		float scale[3] = {e.Current.Scale.x,e.Current.Scale.y,e.Current.Scale.z};
		bool changed = ImGui::DragFloat3("座標", position, 0.05f, -500.0f, 500.0f, "%.2f");
		changed |= ImGui::DragFloat3("回転（度）", rotation, 0.5f, -360.0f, 360.0f, "%.1f");
		changed |= ImGui::DragFloat3("大きさ", scale, 0.01f, 0.01f, 20.0f, "%.2f");
		if (changed) {
			e.Current.Position = Vector3(position); e.Current.Rotation = Vector3(XMConvertToRadians(rotation[0]),XMConvertToRadians(rotation[1]),XMConvertToRadians(rotation[2]));
			e.Current.Scale = Vector3((std::max)(scale[0],0.01f),(std::max)(scale[1],0.01f),(std::max)(scale[2],0.01f)); e.Dirty = true; ++g_Revision;
		}
		        if(e.Category=="松明"){
            ImGui::SeparatorText("松明ライト");
            auto lightControl=[&](const char* label,const char* inheritLabel,float& value,float common,float maximum){
                bool inherit=value<0; if(ImGui::Checkbox(inheritLabel,&inherit)){value=inherit?-1.f:common;e.Dirty=true;}
                float shown=inherit?common:value;ImGui::BeginDisabled(inherit);
                if(ImGui::DragFloat(label,&shown,.02f,0.f,maximum,"%.2f")){value=shown;e.Dirty=true;}ImGui::EndDisabled();
            };
            lightControl("光の強さ","光量に共通値を使う",e.LightIntensity,GameTuning::Torch().LightIntensity,10.f);
            lightControl("光の届く距離","範囲に共通値を使う",e.LightRange,GameTuning::Torch().LightRadius,25.f);
            lightControl("揺らぎの強さ","揺らぎに共通値を使う",e.LightFlicker,GameTuning::Torch().FlickerStrength,.15f);
            ImGui::TextDisabled("個別値が共通値を置き換えます。倍率ではありません。");
        }
        static std::string deleteId,deleteName;
        if(ImGui::Button("選択中のオブジェクトを削除")){deleteId=e.InstanceId;deleteName=e.JapaneseName;ImGui::OpenPopup("配置を削除しますか？");}
        if(ImGui::BeginPopupModal("配置を削除しますか？",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
            ImGui::Text("「%s」を削除しますか？",deleteName.c_str());
            if(ImGui::Button("削除")){Remove(deleteId);ImGui::CloseCurrentPopup();}ImGui::SameLine();
            if(ImGui::Button("キャンセル"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
        }
        if (ImGui::Button("この項目を初期値へ戻す")) { e.Current = e.Initial; e.Dirty = true; ++g_Revision; }
		ImGui::Checkbox("選択軸・境界箱を表示", &g_ShowGuide); DrawSelectionGuide(e, camera); ImGui::PopItemWidth();
	} else ImGui::TextDisabled("左の一覧から編集対象を選択してください。");
	ImGui::EndGroup(); ImGui::Separator();
	if (ImGui::Button("全項目を保存")) Save(); ImGui::SameLine();
	if (ImGui::Button("保存データを再読込")) Load(); ImGui::SameLine();
	    if (ImGui::Button("ステージ配置を初期状態に戻す"))ImGui::OpenPopup("初期配置の確認");
    if(ImGui::BeginPopupModal("初期配置の確認",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::TextUnformatted("追加・削除・座標・個別ライトを初期状態へ戻します。");
        if(ImGui::Button("初期状態へ戻す")){ResetLayout();ImGui::CloseCurrentPopup();}ImGui::SameLine();
        if(ImGui::Button("キャンセル"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }
    ImGui::TextWrapped("配置の保存先: %s",GetSaveFilePath().c_str());
    ImGui::TextWrapped("%s",GetLastFileMessage());
}
#endif
