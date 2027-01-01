#pragma once

#include <utility>

namespace GH::Transit
{
    // 同步提交期间只绑定候选数据。失败按相反顺序释放工位、计时器和箱子，原槽位始终有效。
    template<class Slot, class Inventory, class Session, class Save>
    bool CommitArrival(Slot& Live, Slot& Next, Inventory& Bag, Session& Role, Save Persist)
    {
        if (!Next.Offline || Role.IsBound()) return false;
        auto& Data = *Next.Offline;
        Bag.RestorePlayer(std::move(Data.Inventory));
        Role.RestorePlayer(std::move(Data.Session));
        if (!Persist(Next))
        {
            Role.ReleasePlayer(Data.Session);
            Bag.ReleasePlayer(Data.Inventory);
            return false;
        }
        Next.Offline.Reset();
        Live = std::move(Next);
        return true;
    }
}
