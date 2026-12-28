#include "UI/GHUIFocus.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "Layout/WidgetPath.h"

void GH::UI::ApplyReply(APlayerController* Player, const TSharedRef<SWidget>& Source, const FReply& Reply)
{
    auto* Local = Player ? Player->GetLocalPlayer() : nullptr;
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    if (!User) return;
    auto& Slate = FSlateApplication::Get();
    FWidgetPath Path;
    if (Slate.GeneratePathToWidgetUnchecked(Source, Path))
        Slate.ProcessReply(Path, Reply, nullptr, nullptr, User->GetUserIndex());
}
