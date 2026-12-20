#pragma once

#include "CoreMinimal.h"
#include "Building/GHWallSurface.h"
#include "GHWallCatalog.generated.h"

// 同一 Surface 同时索引墙面外观和物理参数，配方决定扣料。
USTRUCT()
struct FGHWallDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() EGHWallSurface Surface = EGHWallSurface::Stone;
    UPROPERTY() TArray<int32> Costs;
    UPROPERTY(NotReplicated) bool bUseStonePrice = false;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWallCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY(NotReplicated) uint32 MaterialHash = 0;
    UPROPERTY() TArray<FGHWallDefinition> Entries;
    const FGHWallDefinition* Find(int32 Id) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Building
{
    bool WallMaterialsMatch(uint32 Expected);
    inline constexpr int32 DefaultStoneWall = 9001;
    FString LoadWallCatalog(FGHWallCatalog& Out, const UWorld* World);
}
