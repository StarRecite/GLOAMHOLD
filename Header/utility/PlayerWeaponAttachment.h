#pragma once
#include <SimpleMath.h>

namespace PlayerWeaponAttachment
{
    inline DirectX::SimpleMath::Matrix PaladinHunterSword()
    {
        using namespace DirectX::SimpleMath;
        // Paladin RightHand local axes: +Y wrist->knuckles, +X little->index,
        // -Z palm/finger curl. The hilt lies ACROSS the closed fingers, not +Z
        // through the back of the hand. HunterSword mesh blade axis is +Y.
        return Matrix::CreateScale(70.0f) *
            Matrix::CreateRotationZ(-DirectX::XM_PIDIV2) *
            Matrix::CreateTranslation(0.5f, 8.4f, -2.8f);
    }
    inline DirectX::SimpleMath::Matrix LegacyHunterSword()
    {
        using namespace DirectX::SimpleMath;
        // Keep the other existing rig's socket unchanged.
        return Matrix::CreateScale(70.0f) * Matrix::CreateRotationX(DirectX::XM_PIDIV2) *
            Matrix::CreateTranslation(0,6,5);
    }
}
