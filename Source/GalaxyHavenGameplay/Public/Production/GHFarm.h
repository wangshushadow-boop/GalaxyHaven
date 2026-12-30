#pragma once

#include "CoreMinimal.h"
#include "GHFarm.generated.h"

struct FGHInventorySnapshot;

UENUM()
enum class EGHFarmAction : uint8 { BuildField, BuildPen, Sow, Harvest, Feed, CollectEggs, Hire, Dismiss };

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
    UPROPERTY(NotReplicated) int64 ChangedAt = 0; // 离线补算的起点，客户端只需各批到期时间。

    bool Empty() const { return !Field.bBuilt && !Pen.bBuilt; }
    bool Valid() const;
    bool NeedsAdvance(int64 Now) const;
    void Checkpoint(int64 Now);
    bool Advance(FGHInventorySnapshot& Bag, int64 Now);
    FString Apply(EGHFarmAction Action, FGHInventorySnapshot& Bag, int64& Balance, int64 Now);
    bool Recover(TArray<int32>& Chest) const;
    FString Describe(int64 Now) const;
    static FString Label(EGHFarmAction Action);
    static int32 HirePrice();
};
