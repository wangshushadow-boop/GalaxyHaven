#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "GHDebugWindowSubsystem.generated.h"

class SWindow;
class SGHDebugPanel;
class IInputProcessor;
struct FDisplayMetrics;
struct FGHDebugKeys;

UCLASS()
class UGHDebugWindowSubsystem : public ULocalPlayerSubsystem
{
    GENERATED_BODY()
public:
    virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
    virtual void Deinitialize() override;
    void Open(bool bManual = true);
    void Close();
    TSharedPtr<SWindow> GetWindow() const { return Window.Pin(); }
    TSharedPtr<SGHDebugPanel> GetPanel() const { return Panel.Pin(); }

private:
    void Shutdown();
    void Closed(const TSharedRef<SWindow>& Closing);
    void Fit(const FDisplayMetrics& Metrics);

    TWeakObjectPtr<APlayerController> Controller;
    TWeakPtr<SWindow> Window;
    TWeakPtr<SGHDebugPanel> Panel;
    TSharedPtr<IInputProcessor> Input;
    TSharedPtr<FGHDebugKeys> Keys;
    FDelegateHandle DisplayHandle;
    FString LayoutPath;
    FString Instance;
};
