#include "Rewards/GHRewardQueue.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"
#include "TimerManager.h"

FGHRewardQueue::FResume FGHRewardQueue::Resume;

EGHResult GH::Rewards::PlanLoot(const FGHLootSummary& Summary, FGHInventorySnapshot& Bag, int32& Taken)
{
    using namespace GH::Inventory;
    Taken = 0;
    if (Summary.Pending <= 0 || Summary.Amount <= 0 || Summary.Material < 0 ||
        Summary.Material >= MaterialCount()) return EGHResult::NotReady;
    const int32 Count = Summary.CanSplit() ? Bag.ReceiveAmount(Summary.Material, Summary.Amount) : Summary.Amount;
    if (!Count) return EGHResult::NoRoom;
    FAmounts Delta{};
    Delta[Summary.Material] = Count;
    const auto Result = InventoryResult(Bag.PlanMaterials(Delta));
    if (Result == EGHResult::Success) Taken = Count;
    return Result;
}

const FGHDeferredReward* FGHRewardQueue::Next(EGHMonsterSite Site) const
{
    return Pending.FindByPredicate([Site](const auto& Event){ return Event.Site == Site; });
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

bool FGHDeferredReward::Valid(int32 QuestCount) const
{
    if ((Site != EGHMonsterSite::Camp && Site != EGHMonsterSite::Field) ||
        Encounter <= 0 || Serial <= 0 || MonsterId <= 0 || PlayerId < 0 ||
        (Site == EGHMonsterSite::Camp && Encounter != Serial) || Accepted < 0 || Accepted > QuestCount ||
        TableId < 0 || (!TableId && !Accepted)) return false;
    if (!Drawn.DrawId) return !Drawn.TableId && !Drawn.TableVersion && !Drawn.Amount && Drawn.HomeId.IsEmpty();
    return Matches(Drawn);
}

bool FGHDeferredReward::Matches(const FGHRewardDrop& Drop) const
{
    return Drop.ValidSource() && Drop.TableId == TableId && Drop.Amount > 0 &&
        Drop.Material >= 0 && Drop.Material < GH::Inventory::MaterialCount() && Drop.DrawId == DrawId();
}

bool FGHDefeatReceipts::Accept(EGHMonsterSite Site, int32 Serial)
{
    if (Site != EGHMonsterSite::Camp && Site != EGHMonsterSite::Field) return false;
    int32& Last = Site == EGHMonsterSite::Camp ? Camp : Field;
    if (Serial <= Last) return false;
    Last = Serial;
    return true;
}

const FGHDeferredReward* UGHPlayerSession::DeferReward(FGHDeferredReward Event,
    TFunctionRef<TOptional<FGHRewardDrop>(const FGHDeferredReward&)> Draw)
{
    if (!IsBound() || Journal.Revision == MAX_int32 || !Event.Valid(Journal.Quest.Entries.Num()) ||
        !Rewards.Receipts.Accept(Event.Site, Event.Serial)) return nullptr;
    // 先占号再按击败时的权重抽取。失败保留凭据，后到的同源奖励也按入队顺序补交。
    if (Event.TableId && !Event.Drawn.DrawId)
    {
        if (auto Drop = Draw(Event); Drop && Event.Matches(*Drop)) Event.Drawn = MoveTemp(*Drop);
    }
    Rewards.bDirty = true;
    return &Rewards.Pending.Add_GetRef(MoveTemp(Event));
}

bool UGHPlayerSession::CommitReward(const FGHDeferredReward& Event, const TOptional<FGHRewardDrop>& Redraw)
{
    if (!IsBound() || Rewards.Next(Event.Site) != &Event) return false;
    const int32 Index = int32(&Event - Rewards.Pending.GetData());
    // 补抽成功后即锁定结果。即便本帧日志无法提交，也不会按后续权重重抽。
    if (Event.TableId && !Event.Drawn.DrawId)
    {
        if (!Redraw || !Event.Matches(*Redraw)) return false;
        Rewards.Pending[Index].Drawn = *Redraw;
        Rewards.bDirty = true;
    }
    const auto* Drop = Event.Drawn.DrawId ? &Event.Drawn : nullptr;
    if (Rewards.Drops.Num() - Rewards.HeadIndex != Journal.Loot.Pending ||
        (Drop && Journal.Loot.Pending == MAX_int32)) return false;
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
    if (Drop) Rewards.AddDrop(*Drop, Journal.Loot);
    if (Drop || QuestId) ++Journal.Revision;
    if (bNewHead) Journal.LootChanged = Journal.Revision;
    if (QuestId) Journal.QuestChanged = Journal.Revision;
    UE_LOG(LogTemp, Display, TEXT("Quest defeat player=%d encounter=%d monster=%d table=%d version=%d quest=%d progress=%d pending=%d serial=%d drop=%d credit=%d"),
        Event.PlayerId, Event.Encounter, Event.MonsterId, Drop ? Drop->TableId : 0, Drop ? Drop->TableVersion : 0,
        QuestId, Journal.Quest.Get(QuestId).Progress, Journal.Loot.Pending, Event.Serial, int32(Drop != nullptr), int32(QuestId != 0));
    Rewards.Pending.RemoveAt(Index, 1, EAllowShrinking::No);
    Rewards.bDirty = true;
    return true;
}

void FGHRewardQueue::AddDrop(const FGHRewardDrop& Drop, FGHLootSummary& Summary)
{
    if (Drops.Num() == MAX_int32)
    {
        Drops.RemoveAt(0, HeadIndex, EAllowShrinking::No);
        HeadIndex = 0;
    }
    Drops.Add(Drop);
    Refresh(Summary);
}

bool FGHRewardQueue::CanCollect(const FGHLootSummary& Summary) const
{
    if (Drops.IsEmpty() || Drops.Num() - HeadIndex != Summary.Pending) return false;
    const auto& Head = Drops[HeadIndex];
    return Head.TableId == Summary.TableId && Head.TableVersion == Summary.Version &&
        Head.Material == Summary.Material && Head.Amount == Summary.Amount &&
        Head.HomeId == Summary.HomeId;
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
    Summary.TableId = Head.TableId;
    Summary.Version = Head.TableVersion;
}
