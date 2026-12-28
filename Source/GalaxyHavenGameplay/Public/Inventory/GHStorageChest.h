#pragma once

#include "GameFramework/Actor.h"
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
    void SyncArea(class AGHHomeScene& Scene);
    static AGHStorageChest* Build(AGHPlanetCharacter& Builder);
    bool InReach(const AGHPlanetCharacter& Character) const;
};
