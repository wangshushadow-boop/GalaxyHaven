#include "Rewards/GHRewardQueue.h"
#include "Inventory/GHInventoryComponent.h"
#include "Combat/GHMonsterDefinition.h"
#include "Engine/World.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"
#include "TimerManager.h"
#include <gametools/inventory/transfer.hpp>

FGHRewardQueue::FResume FGHRewardQueue::Resume;

EGHResult GH::Rewards::PlanLoot(const FGHLootSummary& Summary, FGHInventorySnapshot& Bag, int32& Taken)
{
    using namespace GH::Inventory;
    using namespace gametools::inventory;
    Taken = 0;
    if (Summary.Pending <= 0 || Summary.Amount <= 0 || Summary.Material < 0 ||
        Summary.Material >= MaterialCount()) return EGHResult::NotReady;
    // 家园回收和托管退货均可能超过当前背包容量，按实际余量交付。
    const int32 Count = !Summary.CanSplit() ? Summary.Amount :
        plan_transfer(Summary.Amount, Bag.Quantity(Summary.Material), Bag.Limit(Summary.Material),
            Summary.Amount, TransferPolicy::AllowPartial).quantity;
    if (!Count) return EGHResult::NoRoom;
    FAmounts Delta{};
    Delta[Summary.Material] = Count;
    const auto Result = InventoryResult(Bag.PlanMaterials(Delta));
    if (Result == EGHResult::Success) Taken = Count;
    return Result;
}

const FGHRewardQueue::FDefeat* FGHRewardQueue::Next(EGHMonsterSite Site) const
{
    if (Site != EGHMonsterSite::Camp && Site != EGHMonsterSite::Field) return nullptr;
    const auto& Pending = Site == EGHMonsterSite::Camp ? Camp : Field;
    return Pending.IsEmpty() ? nullptr : &Pending[0];
}

void UGHPlayerSession::ScheduleRewardRetry()
{
    if (RewardTimer.IsValid() || !IsBound() || Journal.Revision == MAX_int32 || !Rewards.HasDeferred() || !GetWorld() ||
        GetWorld()->GetNetMode() != NM_DedicatedServer) return;
    GetWorld()->GetTimerManager().SetTimer(RewardTimer, FTimerDelegate::CreateWeakLambda(this, [this]
    {
        RewardTimer.Invalidate();
        FGHRewardQueue::Resume.ExecuteIfBound(*this);
    }), 1.f, false);
}

bool FGHRewardQueue::CanQueue(const FDefeat& Event) const
{
    if ((Event.Site != EGHMonsterSite::Camp && Event.Site != EGHMonsterSite::Field) ||
        Event.Encounter <= 0 || Event.MonsterId <= 0 || Event.PlayerId < 0 ||
        (Event.Site == EGHMonsterSite::Camp && Event.Encounter != Event.Serial) ||
        Event.TableId < 0 || Event.Accepted < 0 || (!Event.TableId && !Event.Accepted)) return false;
    const bool bCamp = Event.Site == EGHMonsterSite::Camp;
    const auto& Pending = bCamp ? Camp : Field;
    const int32 Last = bCamp ? LastCampDefeat : LastFieldDefeat;
    return Event.Serial > (Pending.IsEmpty() ? Last : Pending.Last().Serial);
}

bool UGHPlayerSession::DeferReward(const FGHRewardQueue::FDefeat& Event)
{
    // 日志永久耗尽后，重试已不可能提交。不能继续积压新事件。
    if (!IsBound() || Journal.Revision == MAX_int32 || !Rewards.CanQueue(Event)) return false;
    auto& Pending = Event.Site == EGHMonsterSite::Camp ? Rewards.Camp : Rewards.Field;
    Pending.Add(Event);
    return true;
}

