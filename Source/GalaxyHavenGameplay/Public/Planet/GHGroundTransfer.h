#pragma once

#include "CoreMinimal.h"

class AGHPlanetCharacter;

namespace GH::Planet
{
    enum class EGroundTransfer : uint8 { Waiting, Blocked, Moved };

    // 专服只请求目的地。等待或没有可用落点时保持角色原位。
    GALAXYHAVENGAMEPLAY_API EGroundTransfer TransferToGround(AGHPlanetCharacter& Pawn,
        const FTransform& Anchor, bool bIncludeCenter);
}
