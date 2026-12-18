#pragma once

#include "GameFramework/Actor.h"
#include "Inventory/GHBagSlots.h"
#include "GHGroundItem.generated.h"

class AGHPlanetCharacter;

UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHGroundItem : public AActor
{
    GENERATED_BODY()
public:
    AGHGroundItem();
    static AGHGroundItem* Drop(AGHPlanetCharacter& Character, FGHBagSlot Stack);
    bool InReach(const AGHPlanetCharacter& Character) const;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    UPROPERTY(Replicated)
    FGHBagSlot Contents;

protected:
    virtual void BeginPlay() override;
};
