#pragma once

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>
#include <utility>
#include <vector>

// Optional, non-destructive Walk -> Attack01 connection keys. The source phase
// is the displayed walk cycle, including a directional blend. Unkeyed phases
// interpolate continuously across the loop seam; categorical choices use the
// nearer key. No file means the existing gameplay transition is unchanged.
namespace WalkAttackConnection
{
    struct Context
    {
        int Model = 0;
        std::string Skeleton, WalkSource, AttackSource;
        float WalkSeconds = 0, AttackSeconds = 0;
    };

    struct Key
    {
        float Input = 0;       // Normalized source cycle, [0, 1).
        float Target = 0;      // Attack01 FBX normalized start.
        float Blend = .08f;    // Seconds to blend the displayed poses.
        int Method = -1;       // -1: Walk -> Attack01 quintic default.
        int Support = -1;      // -1: automatic, 0: left, 1: right.
        float Lift = .12f;     // Swing shoe lift in world units.
        bool operator==(const Key&) const = default;
    };

    struct Table
    {
        Context Source;
        std::vector<Key> Keys;
        bool operator==(const Table& other) const
        {
            return Source.Model == other.Source.Model && Source.Skeleton == other.Source.Skeleton &&
                Source.WalkSource == other.Source.WalkSource && Source.AttackSource == other.Source.AttackSource &&
                Source.WalkSeconds == other.Source.WalkSeconds && Source.AttackSeconds == other.Source.AttackSeconds &&
                Keys == other.Keys;
        }
    };

    inline std::filesystem::path Path() { return "assets/config/WalkAttackConnections.txt"; }

    inline bool Compatible(const Context& saved, const Context& actual)
    {
        return saved.Model == actual.Model && saved.Skeleton == actual.Skeleton &&
            saved.WalkSource == actual.WalkSource && saved.AttackSource == actual.AttackSource &&
            std::abs(saved.WalkSeconds - actual.WalkSeconds) <= .002f &&
            std::abs(saved.AttackSeconds - actual.AttackSeconds) <= .002f;
    }

    inline bool Valid(const Key& key)
    {
        return std::isfinite(key.Input) && key.Input >= 0 && key.Input < 1 &&
            std::isfinite(key.Target) && key.Target >= 0 && key.Target <= .20f &&
            std::isfinite(key.Blend) && key.Blend >= 0 && key.Blend <= .40f &&
            key.Method >= -1 && key.Method <= 5 && key.Support >= -1 && key.Support <= 1 &&
            std::isfinite(key.Lift) && key.Lift >= 0 && key.Lift <= .40f;
    }

    inline bool Validate(const Table& table)
    {
        if (table.Source.Model != 0 || table.Source.Skeleton.empty() ||
            table.Source.WalkSource.empty() || table.Source.AttackSource.empty() ||
            !std::isfinite(table.Source.WalkSeconds) || table.Source.WalkSeconds <= 0 ||
            !std::isfinite(table.Source.AttackSeconds) || table.Source.AttackSeconds <= 0 ||
            table.Keys.size() > 256) return false;
        float previous = -1;
        for (const Key& key : table.Keys)
        {
            if (!Valid(key) || key.Input <= previous + .00001f) return false;
            previous = key.Input;
        }
        return true;
    }

    inline bool Evaluate(const Table& table, float phase, Key& result)
    {
        const auto& keys = table.Keys;
        if (keys.empty() || !std::isfinite(phase)) return false;
        phase -= std::floor(phase);
        if (keys.size() == 1) { result = keys.front(); return true; }
        const auto upper = std::upper_bound(keys.begin(), keys.end(), phase,
            [](float value, const Key& key) { return value < key.Input; });
        const Key& next = upper == keys.end() ? keys.front() : *upper;
        const Key& previous = upper == keys.begin() ? keys.back() : *(upper - 1);
        const float start = previous.Input;
        const float end = next.Input + (upper == keys.end() || upper == keys.begin() ? 1.f : 0.f);
        const float position = phase + (upper == keys.begin() ? 1.f : 0.f);
        const float t = std::clamp((position - start) / (end - start), 0.f, 1.f);
        result = t < .5f ? previous : next;
        result.Input = phase;
        result.Target = std::lerp(previous.Target, next.Target, t);
        result.Blend = std::lerp(previous.Blend, next.Blend, t);
        result.Lift = std::lerp(previous.Lift, next.Lift, t);
        return true;
    }

    inline bool Load(const Context& actual, Table& result, std::string& error)
    {
        std::ifstream file(Path());
        if (!file) { error = "接続キーの保存ファイルはありません。"; return false; }
        Table parsed;
        std::string marker;
        std::size_t count = 0;
        if (!(file >> marker >> parsed.Source.Model >>
            std::quoted(parsed.Source.Skeleton) >> std::quoted(parsed.Source.WalkSource) >>
            std::quoted(parsed.Source.AttackSource) >> parsed.Source.WalkSeconds >>
            parsed.Source.AttackSeconds >> count) || marker != "GLOAM_WALK_ATTACK_1" || count > 256)
        { error = "接続キーの形式が不正です。"; return false; }
        parsed.Keys.resize(count);
        for (Key& key : parsed.Keys)
            if (!(file >> key.Input >> key.Target >> key.Blend >> key.Method >> key.Support >> key.Lift))
            { error = "接続キーが途中で切れています。"; return false; }
        if (!Validate(parsed)) { error = "接続キーの値が不正です。"; return false; }
        if (!Compatible(parsed.Source, actual))
        { error = "保存時とモデル・FBX・クリップ長が違うため、接続キーを適用しません。"; return false; }
        result = std::move(parsed);
        error.clear();
        return true;
    }

    inline bool Save(const Table& table, std::string& error)
    {
        if (!Validate(table)) { error = "保存する接続キーが不正です。"; return false; }
        const auto path = Path();
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) { error = "接続キーの保存先を作れません。"; return false; }
        auto temporary = path;
        temporary += ".tmp";
        {
            std::ofstream file(temporary, std::ios::trunc);
            file << std::setprecision(9) << "GLOAM_WALK_ATTACK_1 " << table.Source.Model << ' '
                << std::quoted(table.Source.Skeleton) << ' ' << std::quoted(table.Source.WalkSource) << ' '
                << std::quoted(table.Source.AttackSource) << ' ' << table.Source.WalkSeconds << ' '
                << table.Source.AttackSeconds << ' ' << table.Keys.size() << '\n';
            for (const Key& key : table.Keys)
                file << key.Input << ' ' << key.Target << ' ' << key.Blend << ' ' << key.Method << ' '
                    << key.Support << ' ' << key.Lift << '\n';
            file.flush();
            if (!file) { error = "接続キーを書き込めません。"; return false; }
        }
        // Replacing a generated layer is safe only after its new content has
        // been written successfully. Keep a prior copy for recovery.
        if (std::filesystem::exists(path, ec))
        {
            auto backup = path; backup += ".bak";
            std::filesystem::copy_file(path, backup,
                std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) { error = "以前の接続キーを保護できません。"; return false; }
        }
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        { error = "接続キーの置き換えに失敗しました。"; return false; }
        error.clear();
        return true;
    }
}
