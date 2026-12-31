#pragma once

#include <gametools/inventory/transfer.hpp>
#include <limits>

namespace GH::Inventory
{
    constexpr std::int32_t InitialBag = 5;

    inline std::int32_t Preview(std::int32_t Source, std::int32_t Target, std::int32_t Limit, std::int32_t Batch)
    {
        using namespace gametools::inventory;
        return Source > Limit ? 0 : plan_transfer(Source, Target, Limit, Batch, TransferPolicy::AllowPartial).quantity;
    }

    // 生产可能在预览后改变箱内数量。提交只移动已确认的整批，不增量或拆单。
    inline std::int32_t TryMove(std::int32_t& Source, std::int32_t& Target, std::int32_t& Revision,
                                std::int32_t ExpectedRevision, std::int32_t Amount, std::int32_t Limit)
    {
        if (&Source == &Target || Source > Limit || Revision <= 0 || Revision != ExpectedRevision ||
            Revision == (std::numeric_limits<std::int32_t>::max)())
        {
            return 0;
        }

        const auto Moved = gametools::inventory::plan_transfer(Source, Target, Limit, Amount).quantity;
        if (Moved > 0)
        {
            Source -= Moved;
            Target += Moved;
            ++Revision;
        }
        return Moved;
    }
}
