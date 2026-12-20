#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"
#include "GHQuestCatalog.generated.h"

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMonsterDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() bool bWild = false;
    UPROPERTY() int32 Health = 0;
    UPROPERTY() int32 Power = 0;
    UPROPERTY() int32 RespawnMs = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};

struct FGHLootEntry
{
    int32 Material = INDEX_NONE;
    int32 Amount = 0;
    EGHParam WeightKey = EGHParam::Count;
};

struct GALAXYHAVENGAMEPLAY_API FGHLootTable
{
    int32 Id = 0;
    int32 Version = 0;
    TArray<FGHLootEntry> Entries;
    TArray<uint32> Weights;
    uint32 TotalWeight() const;
    const FGHLootEntry* Draw(uint32 Ticket) const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHQuestDefinition> Entries;
    UPROPERTY() TArray<FGHMonsterDefinition> Monsters;
    // 仅专服解析和持有抽样数据，客户端只接收已确定的个人奖励。
    TArray<FGHLootTable> Tables;
    // 专服按定义编号排序生成种群，客户端从每只野兽的复制编号查公开定义。
    TArray<int32> WildMonsterIds;
    const FGHQuestDefinition* Find(int32 Id) const;
    const FGHMonsterDefinition* FindMonster(int32 Id) const;
    const FGHLootTable* FindTable(int32 Id) const;
    bool AllowsWeights(TConstArrayView<double> Values) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Quests
{
    inline constexpr int32 DefaultQuest = 5001;
    inline constexpr int32 DefaultMonster = 6001;
    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHQuestCatalog& Out, const UWorld* World);
}
