#pragma once

#include "CoreMinimal.h"
#include "Quest/GHQuestCatalog.h"
#include "GHQuestProgress.generated.h"

UENUM()
enum class EGHQuest : uint8 { Available, Active, Ready, Claimed };

// 接单锁定每份委托的目标和报酬，后续调参不追溯。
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

    bool TracksDefeat(EGHQuestKind Source, int32 Monster) const
    {
        return Stage == EGHQuest::Active && Id > 0 && Kind == Source && Monster > 0 && MonsterId == Monster;
    }

    // 按每次只获得一份预留库存和格位写入，多份合并时释放多余预留。
    int32 RemainingGather() const
    {
        return Kind == EGHQuestKind::Gather && Stage == EGHQuest::Active ? Target - Progress : 0;
    }

    bool CampHunt() const { return Stage == EGHQuest::Active && Kind == EGHQuestKind::Defeat; }
};

// 只追加，不重排。命中时记录已接单数量，击败补发时不能把旧贡献记给后来接的委托。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestLog
{
    GENERATED_BODY()
    UPROPERTY() TArray<FGHQuestProgress> Entries;

    const FGHQuestProgress& Get(int32 Id) const;
    const FGHQuestProgress* CampHunt(int32 Id = 0) const;
    bool CanSummon() const;
    int32 MatchingDefeat(EGHQuestKind Kind, int32 MonsterId, int32 Accepted) const;
    GH::Inventory::FAmounts GatherNeeds() const;
    int64 ReservedRevisions() const;
};
