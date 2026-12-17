#include "Inventory/GHInventoryGameMode.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHGalaxyGameState.h"

AGHInventoryPlayerController::AGHInventoryPlayerController()
{
    CreateDefaultSubobject<UGHInventoryComponent>(TEXT("Inventory"));
}

AGHInventoryGameMode::AGHInventoryGameMode()
{
    PlayerControllerClass = AGHInventoryPlayerController::StaticClass();
    GameStateClass = AGHGalaxyGameState::StaticClass();
}
