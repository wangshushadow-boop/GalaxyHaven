#pragma once

#include "Economy/GHCommerce.h"

namespace GH::Market
{
    inline constexpr int32 Hour = 3600, Quota = 60, MaxOpenLots = 64;

    // 报价和成交试算不访问数据库。试算只修改候选角色，提交成功前不得发布。
    void QuoteRegion(FGHMarketEntry& Row, int32 Index, int32 Material, int32 Price, int32 Sold, int64 End);
    void QuoteDelivery(FGHMarketEntry& Row, const FString& Planet);
    FString PlanTrade(const FGHCommerceRequest& Request, const FGHMarketEntry& Offer, int64 Now,
        FGHCharacterRecord& Record, const FGHJournal& Live, int32& Pending);
}
