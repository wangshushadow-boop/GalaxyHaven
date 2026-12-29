#pragma once

#include "CoreMinimal.h"
#include "Quest/GHQuestCatalog.h"
#include "GHQuestProgress.generated.h"

UENUM()
enum class EGHQuest : uint8 { Available, Active, Ready, Claimed };

// 每人同时跟踪一份委托。接单时锁定类型、目标和报酬，已交单编号在本局内保留。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestProgress
{
    GENERATED_BODY()
    UPROPERTY() EGHQuest Stage = EGHQuest::Available;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHQuestKind Kind = EGHQuestKind::None;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() uint8 Material = GH::Inventory::ResourceCount;
    // 同一玩家的库存修订单调递增，重连沿用原进度和已经结算的修订。
    UPROPERTY(NotReplicated) int32 LastGatherOperation = 0;
    UPROPERTY() FString Label;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Progress = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY() TArray<int32> Claimed;

    bool TracksDefeat(EGHQuestKind Source, int32 Monster) const
    {
        return Stage == EGHQuest::Active && Id > 0 && Kind == Source && Monster > 0 && MonsterId == Monster;
    }

    // 按每次只获得一份预留库存和格位写入，多份合并时释放多余预留。
    int32 RemainingGather() const
    {
        return Kind == EGHQuestKind::Gather && Stage == EGHQuest::Active ? Target - Progress : 0;
    }

    // 交单只需再写一次日志。
    int64 ReservedRevisions() const
    {
        return Kind == EGHQuestKind::Gather && (Stage == EGHQuest::Active || Stage == EGHQuest::Ready)
            ? int64(RemainingGather()) + 1 : 0;
    }

    void RecordClaim()
    {
        Claimed.Add(Id);
        Stage = EGHQuest::Claimed;
    }

    bool CampHunt() const { return Stage == EGHQuest::Active && Kind == EGHQuestKind::Defeat; }
    bool CanSummon() const { return Stage != EGHQuest::Active || Kind != EGHQuestKind::FieldHunt; }
};
