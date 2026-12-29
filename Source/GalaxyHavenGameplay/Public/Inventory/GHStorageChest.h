#pragma once

#include "GameFramework/Actor.h"
#include "Planet/GHRegionPresence.h"
#include "GHStorageChest.generated.h"

class AGHPlanetCharacter;

// 箱体是公共场景物件，内容仅沿所属玩家控制器的通道复制。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHStorageChest : public AActor
{
    GENERATED_BODY()
public:
    AGHStorageChest();
    virtual void BeginPlay() override;
    DECLARE_DELEGATE_OneParam(FOnDisplay, AGHStorageChest&);
    FOnDisplay Display;
    static AGHStorageChest* Build(AGHPlanetCharacter& Builder);
    bool InReach(const AGHPlanetCharacter& Character) const;

private:
    UPROPERTY() TObjectPtr<UGHRegionPresence> Presence;
    void OnRegionChanged(EGHRegionState State);
};
