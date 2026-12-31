#pragma once

#include "CoreMinimal.h"
#include "SmartObjectDefinition.h"
#include "SmartObjectRuntime.h"
#include "UObject/ObjectKey.h"
#include "GHWorkSlots.generated.h"

class AGHFieldStation;
class AGHPlanetCharacter;
class USmartObjectComponent;
class USmartObjectSubsystem;

// 仅标识工人可使用的交互位。配方、材料和工单执行仍由生产服务管理。
UCLASS(Transient)
class UGHWorkSlotBehavior final : public USmartObjectBehaviorDefinition
{
    GENERATED_BODY()
};

class FGHWorkSlots
{
public:
    static AGHPlanetCharacter* SpawnWorker(AGHFieldStation& Station);
    static FVector WorkPoint(const AGHFieldStation& Station);
    static FVector ApproachDelta(const AGHPlanetCharacter& Worker, FVector Goal);
    static bool Arrived(const AGHFieldStation& Station, const AGHPlanetCharacter& Worker);
    void Unregister(AGHFieldStation& Station);
    void Reset();

    TOptional<FSmartObjectClaimHandle> TryOccupy(AGHFieldStation& Station, AGHPlanetCharacter& Worker);
    bool IsOccupied(const FSmartObjectClaimHandle& Claim, const AGHFieldStation& Station,
        const AGHPlanetCharacter& Worker) const;
    void Release(const FSmartObjectClaimHandle& Claim);

private:
    struct FOperation;
    struct FSlot
    {
        void FreeClaim(USmartObjectSubsystem* System) const;
        TWeakObjectPtr<USmartObjectComponent> Component;
        FSmartObjectClaimHandle Claim;
    };
    USmartObjectComponent* FindOrRegister(AGHFieldStation& Station);

    TWeakObjectPtr<USmartObjectSubsystem> Subsystem;
    TWeakObjectPtr<USmartObjectDefinition> Definition;
    TMap<FObjectKey, FSlot> Stations;
    bool bInOperation = false;
    TArray<TWeakObjectPtr<USmartObjectComponent>, TInlineAllocator<2>> PendingDestroy;
};
