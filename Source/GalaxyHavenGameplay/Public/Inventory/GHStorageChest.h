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
    // 金属条及锁扣伸出物理箱体，订阅完整外观，碰撞仍取箱体尺寸。
    static FBox LocalRegionBounds() { return FBox(FVector(-34,-50,-31.5), FVector(30.5,50,31.5)); }
    bool IsAreaActive() const { return Presence->IsPresent(); }
    static TOptional<FTransform> FindSite(AGHPlanetCharacter& Builder);

private:
    UPROPERTY() TObjectPtr<UGHRegionPresence> Presence;
    void OnRegionChanged(EGHRegionState State);
};
