#pragma once

#include <gametools/inventory/transfer.hpp>
#include <limits>

namespace GH::Inventory
{
    constexpr std::int32_t InitialBag = 5;

    inline std::int32_t Preview(std::int32_t Source, std::int32_t Target, std::int32_t Requested,
                                std::int32_t Limit, std::int32_t Batch)
    {
        using namespace gametools::inventory;
        if (Source > Limit || Requested > Batch)
        {
            return 0;
        }
        return plan_transfer(Source, Target, Limit, Requested, TransferPolicy::AllowPartial).quantity;
    }

    // 同一玩家的两个槽位由服务端在游戏线程一次提交。版本 0 表示尚未初始化。
    inline std::int32_t TryMove(std::int32_t& Source, std::int32_t& Target, std::int32_t& Revision,
                                std::int32_t ExpectedRevision, std::int32_t Requested,
                                std::int32_t Limit, std::int32_t Batch)
    {
        if (&Source == &Target || Revision <= 0 || Revision != ExpectedRevision ||
            Revision == (std::numeric_limits<std::int32_t>::max)())
        {
            return 0;
        }

        const auto Moved = Preview(Source, Target, Requested, Limit, Batch);
        if (Moved > 0)
        {
            Source -= Moved;
            Target += Moved;
            ++Revision;
        }
        return Moved;
    }
}
