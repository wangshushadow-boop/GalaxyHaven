#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "GHUISubsystem.generated.h"

class SWidget;
class UGameViewportClient;

UCLASS()
class UGHUISubsystem : public ULocalPlayerSubsystem
{
    GENERATED_BODY()

public:
    virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
    virtual void Deinitialize() override;

private:
    void DetachRoot();
    TWeakObjectPtr<UGameViewportClient> Viewport;
    TSharedPtr<SWidget> Root;
};
