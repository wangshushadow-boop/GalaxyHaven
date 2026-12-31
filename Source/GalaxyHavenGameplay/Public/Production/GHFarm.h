#pragma once

#include "CoreMinimal.h"
#include "GHFarm.generated.h"

struct FGHInventorySnapshot;

UENUM()
enum class EGHFarmAction : uint8
{
    BuildField, BuildPen, Sow, Harvest, Feed, CollectEggs, Hire, Dismiss,
    ReturnSeed, ReturnFeed // 仅用于封存退款，不接受客户端发起。
};

// 只随本次角色事务提交。批次从 1 起算，每次开工记投入、入库或退款记实收。
struct FGHFarmEvent
{
    EGHFarmAction Action;
    int64 At, Batch;
    int32 Input, Output, Cost;
};

// 服务站下发新批次的工时和雇工费。已开工的批次继续按原到期时间结算。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHFarmTerms
{
    GENERATED_BODY()
    UPROPERTY() int32 FieldSeconds = 0;
    UPROPERTY() int32 PenSeconds = 0;
    UPROPERTY() int32 HirePrice = 0;

    static FGHFarmTerms Current();
    FString Label(EGHFarmAction Action) const;
    bool operator==(const FGHFarmTerms&) const = default;
};

// 每处设施仅有一个在产批次。投入在开工时移出箱子，入库后才推进已结算编号。
USTRUCT()
struct FGHFarmBatch
{
    GENERATED_BODY()
    UPROPERTY() bool bBuilt = false;
    UPROPERTY() bool bReady = false;
    UPROPERTY() int64 Due = 0;
    UPROPERTY() int64 Settled = 0;
    UPROPERTY() int32 Input = 0;
    UPROPERTY() int32 Output = 0;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHFarmState
{
    GENERATED_BODY()
    UPROPERTY() FGHFarmBatch Field;
    UPROPERTY() FGHFarmBatch Pen;
    UPROPERTY() bool bHired = false;
    UPROPERTY(NotReplicated) int32 MaterialLimit = 0; // 归属家园的仓储容量，跨星后仍按此上限补算。
    UPROPERTY(NotReplicated) int64 ChangedAt = 0; // 已结算到的时间，也是当前库存最早可用的时刻。
    UPROPERTY(NotReplicated) bool bResumePending = false; // 时钟回拨期间库存变更，追平 ChangedAt 时复工。

    bool Empty() const { return !Field.bBuilt && !Pen.bBuilt; }
    bool Valid() const;
    bool NeedsAdvance(int64 Now) const;
    void Checkpoint(int64 Now, int32 Limit);
    // 只试算批次和箱内物资，整笔操作共用一次库存版本更新。
    bool Advance(FGHInventorySnapshot& Bag, int64 Now, TArray<FGHFarmEvent>* Events = nullptr);
    FString Apply(EGHFarmAction Action, FGHInventorySnapshot& Bag, int64& Balance, int64 Now,
        TArray<FGHFarmEvent>* Events = nullptr);
    // Until 限制生产，RecoveredAt 记录实际返还时间。预览只传生产截止时间。
    bool Recover(TArray<int32>& Chest, int64 Until, int64 RecoveredAt = 0, TArray<FGHFarmEvent>* Events = nullptr) const;
    FString Describe(int64 Now) const;
};
