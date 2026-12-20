#include "PbrTuning.h"
#include "GameTuning.h"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace PbrTuning
{
    namespace
    {
        using M = MaterialValues;
        using S = SceneValues;
        using P = Page;
        using C = Control;

        constexpr Field<M> MaterialEdits[] = {
            {"BaseColor", "基本色 (BaseColor)", "元の色に掛ける色。固定値を選ぶと、この色でマップを置き換えます。", P::Basic, C::Color, &M::BaseColor, 0, 0, 1},
            {"Roughness", "表面の粗さ (Roughness)", "小さいほど反射が鋭く、大きいほど広がります。マップ使用時は倍率です。", P::Basic, C::Number, &M::Shape, 0, 0, 1},
            {"Metallic", "金属度 (Metallic)", "0は非金属、1は金属。マップ使用時は倍率です。", P::Basic, C::Number, &M::Shape, 1, 0, 1},
            {"Reflectance", "非金属の反射率 (Reflectance)", "0.5で正面反射率は約4%。屈折が有効な場合はIORで決まります。", P::Basic, C::Number, &M::Shape, 2, 0, 1},
            {"NormalStrength", "凹凸の強さ (Normal Strength)", "0で平坦、1でノーマルマップ本来の強さになります。", P::Basic, C::Number, &M::Shape, 3, 0, 3, Map::Normal},
            {"AO", "環境遮蔽の値 (Ambient Occlusion)", "1は遮蔽なし。小さいほど間接光を暗くします。", P::Basic, C::Number, &M::Occlusion, 0, 0, 1},
            {"AOMapStrength", "AOマップの強さ (AO Map Strength)", "0でマップを無効化、1で元の遮蔽を使います。", P::Basic, C::Number, &M::Occlusion, 1, 0, 1, Map::AO},
            {"EmissiveColor", "発光色 (Emissive Color)", "材質そのものが発光する色。周囲を照らすには光源を使います。", P::Basic, C::Color, &M::Emissive, 0, 0, 1},
            {"EmissiveIntensity", "発光強度 (Emissive Intensity)", "1を超えるほど強く発光し、Bloomのしきい値を超えやすくなります。", P::Basic, C::Number, &M::Emissive, 3, 0, 30},
            {"Opacity", "透明度 (Opacity)", "半透明で0は透明、1は不透明。切り抜きでは判定用のアルファに掛かります。", P::Basic, C::Number, &M::Occlusion, 3, 0, 1},
            {"AlphaMode", "描画モード (Alpha Mode)", "不透明、切り抜き、半透明から選びます。", P::Basic, C::Alpha, &M::Modes, 1, 0, 2},
            {"AlphaCutoff", "切り抜きの境界 (Alpha Cutoff)", "切り抜きでは、これより低いアルファの画素を描きません。", P::Basic, C::Number, &M::Modes, 2, 0, 1},
            {"BaseMap", "基本色マップ (BaseColor Map)", "マップ×係数、またはマップを外して固定色を使います。", P::Basic, C::MapBlend, &M::Maps, 0, 0, 1, Map::BaseColor},
            {"NormalMap", "法線マップ (Normal Map)", "表面の細かな向きをテクスチャから復元します。", P::Basic, C::MapToggle, &M::Maps, 1, 0, 1, Map::Normal},
            {"RoughnessMap", "粗さマップ (Roughness Map)", "マップ×係数、または指定した粗さの固定値を使います。", P::Basic, C::MapBlend, &M::Maps, 2, 0, 1, Map::Roughness},
            {"MetallicMap", "金属度マップ (Metallic Map)", "マップ×係数、または指定した金属度の固定値を使います。", P::Basic, C::MapBlend, &M::Maps, 3, 0, 1, Map::Metallic},
            {"AOMap", "遮蔽マップ (AO Map)", "マップの遮蔽をAO値に掛けます。", P::Basic, C::MapToggle, &M::OtherMaps, 0, 0, 1, Map::AO},
            {"EmissiveMap", "発光マップ (Emissive Map)", "マップ×発光色、または指定した発光色を使います。", P::Basic, C::MapBlend, &M::OtherMaps, 1, 0, 1, Map::Emissive},
            {"BentNormal", "間接光用法線マップ (Bent Normal)", "遮蔽を考慮した法線で環境マップを参照します。", P::Basic, C::MapToggle, &M::OtherMaps, 3, 0, 1, Map::BentNormal},
            {"PostLightingColor", "照明後の色 (Post Lighting Color)", "すべての照明計算後に混ぜる色です。", P::Basic, C::Color, &M::PostLighting, 0, 0, 1},
            {"PostLightingFactor", "照明後の色の割合 (Post Lighting Factor)", "0で照明結果を維持し、1で指定色のみになります。", P::Basic, C::Number, &M::PostLighting, 3, 0, 1},
            {"RimMultiplier", "輪郭光の材質倍率 (Rim Material)", "布や肌を弱め、鎧や剣の縁を残します。0でこの材質だけ無効にします。", P::Basic, C::Number, &M::Rim, 0, 0, 2},
            {"ShadowStrength", "影の受け方 (Shadow Strength)", "0で影を受けず、1で既存の影をそのまま受けます。", P::Basic, C::Number, &M::Occlusion, 2, 0, 1},
            {"ClearCoat", "透明な上塗り (Clear Coat)", "塗装やニスのように、表面に別の反射層を加えます。", P::Coating, C::Number, &M::Coat, 0, 0, 1},
            {"ClearCoatRoughness", "上塗りの粗さ (Clear Coat Roughness)", "上塗り層だけの反射の広がりを変えます。", P::Coating, C::Number, &M::Coat, 1, 0, 1},
            {"ClearCoatNormal", "上塗り法線マップ (Clear Coat Normal)", "独立した法線マップがある材質で上塗りの凹凸を使います。", P::Coating, C::MapToggle, &M::OtherMaps, 2, 0, 1, Map::CoatNormal},
            {"ClearCoatNormalStrength", "上塗りの凹凸 (Clear Coat Normal Strength)", "0で上塗り面が平坦になります。", P::Coating, C::Number, &M::Coat, 2, 0, 3, Map::CoatNormal},
            {"Anisotropy", "異方性 (Anisotropy)", "0は均一な反射。正負で反射が伸びる軸が変わります。", P::Coating, C::Number, &M::Coat, 3, -.95f, .95f},
            {"AnisotropyDirection", "異方性の方向 (Anisotropy Direction) [度]", "UVの接線を基準に反射の伸びる方向を回転します。", P::Coating, C::Number, &M::Lobes, 0, -180, 180},
            {"SheenColor", "繊維反射の色 (Sheen Color)", "織物を斜めから見たときの反射に色を付けます。", P::Coating, C::Color, &M::Sheen, 0, 0, 1},
            {"SheenRoughness", "繊維反射の粗さ (Sheen Roughness)", "繊維反射の広がりを変えます。", P::Coating, C::Number, &M::Sheen, 3, .07f, 1},
            {"SpecularFactor", "鏡面反射の倍率 (Specular Factor)", "非金属の鏡面反射の強さを変えます。", P::Coating, C::Number, &M::SpecTint, 3, 0, 2},
            {"SpecularColorFactor", "鏡面反射の色 (Specular Color Factor)", "非金属の鏡面反射に色を掛けます。", P::Coating, C::Color, &M::SpecTint, 0, 0, 1},
            {"SpecularMap", "鏡面反射マップ (Specular Map)", "マップの値で非金属の鏡面反射を変化させます。", P::Coating, C::MapToggle, &M::BaseColor, 3, 0, 1, Map::Specular},
            {"SecondRoughness", "第2反射の粗さ (Second Roughness)", "鏡面反射の中に、別の広がりを持つ反射を加えます。", P::Coating, C::Number, &M::Lobes, 1, 0, 1},
            {"SecondRoughnessWeight", "第2反射の割合 (Second Roughness Weight)", "主反射から第2反射へ配分する割合です。", P::Coating, C::Number, &M::Lobes, 2, 0, 1},
            {"Retroreflection", "再帰反射 (Retroreflection)", "光源に近い方向から見たときに戻ってくる光を強めます。", P::Coating, C::Number, &M::Lobes, 3, 0, 1},
            {"Iridescence", "薄膜干渉 (Iridescence)", "見る角度で鏡面反射の色が変化します。", P::Coating, C::Number, &M::Film, 0, 0, 1},
            {"IridescenceIor", "薄膜の屈折率 (Iridescence IOR)", "干渉色を決める薄膜の屈折率です。", P::Coating, C::Number, &M::Film, 1, 1, 2.5f},
            {"IridescenceThickness", "薄膜の厚さ (Iridescence Thickness) [nm]", "薄膜の厚さをナノメートルで調整します。", P::Coating, C::Number, &M::Film, 2, 0, 1600},
            {"Model", "材質モデル (Material Model)", "標準、布、表面下散乱、照明なしから選びます。", P::Transmission, C::Model, &M::Modes, 0, 0, 3},
            {"Transmission", "透過 (Transmission)", "背景を屈折させて見せる割合です。標準材質で半透明を選びます。", P::Transmission, C::Number, &M::Transmission, 0, 0, 1},
            {"IOR", "屈折率 (IOR)", "1は空気と同等。屈折の強さと界面反射を同時に変えます。", P::Transmission, C::Number, &M::Transmission, 1, 1, 2.8f},
            {"Thickness", "屈折の厚さ (Thickness) [シーン単位]", "材質内を光が通る距離。背景のずれと吸収を強めます。", P::Transmission, C::Number, &M::Transmission, 2, 0, 5},
            {"MicroThickness", "薄い面の厚さ (Micro Thickness) [シーン単位]", "主に薄い材質の吸収距離を加えます。", P::Transmission, C::Number, &M::Transmission, 3, 0, .5f},
            {"Absorption", "吸収係数 (Absorption) [1/シーン単位]", "大きくした色成分ほど吸収され、透過光に残りにくくなります。", P::Transmission, C::Vector, &M::Absorption, 0, 0, 5},
            {"Dispersion", "色分散 (Dispersion)", "屈折した背景を色ごとに少しずらします。", P::Transmission, C::Number, &M::Absorption, 3, 0, 1},
            {"DiffuseTransmission", "拡散透過 (Diffuse Transmission)", "裏側からの光が拡散して表側を明るくします。", P::Transmission, C::Number, &M::DiffuseTransmission, 3, 0, 1},
            {"DiffuseTransmissionColor", "拡散透過色 (Diffuse Transmission Color)", "裏側から透ける光に色を付けます。", P::Transmission, C::Color, &M::DiffuseTransmission, 0, 0, 1},
            {"SubsurfaceColor", "表面下散乱の色 (Subsurface Color)", "表面下散乱モデルで、内部を回って透ける光に色を付けます。", P::Transmission, C::Color, &M::Subsurface, 0, 0, 1},
            {"SubsurfacePower", "表面下散乱の広がり (Subsurface Power)", "大きいほど強い逆光の方向に散乱が集中します。", P::Transmission, C::Number, &M::Subsurface, 3, .15f, 12},
            {"SubsurfaceThickness", "散乱の厚さ (Subsurface Thickness) [0–1]", "0は薄く散乱が見えやすく、1は厚く透けにくくなります。", P::Transmission, C::Number, &M::Modes, 3, 0, 1},
        };
        static_assert(std::size(MaterialEdits) <= 64);

        constexpr Field<S> SceneEdits[] = {
            {"Enabled", "拡張PBRを使用 (PBR Tuning)", "オフにすると保存値を保持したまま、従来の描画に戻ります。", P::Lights, C::Toggle, &S::Options, 0, 0, 1},
            {"StageExtended", "ステージの拡張材質を使う", "オフで壁・床・天井を従来の材質描画へ戻します。松明の炎と光源は残り、人物・剣のPBRは維持します。", P::Lights, C::Toggle, &S::Lighting, 3, 0, 1},
            {"OverrideLighting", "既存ライトを上書き (Scene Lighting Override)", "平行光、アンビエント、松明と影の倍率を、このタブの値で上書きします。", P::Lights, C::Toggle, &S::Lighting, 0, 0, 1},
            {"Direction", "平行光の向き (Directional Direction)", "光が進むワールド方向です。入力後、長さを1にそろえます。", P::Lights, C::Vector, &S::Direction, 0, -1, 1},
            {"DirectionalColor", "平行光の色 (Directional Color)", "ステージを広く照らす主光源の色です。", P::Lights, C::Color, &S::DirectionalColor, 0, 0, 1},
            {"DirectionalIntensity", "平行光の強さ (Directional Intensity) [相対値]", "平行光だけの明るさを変えます。", P::Lights, C::Number, &S::DirectionalColor, 3, 0, 5},
            {"AmbientColor", "一様な環境加算の色 (Ambient Color)", "反射環境マップとは別に、全方向へ加える一様な色です。", P::Lights, C::Color, &S::Ambient, 0, 0, 1},
            {"AmbientIntensity", "一様な環境加算の強さ (Ambient Intensity) [相対値]", "影側を含む全体を均等に明るくします。", P::Lights, C::Number, &S::Ambient, 3, 0, 3},
            {"TorchMultiplier", "既存の松明の光 (Torch Intensity) [倍率]", "既存の松明の点光源をまとめて調整します。炎の発光は独立しています。", P::Lights, C::Number, &S::Lighting, 1, 0, 3},
            {"Shadow", "既存シャドウの強さ (Scene Shadow Strength) [倍率]", "平行光と松明の既存の影を薄くします。", P::Lights, C::Number, &S::Lighting, 2, 0, 1},
            {"PointPosition", "調整用点光源の位置 (Point Position) [シーン単位]", "X・Y・Zで調整用点光源を移動します。このライトの影は生成しません。", P::Lights, C::Vector, &S::PointPositionRange, 0, -350, 350},
            {"PointRange", "点光源の範囲 (Point Range) [シーン単位]", "この距離で光がなめらかに消えます。", P::Lights, C::Number, &S::PointPositionRange, 3, .1f, 80},
            {"PointColor", "点光源の色 (Point Color)", "松明と独立した調整用点光源の色です。", P::Lights, C::Color, &S::PointColor, 0, 0, 1},
            {"PointIntensity", "点光源の強さ (Point Intensity) [相対値]", "0にすると調整用点光源を消します。", P::Lights, C::Number, &S::PointColor, 3, 0, 20},
            {"SpotPosition", "スポットの位置 (Spot Position) [シーン単位]", "X・Y・Zで円錐形のライトを移動します。このライトの影は生成しません。", P::Lights, C::Vector, &S::SpotPositionRange, 0, -350, 350},
            {"SpotRange", "スポットの範囲 (Spot Range) [シーン単位]", "スポットが届く最大距離です。", P::Lights, C::Number, &S::SpotPositionRange, 3, .1f, 80},
            {"SpotDirection", "スポットの向き (Spot Direction)", "円錐の中心が向くワールド方向です。", P::Lights, C::Vector, &S::SpotDirection, 0, -1, 1},
            {"SpotAngle", "スポットの外側角 (Spot Outer Angle) [度・半角]", "中心軸から円錐の縁までの角度です。縁に向けて光がなめらかに弱まります。", P::Lights, C::Number, &S::SpotDirection, 3, 1, 89},
            {"SpotColor", "スポットの色 (Spot Color)", "スポットが照らしている範囲に色を付けます。", P::Lights, C::Color, &S::SpotColor, 0, 0, 1},
            {"SpotIntensity", "スポットの強さ (Spot Intensity) [相対値]", "0にするとスポットを消します。", P::Lights, C::Number, &S::SpotColor, 3, 0, 20},
            {"Environment", "反射環境マップ (IBL Environment)", "拡散用と粗さ別反射用のHDRキューブマップを切り替えます。", P::Lights, C::Environment, &S::Environment, 0, 0, 2},
            {"IblIntensity", "環境マップ照明の強さ (IBL Intensity) [相対値]", "環境マップからの拡散光と反射を強めます。", P::Lights, C::Number, &S::Environment, 1, 0, 4},
            {"IblRotation", "環境マップの回転 (IBL Rotation) [度]", "水平に回転して主な反射が出る方向を変えます。", P::Lights, C::Number, &S::Environment, 2, -180, 180},
            {"IblDiffuse", "拡散IBLの倍率", "暗い側の鎧や布へ環境光を回します。", P::Lights, C::Number, &S::EnvironmentMix, 0, 0, 2},
            {"IblSpecular", "鏡面IBLの倍率", "剣や鎧の面の向きが分かる反射を調整します。", P::Lights, C::Number, &S::EnvironmentMix, 1, 0, 2},
            {"IblAmbientRetention", "従来Ambientの残量", "IBLと従来Ambientの二重加算を抑えます。1で従来量を維持します。", P::Lights, C::Number, &S::EnvironmentMix, 2, 0, 1},
            {"RimEnabled", "キャラクターの輪郭光 (Rim)", "プレイヤー・敵・剣だけに弱い輪郭光を加えます。壁や床には適用しません。", P::Lights, C::Toggle, &S::RimControl, 0, 0, 1},
            {"RimWidth", "輪郭光の幅 (Rim Width)", "小さい値ほど外形の細い帯に限定します。", P::Lights, C::Number, &S::RimControl, 1, .02f, .6f},
            {"RimPlayerWidthScale", "プレイヤー輪郭幅の倍率", "共通の幅に掛けます。鎧の外形が太く光りすぎるときに下げます。", P::Lights, C::Number, &S::RimWidthScale, 0, .25f, 2},
            {"RimEnemyWidthScale", "敵の輪郭幅の倍率", "暗い壁の前で肩と腕を読める幅へ調整します。", P::Lights, C::Number, &S::RimWidthScale, 1, .25f, 2},
            {"RimSwordWidthScale", "剣の輪郭幅の倍率", "剣先が太い発光帯にならないよう個別に調整します。", P::Lights, C::Number, &S::RimWidthScale, 2, .25f, 2},
            {"RimCloth", "布の輪郭光倍率 (Cloth Rim)", "布材質の輪郭光を鎧より弱くします。材質ごとの倍率も重ねて使えます。", P::Lights, C::Number, &S::RimControl, 2, 0, 1},
            {"RimCeiling", "輪郭光の明るさ上限 (Rim Ceiling)", "明るい松明や命中の光に輪郭光を重ねて白飛びさせないための上限です。", P::Lights, C::Number, &S::RimControl, 3, .2f, 1},
            {"RimPlayerColor", "プレイヤーの輪郭色 (Player Rim Color)", "背景との境を読むための色です。白い補助光とは別に、外形だけを補います。", P::Lights, C::Color, &S::RimPlayer, 0, 0, 1},
            {"RimPlayerStrength", "プレイヤーの輪郭光強度 (Player Rim)", "プレイヤーの鎧の縁だけの明るさを調整します。", P::Lights, C::Number, &S::RimPlayer, 3, 0, 1},
            {"RimEnemyColor", "敵の輪郭色 (Enemy Rim Color)", "暗い壁の前で肩・腕の外形を読み取る色です。", P::Lights, C::Color, &S::RimEnemy, 0, 0, 1},
            {"RimEnemyStrength", "敵の輪郭光強度 (Enemy Rim)", "ロックオンに関係なく敵の外形を補います。", P::Lights, C::Number, &S::RimEnemy, 3, 0, 1},
            {"RimSwordColor", "剣の輪郭色 (Sword Rim Color)", "剣先と刃の向きを読むための色です。", P::Lights, C::Color, &S::RimSword, 0, 0, 1},
            {"RimSwordStrength", "剣の輪郭光強度 (Sword Rim)", "剣の縁の明るさを調整します。広い発光帯にならないよう幅も確認してください。", P::Lights, C::Number, &S::RimSword, 3, 0, 1},
            {"RimPlayerEnabled", "プレイヤーの輪郭光 (Player Rim)", "プレイヤーの輪郭だけを個別に切り替えます。", P::Lights, C::Toggle, &S::RimRoles, 0, 0, 1},
            {"RimEnemyEnabled", "敵の輪郭光 (Enemy Rim)", "ロックオンしていない敵も含めて個別に切り替えます。", P::Lights, C::Toggle, &S::RimRoles, 1, 0, 1},
            {"RimSwordEnabled", "剣の輪郭光 (Sword Rim)", "プレイヤーと敵の剣へ個別に適用します。", P::Lights, C::Toggle, &S::RimRoles, 2, 0, 1},
            {"EnemyFillColor", "敵の暗部補助色 (Enemy Fill Color)", "近距離の敵の肩・腕・胴体へ薄く残す色です。", P::Lights, C::Color, &S::EnemyFill, 0, 0, 1},
            {"EnemyFillStrength", "敵の暗部補助強度 (Enemy Fill)", "ロックオンに関係なく敵の暗い面を補います。0で無効です。", P::Lights, C::Number, &S::EnemyFill, 3, 0, .4f},
            {"EnemyFillRange", "敵の暗部補助範囲 (Enemy Fill Range) [シーン単位]", "近距離の敵だけを補助し、遠景を明るくしません。", P::Lights, C::Number, &S::EnemyFillControl, 0, 1, 40},
            {"EnemyFillCeiling", "敵の暗部補助の上限 (Enemy Fill Ceiling)", "松明で明るい場所では補助を抑えます。", P::Lights, C::Number, &S::EnemyFillControl, 1, .2f, 1},
            {"Grading", "露出と色調を使用 (Color Grading)", "露出・トーンマッピング・彩度・コントラスト・白色点を有効にします。", P::Post, C::Toggle, &S::Options, 3, 0, 1},
            {"Exposure", "露出 (Exposure) [EV]", "+1 EVで線形の明るさが2倍になります。", P::Post, C::Number, &S::Grade, 0, -6, 6},
            {"ToneMap", "トーンマッピング (Tone Mapping)", "明るい場所をどのように画面の表示範囲へ収めるかを選びます。", P::Post, C::ToneMap, &S::Grade, 1, 0, 2},
            {"Contrast", "コントラスト (Contrast) [倍率]", "中間の明るさを基準に明暗差を変えます。", P::Post, C::Number, &S::Grade, 2, .2f, 2},
            {"Saturation", "彩度 (Saturation) [倍率]", "0は白黒、1は元の彩度です。", P::Post, C::Number, &S::Grade, 3, 0, 2},
            {"WhiteBalance", "ホワイトバランス (White Balance) [相対値]", "正で暖色、負で寒色に寄せます。", P::Post, C::Number, &S::WhiteBalanceBloom, 0, -1, 1},
            {"Tint", "色かぶり補正 (Tint) [相対値]", "正で緑、負でマゼンタに寄せます。", P::Post, C::Number, &S::WhiteBalanceBloom, 1, -1, 1},
            {"Bloom", "光のにじみ (Bloom)", "高輝度の部分を周囲ににじませます。表面の発光は独立して調整できます。", P::Post, C::Bloom, &S::WhiteBalanceBloom, 2, 0, 2},
            {"BloomIntensity", "にじみの強さ (Bloom Intensity)", "このタブでBloomを有効にしたときのにじみの強さです。", P::Post, C::Number, &S::WhiteBalanceBloom, 3, 0, 3},
            {"SSR", "画面空間の反射 (SSR)", "不透明材質の法線と深度から、画面内に映っているものを反射させます。", P::Post, C::Toggle, &S::Reflections, 0, 0, 1},
            {"SSRStrength", "画面空間反射の強さ (SSR Strength)", "粗さと反射率に応じた反射の見え方を調整します。", P::Post, C::Number, &S::Reflections, 1, 0, 2},
            {"SSRRange", "画面空間反射の距離 (SSR Range) [シーン単位]", "反射レイをこの距離まで追跡します。", P::Post, C::Number, &S::Reflections, 2, .5f, 60},
            {"SSRThickness", "反射のヒット許容幅 (SSR Depth Thickness) [シーン単位]", "反射レイと深度が交差したかを判定する許容幅です。", P::Post, C::Number, &S::Reflections, 3, .05f, 4},
            {"Fog", "距離に応じた霧 (Fog)", "カメラから遠いところを霧色に近づけます。", P::Post, C::Toggle, &S::Fog, 0, 0, 1},
            {"FogDensity", "霧の濃さ (Fog Density) [1/シーン単位]", "距離に対して霧が濃くなる速さです。", P::Post, C::Number, &S::Fog, 1, 0, 1},
            {"FogStart", "霧が始まる距離 (Fog Start) [シーン単位]", "カメラからこの距離より先に霧が出ます。", P::Post, C::Number, &S::Fog, 2, 0, 140},
            {"FogColor", "霧の色 (Fog Color)", "遠くのものを覆う色です。", P::Post, C::Color, &S::FogColor, 0, 0, 1},
        };

        using Overrides=EditorMaterialOverride;
        std::map<std::string, Overrides> g_Overrides;
        std::map<std::string, DrawnMaterial> g_Drawn;
        SceneValues g_MainScene = SceneDefaults(), g_TitleScene = SceneDefaults(true);
        bool g_TitleContext=false;
        std::string g_FileMessage;
        std::string_view g_Object;
        ModelPbrTarget g_Target = ModelPbrTarget::Count;
        uint64_t g_Frame = 0;
        bool g_World = false;
        bool g_AlphaOverrides = false;
        int g_MainDiagnostic=0, g_TitleDiagnostic=0;
        bool g_MainFixedComparison=false, g_TitleFixedComparison=false;

        template<class T>
        bool IsVector(const Field<T>& field) { return field.Widget == C::Color || field.Widget == C::Vector; }

        template<class T>
        void CopyField(T& dest, const T& source, const Field<T>& field)
        {
            auto* dst = &(dest.*field.Row).x + field.Component;
            const auto* src = &(source.*field.Row).x + field.Component;
            for (int i = 0; i < (IsVector(field) ? 3 : 1); ++i)
                dst[i] = std::clamp(src[i], field.Min, field.Max);
        }

        template<class T>
        bool ReadField(std::istream& input, T& values, const Field<T>& field)
        {
            Vector4 staged{};
            float* p = &staged.x;
            for (int i = 0; i < (IsVector(field) ? 3 : 1); ++i)
                if (!(input >> p[i]) || !std::isfinite(p[i])) return false;
            input >> std::ws;
            if (!input.eof() && input.peek() != '#') return false;
            float* destination = &(values.*field.Row).x + field.Component;
            for (int i = 0; i < (IsVector(field) ? 3 : 1); ++i)
                destination[i] = std::clamp(p[i], field.Min, field.Max);
            return true;
        }

        template<class T>
        void WriteField(std::ostream& out, const T& values, const Field<T>& field)
        {
            const auto* p = &(values.*field.Row).x + field.Component;
            for (int i = 0; i < (IsVector(field) ? 3 : 1); ++i) out << ' ' << p[i];
            out << '\n';
        }

        bool Apply(MaterialValues& values, const std::string& key)
        {
            const auto found = g_Overrides.find(key);
            if (found == g_Overrides.end()) return false;
            for (size_t i = 0; i < std::size(MaterialEdits); ++i)
                if (found->second.Fields & (UINT64_C(1) << i))
                    CopyField(values, found->second.Values, MaterialEdits[i]);
            return found->second.Fields != 0;
        }

        std::string_view RoleKey()
        {
            switch (g_Target)
            {
            case ModelPbrTarget::PlayerArmor: return "player";
            case ModelPbrTarget::EnemyArmor: return "enemy";
            case ModelPbrTarget::Sword: return "sword";
            default: return "stage";
            }
        }

        const char* RoleLabel()
        {
            switch (g_Target)
            {
            case ModelPbrTarget::PlayerArmor: return "プレイヤー";
            case ModelPbrTarget::EnemyArmor: return "敵";
            case ModelPbrTarget::Sword: return "剣";
            default: return "ステージ";
            }
        }
    }

    MaterialValues MaterialDefaults()
    {
        MaterialValues v{};
        v.BaseColor = {1, 1, 1, 0};
        v.Shape = {.55f, 0, .5f, 1};
        v.Occlusion = {1, 1, 1, 1};
        v.Emissive = {1, 1, 1, 0};
        v.Coat = {0, .2f, 1, 0};
        v.SpecTint = {1, 1, 1, 1};
        v.Sheen.w = .5f;
        v.Lobes.y = .65f;
        v.Film = {0, 1.3f, 300, 0};
        v.Transmission = {0, 1.5f, .3f, 0};
        v.DiffuseTransmission = {1, 1, 1, 0};
        v.Subsurface = {1, .35f, .25f, 3};
        v.Modes = {0, 0, .5f, .5f};
        v.PostLighting = {1, 1, 1, 0};
        v.Rim.x = 1;
        return v;
    }

    SceneValues SceneDefaults(bool title)
    {
        SceneValues v{};
        v.Options.x = 1;
        v.Direction = {-.35f, -1, .3f, 0};
        v.DirectionalColor = {1, .92f, .8f, 1};
        v.Ambient = {.45f, .50f, .63f, .65f};
        v.PointPositionRange = {0, 4, 0, 15};
        v.PointColor = {1, .65f, .35f, 0};
        v.SpotPositionRange = {0, 5, 0, 20};
        v.SpotDirection = {0, -.8f, .6f, 35};
        v.SpotColor = {.65f, .82f, 1, 0};
        v.Lighting = {0, 1, 1, title ? 1.f : 0.f};
        v.Grade = {0, 0, 1, 1};
        v.WhiteBalanceBloom.w = .35f;
        v.Reflections = {0, .75f, 14, .65f};
        v.Fog = {0, .035f, 12, 0};
        v.FogColor = {.27f, .32f, .42f, 0};
        v.Environment = {0, .55f, 0, 0};
        v.EnvironmentMix = {1, 1, 1, 0};
        v.RimControl = {0, .16f, .35f, .82f};
        v.RimWidthScale = {1, 1, 1, 0};
        v.RimPlayer = {.38f, .47f, .58f, .12f};
        v.RimEnemy = {.53f, .59f, .67f, .17f};
        v.RimSword = {.65f, .57f, .45f, .20f};
        v.RimRoles = {1, 1, 1, 0};
        v.EnemyFill = {.42f, .50f, .61f, 0};
        v.EnemyFillControl = {16, .72f, 0, 0};
        if(title){
            v.Lighting.x=1;
            v.Environment={1,.35f,0,0};v.EnvironmentMix={.8f,.7f,.65f,0};
            v.RimControl.x=1;
        }
        return v;
    }

    void MaterialSource::SetIdentity(std::string_view asset, std::string_view name, unsigned int index)
    {
        Asset = std::filesystem::path(asset).lexically_normal().generic_string();
        Name = name.empty() ? "Material " + std::to_string(index) : std::string(name);
        Key = Asset + '|' + std::to_string(index) + '|' + Name;
        Defaults = MaterialDefaults();
    }

    void MaterialSource::SetMap(Map map, std::string path)
    {
        Textures[static_cast<size_t>(map)] = std::move(path);
        if (!Textures[static_cast<size_t>(map)].empty())
            AvailableMaps |= 1u << static_cast<unsigned int>(map);
    }

    const MaterialSource& StageMaterial(Surface surface)
    {
        static const auto sources = []
        {
            std::array<MaterialSource, 3> values;
            constexpr const char* names[] = {"Wall", "Floor", "Ceiling"};
            for (size_t i = 0; i < values.size(); ++i)
            {
                const std::string name = names[i];
                const auto suffix = "assets/Generated/Environment/" + name + "/" + name + "_BaseColor.png";
                values[i].SetIdentity("FieldGround", name, static_cast<unsigned int>(i));
                values[i].SetMap(Map::BaseColor, suffix);
                values[i].SetMap(Map::Normal, "assets/Generated/Environment/"+name+"/"+name+"_Normal.png");
                values[i].Defaults.Maps.x = 1;
                values[i].Defaults.Maps.y = 1;
                values[i].Defaults.Shape.x = .85f;
            }
            return values;
        }();
        return sources[static_cast<size_t>(surface)];
    }

    SceneValues& Scene() { return Scene(g_TitleContext); }
    SceneValues& Scene(bool title) { return title?g_TitleScene:g_MainScene; }
    SceneScope::SceneScope(bool title):m_Previous(g_TitleContext){g_TitleContext=title;}
    SceneScope::~SceneScope(){g_TitleContext=m_Previous;}
    std::span<const Field<MaterialValues>> MaterialFields() { return MaterialEdits; }
    std::span<const Field<SceneValues>> SceneFields() { return SceneEdits; }
    const std::map<std::string, DrawnMaterial>& DrawnMaterials() { return g_Drawn; }
    EditorMaterials CaptureEditorMaterials(){return g_Overrides;}
    void RestoreEditorMaterials(const EditorMaterials& values){g_Overrides=values;}
    uint64_t Frame() { return g_Frame; }
    int& DiagnosticView() { return g_TitleContext?g_TitleDiagnostic:g_MainDiagnostic; }
    bool& FixedComparison() { return g_TitleContext?g_TitleFixedComparison:g_MainFixedComparison; }
    const char* FileMessage() { return g_FileMessage.c_str(); }

    float ShadowMultiplier()
    {
        return Scene().Options.x >= .5f && Scene().Lighting.x >= .5f ? Scene().Lighting.z : 1.0f;
    }

    ObjectScope::ObjectScope(std::string_view object) : m_Previous(g_Object) { g_Object = object; }
    ObjectScope::~ObjectScope() { g_Object = m_Previous; }
    void SetTarget(ModelPbrTarget target) { g_Target = target; }
    bool WantsWeaponSubsets()
    {
        return g_World && (GameTuning::IsOverlayVisible() ||
            (Scene().Options.x >= .5f && (!g_Overrides.empty() || DiagnosticView() != 0 || FixedComparison())));
    }
    void BeginFrame(bool world)
    {
        ++g_Frame;
        g_World = world;
        g_Target = ModelPbrTarget::Count;
    }

    void PrepareWorld(bool world)
    {
        g_World = world;
        g_AlphaOverrides = false;
        if (!world || Scene().Options.x < .5f || g_Overrides.empty()) return;
        static const auto alphaField = std::find_if(std::begin(MaterialEdits), std::end(MaterialEdits),
            [](const auto& field) { return field.Key == "AlphaMode"; }) - std::begin(MaterialEdits);
        g_AlphaOverrides = std::any_of(g_Overrides.begin(), g_Overrides.end(), [](const auto& item)
        {
            return (item.second.Fields & (UINT64_C(1) << alphaField)) != 0 && item.second.Values.Modes.y > .5f;
        });
    }

    bool HasAlphaOverrides() { return g_AlphaOverrides; }

    void EndFrame()
    {
        if (g_Frame % 60 == 0)
            std::erase_if(g_Drawn, [](const auto& item) { return item.second.Seen + 1 < g_Frame; });
    }

    std::string EditKey(const DrawnMaterial& entry, Scope scope)
    {
        if (scope == Scope::Asset) return "asset/" + entry.Source.Key;
        if (scope == Scope::Instance && !entry.Instance.empty()) return entry.SharedKey + '@' + entry.Instance;
        return entry.SharedKey;
    }

    MaterialValues EditValues(const DrawnMaterial& entry, Scope scope)
    {
        auto values = entry.Source.Defaults;
        Apply(values, EditKey(entry, Scope::Asset));
        if (scope != Scope::Asset) Apply(values, entry.SharedKey);
        if (scope == Scope::Instance && !entry.Instance.empty()) Apply(values, EditKey(entry, scope));
        return values;
    }

    MaterialSelection Resolve(const MaterialSource& source)
    {
        if (!g_World || source.Key.empty()) return {};
        const bool stageNormals=source.Asset=="FieldGround" && (source.AvailableMaps&2u)!=0;
        const bool list = GameTuning::IsOverlayVisible() || DiagnosticView() != 0 || FixedComparison();
        const bool globalLighting = ((g_Target != ModelPbrTarget::Count || g_TitleContext) &&
            Scene().Environment.x > .5f && Scene().Environment.y > 0) ||
            Scene().PointColor.w > 0 || Scene().SpotColor.w > 0;
        const bool stageExtended=source.Asset!="FieldGround" || Scene().Lighting.w>=.5f;
        if (!list && g_Overrides.empty())
            return stageExtended && Scene().Options.x >= .5f && (globalLighting || stageNormals) ? MaterialSelection{source.Defaults, true} : MaterialSelection{};
        auto key = std::string(RoleKey()) + '/' + source.Key;
        auto instance = g_Object.empty() ? key : key + '@' + std::string(g_Object);
        if (list)
        {
            auto [item, inserted] = g_Drawn.try_emplace(instance);
            if (inserted) item->second = {source, key, std::string(g_Object), RoleLabel(), g_Frame};
            item->second.Seen = g_Frame;
        }
        if (Scene().Options.x < .5f || !stageExtended) return {};
        auto values = source.Defaults;
        bool edited = Apply(values, "asset/" + source.Key);
        edited = Apply(values, key) || edited;
        if (key != instance) edited = Apply(values, instance) || edited;
        return {values, edited || globalLighting || stageNormals || DiagnosticView() != 0 || FixedComparison()};
    }

    MaterialValues StageValues(Surface surface)
    {
        const auto& source=StageMaterial(surface);auto values=source.Defaults;
        Apply(values,"asset/"+source.Key);Apply(values,"stage/"+source.Key);return values;
    }
    void SetStageNormalEnabled(Surface surface,bool enabled)
    {
        const auto fields=MaterialFields();
        const auto field=std::find_if(fields.begin(),fields.end(),[](const auto& f){return f.Key=="NormalMap";});
        if(field==fields.end())return;
        auto values=StageValues(surface);values.Maps.y=enabled?1.f:0.f;
        SetField("stage/"+StageMaterial(surface).Key,static_cast<size_t>(field-fields.begin()),values);
    }

    void SetStageNormalStrength(Surface surface,float strength)
    {
        if(!std::isfinite(strength))return;
        const auto fields=MaterialFields();
        const auto field=std::find_if(fields.begin(),fields.end(),[](const auto& f){return f.Key=="NormalStrength";});
        if(field==fields.end())return;
        auto values=StageValues(surface);values.Shape.w=std::clamp(strength,field->Min,field->Max);
        SetField("stage/"+StageMaterial(surface).Key,static_cast<size_t>(field-fields.begin()),values);
    }

    bool HasOverride(const std::string& key) { return g_Overrides.contains(key); }
    void SetField(const std::string& key, size_t index, const MaterialValues& values)
    {
        if (key.empty() || index >= std::size(MaterialEdits)) return;
        auto& edit = g_Overrides[key];
        CopyField(edit.Values, values, MaterialEdits[index]);
        edit.Fields |= UINT64_C(1) << index;
    }

    void ResetField(const std::string& key, size_t index)
    {
        if (index >= std::size(MaterialEdits)) return;
        if (auto it = g_Overrides.find(key); it != g_Overrides.end())
        {
            it->second.Fields &= ~(UINT64_C(1) << index);
            if (it->second.Fields == 0) g_Overrides.erase(it);
        }
    }
    void ResetMaterial(const std::string& key) { g_Overrides.erase(key); }

    bool Save(const std::filesystem::path& path)
    {
        auto temporary = path;
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.imbue(std::locale::classic());
        file << "PbrTuning 1\n" << std::setprecision(std::numeric_limits<float>::max_digits10);
        for (const auto& field : SceneEdits)
        {
            file << "scene " << field.Key;
            WriteField(file, g_MainScene, field);
            file << "title_scene " << field.Key;
            WriteField(file, g_TitleScene, field);
        }
        for (const auto& [key, edit] : g_Overrides)
            for (size_t i = 0; i < std::size(MaterialEdits); ++i)
                if (edit.Fields & (UINT64_C(1) << i))
                {
                    file << "material " << std::quoted(key) << ' ' << MaterialEdits[i].Key;
                    WriteField(file, edit.Values, MaterialEdits[i]);
                }
        file.close();
        if (!file || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            std::error_code error;
            std::filesystem::remove(temporary, error);
            g_FileMessage = "PBR設定を保存できませんでした。保存先と書き込み権限を確認してください。";
            return false;
        }
        g_FileMessage = "PBRの材質・照明・画面効果を保存しました。";
        return true;
    }

    bool Load(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        std::string line;
        if (!std::getline(file, line))
        {
            std::error_code error;
            if (!std::filesystem::exists(path, error) && !error)
            {
                g_Overrides.clear();
                g_MainScene=SceneDefaults();g_TitleScene=SceneDefaults(true);
                g_FileMessage = "保存ファイルがないため初期値を使用しています。";
                return true;
            }
            g_FileMessage = "PBR設定を開けませんでした。";
            return false;
        }
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line != "PbrTuning 1")
        {
            g_FileMessage = "PBR設定のファイル形式を読み取れませんでした。";
            return false;
        }
        const SceneValues defaults = SceneDefaults();
        SceneValues scene = defaults;
        const SceneValues titleDefaults=SceneDefaults(true);
        SceneValues titleScene = titleDefaults;
        std::map<std::string, Overrides> overrides;
        bool invalid = false;
        while (std::getline(file, line))
        {
            std::istringstream row(line);
            row.imbue(std::locale::classic());
            std::string type, key, fieldName;
            row >> type;
            if ((type == "scene" || type == "title_scene") && row >> fieldName)
            {
                auto& destination=type=="title_scene"?titleScene:scene;
                for (const auto& field : SceneEdits)
                    if (field.Key == fieldName && !ReadField(row, destination, field))
                    {
                        CopyField(destination, type=="title_scene"?titleDefaults:defaults, field);
                        invalid = true;
                    }
            }
            if (type == "material" && row >> std::quoted(key) >> fieldName && !key.empty())
                for (size_t i = 0; i < std::size(MaterialEdits); ++i)
                {
                    if (MaterialEdits[i].Key != fieldName) continue;
                    auto& edit = overrides[key];
                    if (ReadField(row, edit.Values, MaterialEdits[i])) edit.Fields |= UINT64_C(1) << i;
                    else
                    {
                        edit.Fields &= ~(UINT64_C(1) << i);
                        invalid = true;
                    }
                    break;
                }
        }
        if (!file.eof())
        {
            g_FileMessage = "PBR設定を最後まで読み込めませんでした。";
            return false;
        }
        std::erase_if(overrides, [](const auto& item) { return item.second.Fields == 0; });
        g_MainScene = scene;g_TitleScene=titleScene;
        g_Overrides.swap(overrides);
        g_FileMessage = invalid ? "PBR設定を再読込しました。不正な項目には初期値を使用します。"
            : "PBR設定を再読込しました。";
        return true;
    }
}
