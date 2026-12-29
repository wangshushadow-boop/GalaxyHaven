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
    // 专服按定义编号排序生成种群。客户端按每只野兽的编号查询公开定义。
    TArray<int32> WildMonsterIds;
    const FGHMonsterDefinition* Find(int32 Id) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Monsters
{
    inline constexpr int32 DefaultMonster = 6001;

    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHMonsterCatalog& Out, const FGHLootCatalog& Loot, const UWorld* World);
}
