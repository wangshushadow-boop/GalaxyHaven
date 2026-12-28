#pragma once

#include "UI/Inventory/GHHotbar.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;
class SBox;
class SButton;
class SWidgetSwitcher;
class UGHInventoryComponent;
struct FGHChartPlanet;
namespace GH::Pack { class SFieldPack; }

// 一个本地玩家只有一个活动页面。离开地表即卸载场景视图，保留星图和本局背包状态。
class SGHRootLayout final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHRootLayout) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, APlayerController* Controller, UGHInventoryComponent* Inventory);

private:
    enum EPage { ChartPage, BagPage, PlanetPage };
    FReply ToggleChartBag();
    FReply ShowChart();
    void VisitPlanet(const FGHChartPlanet& Home, bool bLand);
    void LeavePlanet();

    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<SWidgetSwitcher> Pages;
    TSharedPtr<SButton> BagButton;
    TSharedPtr<SBox> PlanetSlot;
    TSharedPtr<GH::Pack::SFieldPack> ChartPack;
    TSharedRef<GH::Pack::FPackMemory> Memory = MakeShared<GH::Pack::FPackMemory>();
    TSharedRef<GH::Pack::FHotbar> Hotbar = MakeShared<GH::Pack::FHotbar>();
};
