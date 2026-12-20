#pragma once
namespace PlayerGrounding {
    struct Tuning {
        bool Enabled=false; // Candidate: preserve existing pose until compared.
        float Strength=.65f,MaxCorrection=.30f,ActivationHeight=.25f;
        bool RecoveryPlant=false; // Separate trial: only Attack2/3 recovery.
        float PlantStrength=.85f,PlantMaxDistance=.45f;
    };
    inline Tuning& Settings(){static Tuning value;return value;}
}
