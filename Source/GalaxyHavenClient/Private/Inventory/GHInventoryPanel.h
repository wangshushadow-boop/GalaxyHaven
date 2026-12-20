#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "GHInventoryPanel.generated.h"

class SWidget;
class UGHInventoryComponent;
class UGameViewportClient;
namespace GH::Pack { struct FPackMemory; }

UCLASS()
class UGHInventoryPanel : public ULocalPlayerSubsystem
{
    GENERATED_BODY()

public:
    static TSharedRef<SWidget> MakeInventory(TWeakObjectPtr<UGHInventoryComponent> Inventory);
    virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
    virtual void Deinitialize() override;
    TSharedPtr<GH::Pack::FPackMemory> PackMemory() const { return Memory; }

private:
    TSharedPtr<GH::Pack::FPackMemory> Memory;
    void RemovePanel();
    TWeakObjectPtr<UGameViewportClient> Viewport;
    TSharedPtr<SWidget> Panel;
};
