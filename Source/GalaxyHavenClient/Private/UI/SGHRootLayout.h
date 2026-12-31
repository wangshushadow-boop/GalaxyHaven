#pragma once

#include "UI/Inventory/GHHotbar.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;
class SBorder;
class SBox;
class SButton;
class SGHGalaxyMap;
class SWidgetSwitcher;
class UGHInventoryComponent;
class UGHPlayerSettings;
struct FGHChartPlanet;
namespace GH::Pack { class SFieldPack; }

// 一个本地玩家只有一个活动页面。离开地表即卸载场景视图，保留星图和本局背包状态。
class SGHRootLayout final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHRootLayout) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, APlayerController* Controller, UGHInventoryComponent* Inventory);

    TSharedRef<SWidget> ChartFocus() const;
    void OnFocusChanging(const FWeakWidgetPath& Previous, const FWidgetPath& Next, const FFocusEvent& Event) override;
    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override;
    FReply OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override;
    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override;

private:
    enum EPage { ChartPage, BagPage, PlanetPage };
    FReply RouteChartKey(FKey Physical, const FInputEvent& Event);
    FReply ToggleChartBag();
    FReply ShowChart(bool bSelectHome = false);
    void VisitPlanet(const FGHChartPlanet& Home, bool bLand);

    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<SWidgetSwitcher> Pages;
    TWeakObjectPtr<UGHPlayerSettings> Settings;
    TSharedPtr<SBorder> Header;
    TSharedPtr<SButton> BagButton;
    TSharedPtr<SGHGalaxyMap> Chart;
    TSharedPtr<SBox> PlanetSlot;
    TSharedPtr<GH::Pack::SFieldPack> ChartPack;
    TSharedRef<GH::Pack::FPackMemory> Memory = MakeShared<GH::Pack::FPackMemory>();
    TSharedRef<GH::Pack::FHotbar> Hotbar = MakeShared<GH::Pack::FHotbar>();
};
