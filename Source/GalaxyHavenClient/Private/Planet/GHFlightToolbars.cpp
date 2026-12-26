#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

TSharedRef<SWidget> SGHPlanetView::BuildPartBar()
{
    using namespace GH::ChartStyle;
    using namespace GH::Building;
    const auto Tool = [this](EGHBuildAction Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,10))
            .IsFocusable(false).ButtonColorAndOpacity_Lambda([this,Mode]() -> FSlateColor { return ActionMode == Mode ? Gold : Ink; })
            .ForegroundColor_Lambda([this,Mode]() -> FSlateColor { return ActionMode == Mode ? Ink : Cyan; }).Text(Label)
            .OnClicked_Lambda([this,Mode]
            {
                return SelectAction(Mode);
            });
    };
    return SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
        [
            SNew(SButton).Tag(TEXT("ChooseBuildItem")).ButtonStyle(Button()).TextStyle(Action())
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).ContentPadding(FMargin(9,10))
            .Text_Lambda([this] { return FText::Format(GH::Building::BuildText::Label(TEXT("{0}  ·  换件"),TEXT("{0}  ·  Change")), ActiveTool()); })
            .OnClicked(this,&SGHPlanetView::ToggleBuildCatalog)
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("RotateBuild")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .IsFocusable(false).ButtonColorAndOpacity(Ink)
            .ForegroundColor_Lambda([this]() -> FSlateColor { return IsDestructive() ? Gold : Cyan; })
            .Visibility_Lambda([this] { return CanRotate() || ActionMode == EGHBuildAction::Winch ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                Walker.IsValid() && Walker->GetWinch().B.Id : CanRotate(); })
            .Text_Lambda([this]
            {
                FText Action;
                if (ActionMode == EGHBuildAction::Winch)
                    Action = Walker.IsValid() && Walker->GetWinch().bReeling ? INVTEXT("暂停") : INVTEXT("收绳");
                else if (ActionMode == EGHBuildAction::StrikeJoint)
                    Action = GH::Building::BuildText::Label(TEXT("下个接头"),TEXT("Next joint"));
                else Action = GH::Building::BuildText::Label(TEXT("旋转 90°"),TEXT("Rotate 90°"));
                return FText::Format(INVTEXT("{0} {1}"),Preferences->Label(EKeys::R),Action);
            })
            .OnClicked_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : RotatePart(); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Tool(EGHBuildAction::Shorten,"BuildTrim",BuildText::Label(TEXT("截短"),TEXT("Trim")))
        ]
        + SHorizontalBox::Slot().AutoWidth()[Tool(EGHBuildAction::Dismantle,"BuildRemove",BuildText::Label(TEXT("拆除"),TEXT("Dismantle")))]
        + SHorizontalBox::Slot().AutoWidth()[Tool(EGHBuildAction::Block,"BuildRepair",BuildText::Label(TEXT("修复"),TEXT("Repair")))]
        + SHorizontalBox::Slot().AutoWidth()[Tool(EGHBuildAction::StrikeJoint,"BuildJoint",BuildText::Label(TEXT("接头"),TEXT("Joint")))]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("ReleaseWinch")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(5,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Winch ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return Walker.IsValid() && Walker->GetWinch().A.Id; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Alert).Text_Lambda([this]{return Preferences->Hint(INVTEXT("X 解除"),true);})
            .OnClicked_Lambda([this] { return ControlWinch(EGHBuildAction::Release); })
        ];
}

#undef LOCTEXT_NAMESPACE
