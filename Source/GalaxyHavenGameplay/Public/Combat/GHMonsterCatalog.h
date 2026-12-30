#pragma once

#include "Combat/GHMonsterDefinition.h"
#include "GHMonsterCatalog.generated.h"

struct FGHLootCatalog;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMonsterCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHMonsterDefinition> Entries;
    // 专服锁定本星物种，建群、排巢和复活沿用同一列表。公开定义仍包含全部物种。
    TArray<int32> WildMonsterIds;
    const FGHMonsterDefinition* Find(int32 Id) const;
    TArray<int32> ResolveWildMonsterIds(const TArray<int32>& Allowed = {}) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Monsters
{
    inline constexpr int32 DefaultMonster = 6001;

    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHMonsterCatalog& Out, const FGHLootCatalog& Loot,
        const UWorld* World, const FString& PlanetId = {});
}
