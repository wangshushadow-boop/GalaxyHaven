#include "Players/GHPlayerTransactions.h"
#include "Rewards/GHRewardQueue.h"

EGHResult GH::Rewards::Collect(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    if (!Session.RewardQueue().CanCollect(C.Journal.Loot)) return EGHResult::NotReady;
    int32 Taken = 0;
    return Players::WithInventory(Session, C, true,
        [&](FGHInventorySnapshot& Bag){ return PlanLoot(C.Journal.Loot, Bag, Taken); },
        [&]{ Session.CollectReward(Taken); });
}
