#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHWinch.h"
#include "UI/GHUIStyle.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

TSharedRef<SWidget> SGHPlanetView::BuildPartBar()
{
    using namespace GH::UIStyle;
    using namespace GH::Building;
    const auto Tool = [this](EGHBuildAction Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(8,10))
            .IsFocusable(false).ButtonColorAndOpacity_Lambda([this,Mode]() -> FSlateColor { return Modes.Action() == Mode ? Gold : Ink; })
            .ForegroundColor_Lambda([this,Mode]() -> FSlateColor { return Modes.Action() == Mode ? Ink : Cyan; }).Text(Label)
            .OnClicked_Lambda([this,Mode]
            {
                return SelectAction(Mode);
            });
    };
    return SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return Modes.Building() ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
        [
            SNew(SButton).Tag(TEXT("ChooseBuildItem")).ButtonStyle(Button()).TextStyle(Action())
            .Visibility_Lambda([this] { return Modes.Action() == EGHBuildAction::Place ? EVisibility::Collapsed : EVisibility::Visible; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).ContentPadding(FMargin(9,10))
            .Text_Lambda([this] { return FText::Format(GH::Building::BuildText::Label(TEXT("{0}  ·  换件"),TEXT("{0}  ·  Change")), ActiveTool()); })
            .OnClicked(this,&SGHPlanetView::ToggleConstruction)
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("BuildAction")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Visibility_Lambda([this] { return (Modes.Action() == EGHBuildAction::StrikeJoint && Construction.Joints() > 1) || Modes.Action() == EGHBuildAction::Winch ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return Modes.Action() != EGHBuildAction::Winch ||
                (Walker.IsValid() && Walker->WinchTool() && Walker->WinchTool()->State().B.Id); })
            .Text_Lambda([this]
            {
                FText Action;
                if (Modes.Action() == EGHBuildAction::Winch)
                    Action = Walker.IsValid() && Walker->WinchTool() && Walker->WinchTool()->State().bReeling ? INVTEXT("暂停") : INVTEXT("收绳");
                else Action = GH::Building::BuildText::Label(TEXT("下个接头"),TEXT("Next joint"));
                return FText::Format(INVTEXT("{0} {1}"),Preferences->Label(EKeys::R),Action);
            })
            .OnClicked_Lambda([this] { return Modes.Action() == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : NextJoint(); })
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
            .Visibility_Lambda([this] { return Modes.Action() == EGHBuildAction::Winch ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this] { return Walker.IsValid() && Walker->WinchTool() && Walker->WinchTool()->State().A.Id; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Alert).Text_Lambda([this]{return Preferences->Hint(INVTEXT("X 解除"),true);})
            .OnClicked_Lambda([this] { return ControlWinch(EGHBuildAction::Release); })
        ];
}

#undef LOCTEXT_NAMESPACE
