#pragma once

#include "CoreMinimal.h"
#include "GHLootSummary.generated.h"

// 已抽取且归角色所有。只把未领取部分纳入存档。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHRewardDrop
{
    GENERATED_BODY()
    UPROPERTY() uint64 DrawId = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY() int32 TableVersion = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Amount = 0;
    UPROPERTY() FString HomeId = TEXT("");

    // 只有战利品和家园回收可随角色跨星待领。
    bool ValidSource() const
    {
        return HomeId.IsEmpty() ? DrawId && TableId > 0 && TableVersion > 0 : !DrawId && !TableId && !TableVersion;
    }
};

// 掉落队列保留在专服，拥有者只收到剩余份数和下一份可领的结果。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHLootSummary
{
    GENERATED_BODY()
    UPROPERTY() int32 Pending = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Amount = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY() int32 Version = 0;
    UPROPERTY() FString HomeId;

    bool CanSplit() const { return !HomeId.IsEmpty(); }
};
