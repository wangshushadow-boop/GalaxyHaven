#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Galaxy/GalaxyMap.h"
#include "GHGalaxySubsystem.generated.h"

// 权威世界持有公共星图，家园的归属和可见性由调用方处理。
UCLASS()
class UGHGalaxySubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    TSharedPtr<struct FGHGalaxyHost> Host;
    const GH::Galaxy::FMap* GetPublicMap() const { return PublicMap ? &*PublicMap : nullptr; }

private:
    void AdvanceGalaxy();
    std::optional<GH::Galaxy::FMap> PublicMap;
};
