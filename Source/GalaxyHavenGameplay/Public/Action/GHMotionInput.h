#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"
#include "GHMotionInput.generated.h"

class AActor;
class AGHPlanetCharacter;
struct FGHJourneyRequest;
struct FGHReceipt;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMotionIntent
{
    GENERATED_BODY()
    UPROPERTY() int32 Encounter = 0;
    UPROPERTY() int32 ChargeId = 0;
    // 按下和换装来自不同可靠通道，服务端用按下时的装备和双方代次复核。
    UPROPERTY() uint8 PressEntry = uint8(GH::Pack::EEntry::Empty);
    UPROPERTY() TObjectPtr<AGHPlanetCharacter> Fighter;
    UPROPERTY() TObjectPtr<AActor> Target;
    UPROPERTY() int32 Life = 0;
    UPROPERTY() uint32 Control = 0;
    void Capture(AGHPlanetCharacter& Actor);
    bool Matches(const AGHPlanetCharacter& Actor) const;
    bool operator==(const FGHMotionIntent&) const = default;
};

// 控制器跨角色存在。新角色不能沿用旧角色的按压目标或预测回执。
struct FGHMotionInput
{
    void Capture(FGHJourneyRequest& Request, AGHPlanetCharacter& Pawn,
        int32 PressId, AActor* Target);
    void Resolve(const FGHReceipt& Receipt, AActor* Owner) const;

private:
    TWeakObjectPtr<AGHPlanetCharacter> PredictingPawn;
    int32 FirstPawnRequest = 0;
    int32 ChargeRequest = 0;
    TWeakObjectPtr<AActor> ChargeTarget;
    int32 ChargeEncounter = 0;
    int32 PredictingLife = 0;
    uint32 PredictingControl = 0;
};
