#include "Journey/GHRewardQueue.h"
#include "Journey/GHQuestCatalog.h"

bool FGHRewardQueue::CanGrant(EGHMonsterSite Site, int32 Serial, bool bDrop, const FGHLootSummary& Summary) const
{
    if (Drops.Num() != Summary.Pending || (bDrop && Drops.Num() == MAX_int32)) return false;
    return (Site == EGHMonsterSite::Camp && Serial > LastCampDefeat) ||
        (Site == EGHMonsterSite::Field && Serial > LastFieldDefeat);
}

void FGHRewardQueue::Grant(EGHMonsterSite Site, int32 Serial, const TOptional<FDrop>& Drop, FGHLootSummary& Summary)
{
    check(CanGrant(Site, Serial, Drop.IsSet(), Summary));
    // 同一来源同步按序结算。只获得进度的助攻也要占用序号，防止重放时补发掉落。
    (Site == EGHMonsterSite::Field ? LastFieldDefeat : LastCampDefeat) = Serial;
    if (!Drop) return;
    Drops.Add(*Drop);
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
