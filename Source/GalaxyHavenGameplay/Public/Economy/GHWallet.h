#pragma once

#include "CoreMinimal.h"
#include "GHWallet.generated.h"

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWallet
{
    GENERATED_BODY()
    UPROPERTY() int64 Balance = 0;
};
