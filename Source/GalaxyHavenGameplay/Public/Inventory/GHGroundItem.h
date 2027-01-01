#pragma once

#include "GameFramework/Actor.h"
#include "Building/GHHomeBuilding.h"
#include "Inventory/GHBagSlots.h"
#include "GHGroundItem.generated.h"

class AGHPlanetCharacter;

UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHGroundItem : public AActor
{
    GENERATED_BODY()
public:
    AGHGroundItem();
    static TOptional<FTransform> FindSite(AGHPlanetCharacter& Character);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    UPROPERTY(Replicated)
    FGHBagSlot Contents;

    // 方材包裹保留加工规格。数量与普通物品共用 Contents.Count，不折算成原料。
    UPROPERTY(Replicated) uint8 StockMaterial = 0;
    UPROPERTY(Replicated) EGHShape StockShape = EGHShape::None;

private:
    friend class UGHInventoryComponent;
    bool bPickingUp = false;
};
