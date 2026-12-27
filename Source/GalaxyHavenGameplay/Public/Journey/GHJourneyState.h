#pragma once

#include "CoreMinimal.h"
#include "Journey/GHQuestCatalog.h"
#include "GHJourneyState.generated.h"

UENUM()
enum class EGHOrder : uint8 { Idle, Running, Ready, Refund, Collected };

UENUM()
enum class EGHQuest : uint8 { Available, Active, Ready, Claimed };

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

// 每人同时跟踪一份委托。接单时锁定类型、目标和报酬，已交单编号在本局内保留。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestProgress
{
    GENERATED_BODY()
    UPROPERTY() EGHQuest Stage = EGHQuest::Available;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHQuestKind Kind = EGHQuestKind::None;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() FString Label;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Progress = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY() TArray<int32> Claimed;

    bool CanSummon() const { return Stage != EGHQuest::Active || Kind == EGHQuestKind::Defeat; }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHSkillBook
{
    GENERATED_BODY()
    UPROPERTY() TArray<int32> Learned;

    bool Knows(int32 Id) const { return Learned.Contains(Id); }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWallet
{
    GENERATED_BODY()
    UPROPERTY() int64 Balance = 0;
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
};
