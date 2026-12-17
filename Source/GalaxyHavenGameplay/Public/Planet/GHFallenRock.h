#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GHFallenRock.generated.h"

namespace GH::Planet { struct FFallenRock; }

// 刚体使用游戏层提供的球形重力。具体网格由家园场景创建。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHFallenRock : public AActor
{
    GENERATED_BODY()
public:
    AGHFallenRock();
    void Start(UPrimitiveComponent& Shape, TSharedRef<const GH::Planet::FFallenRock> Source, FVector Center);
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    TSharedPtr<const GH::Planet::FFallenRock> Rock;
    FVector Origin;
};