bool UGHPlayerSession::CommitReward(const FGHRewardQueue::FDefeat& Event, const TOptional<FGHRewardDrop>& Drop)
{
    if (!IsBound() || Rewards.Next(Event.Site) != &Event ||
        (Event.TableId > 0) != Drop.IsSet() || (Drop && Drop->TableId != Event.TableId)) return false;
    auto& Pending = Event.Site == EGHMonsterSite::Camp ? Rewards.Camp : Rewards.Field;
    // 补抽成功后即锁定结果。即便本帧日志无法提交，也不会按后续权重重抽。
    if (Drop && !Event.Drawn) Pending[0].Drawn = Drop;
    if (!Rewards.CanGrant(Event.Site, Event.Serial, Drop.IsSet(), Journal.Loot)) return false;
    const auto Kind = GH::Quests::KindForSite(Event.Site);
    const int32 QuestId = Journal.Quest.MatchingDefeat(Kind, Event.MonsterId, Event.Accepted);
    // 命中时已接的所有匹配委托一起推进，只发布一次版本。多余助攻只封存序号。
    if (QuestId)
    {
        auto Next = Journal.Quest;
        if (!GH::Quests::CreditDefeat(Next, Kind, Event.MonsterId, Event.Accepted) ||
            !Journal.CanAdvance({}, &Next)) return false;
        Journal.Quest = MoveTemp(Next);
    }
    else if (Drop && !Journal.CanAdvance()) return false;
    const bool bNewHead = Drop && !Journal.Loot.Pending;
    Rewards.Grant(Event.Site, Event.Serial, Drop, Journal.Loot);
    if (Drop || QuestId) ++Journal.Revision;
    if (bNewHead) Journal.LootChanged = Journal.Revision;
    if (QuestId) Journal.QuestChanged = Journal.Revision;
    UE_LOG(LogTemp, Display, TEXT("Quest defeat player=%d encounter=%d monster=%d table=%d version=%d quest=%d progress=%d pending=%d serial=%d drop=%d credit=%d"),
        Event.PlayerId, Event.Encounter, Event.MonsterId, Drop ? Drop->TableId : 0, Drop ? Drop->TableVersion : 0,
        QuestId, Journal.Quest.Get(QuestId).Progress, Journal.Loot.Pending, Event.Serial, int32(Drop.IsSet()), int32(QuestId != 0));
    Pending.RemoveAt(0, 1, EAllowShrinking::No);
    return true;
}

bool FGHRewardQueue::CanGrant(EGHMonsterSite Site, int32 Serial, bool bDrop, const FGHLootSummary& Summary) const
{
    if (Drops.Num() - HeadIndex != Summary.Pending || (bDrop && Summary.Pending == MAX_int32)) return false;
    return (Site == EGHMonsterSite::Camp && Serial > LastCampDefeat) ||
        (Site == EGHMonsterSite::Field && Serial > LastFieldDefeat);
}

void FGHRewardQueue::Grant(EGHMonsterSite Site, int32 Serial, const TOptional<FGHRewardDrop>& Drop, FGHLootSummary& Summary)
{
    check(CanGrant(Site, Serial, Drop.IsSet(), Summary));
    // 同一来源同步按序结算。只获得进度的助攻也要占用序号，防止重放时补发掉落。
    (Site == EGHMonsterSite::Field ? LastFieldDefeat : LastCampDefeat) = Serial;
    if (!Drop) return;
    if (Drops.Num() == MAX_int32)
    {
        Drops.RemoveAt(0, HeadIndex, EAllowShrinking::No);
        HeadIndex = 0;
    }
    Drops.Add(*Drop);
    Refresh(Summary);
}

bool FGHRewardQueue::CanCollect(const FGHLootSummary& Summary) const
{
    if (Drops.IsEmpty() || Drops.Num() - HeadIndex != Summary.Pending) return false;
    const auto& Head = Drops[HeadIndex];
    return Head.TableId == Summary.TableId && Head.TableVersion == Summary.Version &&
        Head.Material == Summary.Material && Head.Amount == Summary.Amount &&
        Head.HomeId == Summary.HomeId && Head.MarketId == Summary.MarketId;
}

void FGHRewardQueue::Collect(FGHLootSummary& Summary, int32 Taken)
{
    check(CanCollect(Summary) && Taken > 0 && Taken <= Summary.Amount);
    if (Taken < Summary.Amount)
    {
        check(Summary.CanSplit());
        Drops[HeadIndex].Amount -= Taken;
        Refresh(Summary);
        return;
    }
    // 只在已领取部分至少占一半时批量前移，连续领取的总搬移量为线性。
    ++HeadIndex;
    if (HeadIndex >= Drops.Num() - HeadIndex)
    {
        Drops.RemoveAt(0, HeadIndex);
        HeadIndex = 0;
    }
    Refresh(Summary);
}

void FGHRewardQueue::Refresh(FGHLootSummary& Summary) const
{
    Summary = {};
    if (Drops.IsEmpty()) return;
    const auto& Head = Drops[HeadIndex];
    Summary.Pending = Drops.Num() - HeadIndex;
    Summary.Material = Head.Material;
    Summary.Amount = Head.Amount;
    Summary.HomeId = Head.HomeId;
    Summary.MarketId = Head.MarketId;
    Summary.TableId = Head.TableId;
    Summary.Version = Head.TableVersion;
}
