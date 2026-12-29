#pragma once

#include "CoreMinimal.h"

namespace GH::Debug
{
    FString ValidateBusiness(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World);
}
