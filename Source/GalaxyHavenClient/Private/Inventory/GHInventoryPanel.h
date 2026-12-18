#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "GHInventoryPanel.generated.h"

class SWidget;
class UGHInventoryComponent;
class UGameViewportClient;

UCLASS()
class UGHInventoryPanel : public ULocalPlayerSubsystem
{
    GENERATED_BODY()

public:
    static TSharedRef<SWidget> MakeInventory(TWeakObjectPtr<UGHInventoryComponent> Inventory);
    virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
    virtual void Deinitialize() override;

private:
    void RemovePanel();
    TWeakObjectPtr<UGameViewportClient> Viewport;
    TSharedPtr<SWidget> Panel;
};
