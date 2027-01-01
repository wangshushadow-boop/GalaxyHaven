#include "UI/GHUISubsystem.h"
#include "UI/SGHRootLayout.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SDPIScaler.h"

void UGHUISubsystem::PlayerControllerChanged(APlayerController* NewPlayerController)
{
    DetachRoot();
    UGameViewportClient* Client = GetLocalPlayer()->ViewportClient;
    if (!Client || !NewPlayerController || NewPlayerController->GetNetMode() != NM_Client) return;
    auto* Inventory = NewPlayerController->FindComponentByClass<UGHInventoryComponent>();
    if (!Inventory) return;

    Viewport = Client;
    // 玩家层已经应用引擎的 DPI 曲线。按实际视口修正，给窄窗口留足工具栏空间。
    const auto Layout = SNew(SGHRootLayout, NewPlayerController, Inventory);
    Root = SNew(SDPIScaler).DPIScale_Lambda([Weak = Viewport]
    {
        if (!Weak.IsValid() || !Weak->Viewport) return 1.f;
        const FIntPoint Size = Weak->Viewport->GetSizeXY();
        if (Size.X <= 0 || Size.Y <= 0) return 1.f;
        const float Scale = FMath::Min3(Size.X / 960.f, Size.Y / 640.f, .3f + Size.Y * .000875f);
        return Scale / GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Size);
    })[Layout];
    Client->AddViewportWidgetForPlayer(GetLocalPlayer(), Root.ToSharedRef(), 10);
    NewPlayerController->SetShowMouseCursor(true);
    NewPlayerController->SetInputMode(FInputModeGameAndUI()
        .SetWidgetToFocus(Layout->ChartFocus()).SetHideCursorDuringCapture(false));
}

void UGHUISubsystem::DetachRoot()
{
    if (Viewport.IsValid() && Root)
        Viewport->RemoveViewportWidgetForPlayer(GetLocalPlayer(), Root.ToSharedRef());
    Root.Reset();
    Viewport.Reset();
}

void UGHUISubsystem::Deinitialize()
{
    DetachRoot();
    Super::Deinitialize();
}
