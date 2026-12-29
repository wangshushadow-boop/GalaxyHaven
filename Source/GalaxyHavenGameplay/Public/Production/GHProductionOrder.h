#pragma once

#include "CoreMinimal.h"
#include "GHProductionOrder.generated.h"

UENUM()
enum class EGHOrder : uint8 { Idle, Running, Ready, Refund, Collected };

// 开工时按库存材料索引锁定投入和产出。失去设施后仍按原工单结算。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHProductionOrder
{
    GENERATED_BODY()
    UPROPERTY() EGHOrder Stage = EGHOrder::Idle;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 DefinitionId = 0;
    UPROPERTY() int32 FacilityId = 0;
    UPROPERTY() TArray<int32> Inputs;
    UPROPERTY() TArray<int32> Outputs;
    UPROPERTY() int32 DurationMs = 0;
    UPROPERTY() double EndTime = 0;

    int32 Consumed(int32 Item) const { return Inputs.IsValidIndex(Item) ? Inputs[Item] : 0; }
    int32 Produced(int32 Item) const { return Outputs.IsValidIndex(Item) ? Outputs[Item] : 0; }
};
