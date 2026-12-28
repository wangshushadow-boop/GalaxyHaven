#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

class APlayerController;
class AGHPlanetCharacter;
class AGHBeast;

#if WITH_DEV_AUTOMATION_TESTS
namespace GH::ArcheryInput
{
    bool Key(FKey Code, bool bDown);
    bool Tap(FKey Code);
    bool Mouse(FKey Button, bool bDown);
    bool PointerAt(FVector2D UV, bool bDown, FKey Button = EKeys::LeftMouseButton);
    bool Move(FVector2D Delta);
    bool ClearShot(const AGHPlanetCharacter& Shooter, const AGHBeast& Target);

    // 环视或右键瞄准期间每帧调用。只发送鼠标位移，当前帧的真实相机射线已对准才返回成功。
    bool Aim(APlayerController& PC, FVector Target, double ToleranceCm = 16.);
}
#endif
