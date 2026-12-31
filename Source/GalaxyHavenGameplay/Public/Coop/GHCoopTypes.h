#pragma once

#include "Inventory/GHMaterials.h"

namespace GH::Coop
{
    // 开局时预留双方各一份的名额，待领凭据按角色唯一。
    constexpr int32 PrizeCapacity(bool bReservePair) { return 64 - (bReservePair ? 2 : 0); }

    inline bool AddPrizeOwner(TSet<FString>& Seen, const FString& Name)
    {
        if (Name.IsEmpty() || Seen.Contains(Name)) return false;
        Seen.Add(Name);
        return true;
    }

    // 身份、地点、船权和时间由专服填充。客户端只能指定操作及材料数量。
    struct FContext
    {
        FString Me, Peer, Planet;
        int64 Now = 0;
        bool bHub = false, bResource = false, bShip = false, bFrontier = false;
        uint8 Action = 0;
        int32 Material = INDEX_NONE, Quantity = 0;
        bool HasPeer() const { return !Peer.IsEmpty() && Me != Peer; }
    };

    // 只表达当事人的资产增减，队伍、仓库及战区不直接修改角色。
    struct FEffect
    {
        int64 Coins = 0;
        Inventory::FAmounts Materials{};
        bool ChangesAssets() const { return Coins || Materials != Inventory::FAmounts{}; }
    };
}
