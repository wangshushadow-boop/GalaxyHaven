#pragma once

#include <gametools/inventory/transfer.hpp>
#include <limits>

namespace GH::Inventory
{
    // 两个槽位只存木材，容量和初始库存由游戏决定。
    constexpr std::int32_t Capacity = 10;
    constexpr std::int32_t BatchSize = 3;
    constexpr std::int32_t InitialBag = 5;
    constexpr std::int32_t InitialChest = 8;

    inline std::int32_t Preview(std::int32_t Source, std::int32_t Target, std::int32_t Requested)
    {
        using namespace gametools::inventory;
        if (Source > Capacity || Requested > BatchSize)
        {
            return 0;
        }
        return plan_transfer(Source, Target, Capacity, Requested, TransferPolicy::AllowPartial).quantity;
    }

    // 同一玩家的两个槽位由服务端在游戏线程一次提交。版本 0 表示尚未初始化。
    inline std::int32_t TryMove(std::int32_t& Source, std::int32_t& Target, std::int32_t& Revision,
                                std::int32_t ExpectedRevision, std::int32_t Requested)
    {
        if (&Source == &Target || Revision <= 0 || Revision != ExpectedRevision ||
            Revision == (std::numeric_limits<std::int32_t>::max)())
        {
            return 0;
        }

        const auto Moved = Preview(Source, Target, Requested);
        if (Moved > 0)
        {
            Source -= Moved;
            Target += Moved;
            ++Revision;
        }
        return Moved;
    }
}
