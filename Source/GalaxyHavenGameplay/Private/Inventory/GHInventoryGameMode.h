#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GHInventoryGameMode.generated.h"

UCLASS()
class AGHInventoryPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    AGHInventoryPlayerController();
};

UCLASS()
class AGHInventoryGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AGHInventoryGameMode();
};
