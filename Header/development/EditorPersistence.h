#pragma once
#include "GameTuning.h"
#include "development/StageObjectEditor.h"

namespace EditorPersistence
{
    struct Result
    {
        bool Tuning;
        bool Layout;
        bool Succeeded() const { return Tuning && Layout; }
    };
    inline Result SaveAll()
    {
        const bool tuning = GameTuning::SaveToFile();
        // Do not short-circuit: save the layout even if the INI save fails.
        const bool layout = StageObjectEditor::Save();
        return { tuning, layout };
    }
    inline Result LoadAll()
    {
        const bool tuning = GameTuning::LoadFromFile();
        const bool layout = StageObjectEditor::Load();
        return { tuning, layout };
    }
}
