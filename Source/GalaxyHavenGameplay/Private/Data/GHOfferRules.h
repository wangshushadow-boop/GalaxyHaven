#pragma once

#include "Data/GHOfferCatalog.h"
#include "Debug/GHDebug.h"

namespace GH::Offers
{
    // 固定数值与 F10 参数共用同一组上下限。
    struct FNumberRange { int32 Min, Max; };

    constexpr FNumberRange NumberRange(EGHOfferField Field)
    {
        using F = EGHOfferField;
        if (Field == F::WorkDuration) return {10, 600000};
        if (Field == F::BuyPrice || Field == F::SellPrice) return {1, 100000};
        return {1, 2048};
    }

    int32 TuningRevision(const UWorld* World, EGHAction Action);
    FString CheckAmount(TConstArrayView<double> Values, int32 Item, int32 Amount, const TCHAR* Table, int32 Id);
    FString CheckQuantities(const FGHOfferCatalog& Catalog, TConstArrayView<double> Values);

    // 未指定调参值的市场采用已经发布的报价。
    struct FMarket
    {
        const FGHOffers* Catalog;
        TConstArrayView<double> Values;
    };
    FString CheckEconomy(TConstArrayView<FMarket> Markets);
}
