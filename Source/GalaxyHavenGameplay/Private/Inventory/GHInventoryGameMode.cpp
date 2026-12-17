#include "Inventory/GHInventoryGameMode.h"
#include "Inventory/GHInventoryComponent.h"

AGHInventoryPlayerController::AGHInventoryPlayerController()
{
    CreateDefaultSubobject<UGHInventoryComponent>(TEXT("Inventory"));
}

AGHInventoryGameMode::AGHInventoryGameMode()
{
    PlayerControllerClass = AGHInventoryPlayerController::StaticClass();
}
