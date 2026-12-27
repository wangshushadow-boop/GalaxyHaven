#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"
#include "GHJourneyInput.generated.h"

class AGHBeast;
class AGHFieldStation;
class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHWildBeast;
struct FGHJourneyRequest;
struct FGHReceipt;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHStockCraftIntent
{
    GENERATED_BODY()
    UPROPERTY() uint8 Material = 0;
    UPROPERTY() uint8 Shape = 0;
    UPROPERTY() int32 Count = 0;
    bool operator==(const FGHStockCraftIntent&) const = default;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMotionIntent
{
    GENERATED_BODY()
    UPROPERTY() int32 Encounter = 0;
    UPROPERTY() int32 ChargeId = 0;
    // 按下和换装来自不同可靠通道，服务端用按下时的装备和双方代次复核。
    UPROPERTY() uint8 PressEntry = uint8(GH::Pack::EEntry::Empty);
    UPROPERTY() TObjectPtr<AGHPlanetCharacter> Fighter;
    UPROPERTY() TObjectPtr<AGHTrainingBeast> TrainingTarget;
    UPROPERTY() TObjectPtr<AGHWildBeast> WildTarget;
    UPROPERTY() int32 Life = 0;
    bool operator==(const FGHMotionIntent&) const = default;
};

// 控制器跨角色存在。新角色不能沿用旧角色的按压目标或预测回执。
struct FGHJourneyInput
{
    void Capture(FGHJourneyRequest& Request, AGHPlanetCharacter* Pawn, AGHFieldStation* Camp,
        int32 PressId, AGHBeast* Target);
    void Resolve(const FGHReceipt& Receipt, AActor* Owner) const;

private:
    TWeakObjectPtr<AGHPlanetCharacter> PredictingPawn;
    int32 FirstPawnRequest = 0;
    int32 ChargeRequest = 0;
    TWeakObjectPtr<AGHBeast> ChargeTarget;
    int32 ChargeEncounter = 0;
    int32 ChargeLife = 0;
};
