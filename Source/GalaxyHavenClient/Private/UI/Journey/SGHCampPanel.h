#pragma once

#include "Facility/GHHubStaff.h"
#include "Settings/GHPlayerSettings.h"
#include "Misc/Attribute.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;
class AActor;
class AGHPlanetCharacter;

DECLARE_DELEGATE_RetVal(AGHPlanetCharacter*, FGHCampWalker);
DECLARE_DELEGATE_RetVal(bool, FGHCampOpen);

class SGHCampPanel : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHCampPanel) {}
        SLATE_ARGUMENT(APlayerController*, Player)
        SLATE_ARGUMENT(UGHPlayerSettings*, Preferences)
        SLATE_EVENT(FGHCampWalker, Walker)
        SLATE_EVENT(FGHCampOpen, IsOpen)
        SLATE_EVENT(FOnClicked, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    void Show(EGHHubService InService)
    {
        Service = InService;
        Page = EPage::Services;
    }

private:
    enum class EPage : uint8 { Services, Commerce, Coop };
    TSharedRef<SWidget> Build();

    TWeakObjectPtr<APlayerController> Player;
    UGHPlayerSettings* Preferences = nullptr;
    FGHCampWalker Walker;
    FGHCampOpen IsOpen;
    FOnClicked OnClose;
    EPage Page = EPage::Services;
    EGHHubService Service = EGHHubService::None;
};

namespace GH::Camp
{
    TSharedRef<SWidget> Shortcut(APlayerController* Controller, UGHPlayerSettings* Preferences, FGHCampWalker Walker,
        TAttribute<bool> bShown, TAttribute<const AActor*> RangedTarget, FOnClicked OnOpen, TSharedPtr<SWidget>& Button);
}
