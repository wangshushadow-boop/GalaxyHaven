#pragma once

#include "CoreMinimal.h"
#include "GHLootSummary.generated.h"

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
};
