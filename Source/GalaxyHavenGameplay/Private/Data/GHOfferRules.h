#pragma once

#include "Data/GHOfferCatalog.h"

namespace GH::Offers
{
    int32 TuningRevision(const UWorld* World, EGHAction Action);
    FString CheckAmount(TConstArrayView<double> Values, int32 Item, int32 Amount, const TCHAR* Table, int32 Id);
    FString CheckQuantities(const FGHOfferCatalog& Catalog, TConstArrayView<double> Values);
}
