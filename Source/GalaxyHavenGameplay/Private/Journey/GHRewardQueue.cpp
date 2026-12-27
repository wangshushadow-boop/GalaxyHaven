#include "Journey/GHRewardQueue.h"

bool FGHRewardQueue::CanGrant(bool bWild, int32 Encounter, const FGHLootSummary& Summary) const
{
    return Encounter > (bWild ? LastWildDefeat : LastDefeat) &&
        Drops.Num() == Summary.Pending && Drops.Num() < MAX_int32;
}

void FGHRewardQueue::Grant(bool bWild, int32 Encounter, FDrop Drop, FGHLootSummary& Summary)
{
    check(CanGrant(bWild, Encounter, Summary));
    (bWild ? LastWildDefeat : LastDefeat) = Encounter;
    Drops.Add(Drop);
    Refresh(Summary);
}

bool FGHRewardQueue::CanCollect(const FGHLootSummary& Summary) const
{
    if (Drops.IsEmpty() || Drops.Num() != Summary.Pending) return false;
    const auto& Head = Drops[0];
    return Head.TableId == Summary.TableId && Head.TableVersion == Summary.Version &&
        Head.Material == Summary.Material && Head.Amount == Summary.Amount;
}

void FGHRewardQueue::Collect(FGHLootSummary& Summary)
{
    check(CanCollect(Summary));
    Drops.RemoveAt(0);
    Refresh(Summary);
}

void FGHRewardQueue::Refresh(FGHLootSummary& Summary) const
{
    Summary = {};
    if (Drops.IsEmpty()) return;
    const auto& Head = Drops[0];
    Summary.Pending = Drops.Num();
    Summary.Material = Head.Material;
    Summary.Amount = Head.Amount;
    Summary.TableId = Head.TableId;
    Summary.Version = Head.TableVersion;
}
