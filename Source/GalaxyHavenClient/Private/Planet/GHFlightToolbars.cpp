#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "GHFlightHUD"

TSharedRef<SWidget> SGHPlanetView::BuildOpeningBar()
{
    using namespace GH::ChartStyle;
    const auto OpeningButton = [this](EOpening Shape, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(12,6))
            .IsFocusable(false).OnClicked_Lambda([this, Shape] { return SelectOpening(Shape); })
            .ButtonColorAndOpacity_Lambda([this, Shape]() -> FSlateColor { return Opening == Shape ? Gold : Panel; })
            .ForegroundColor_Lambda([this, Shape]() -> FSlateColor { return Opening == Shape ? Ink : Light; })
            .Text(Label);
    };
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Door, "Door", LOCTEXT("Door","门洞"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(4,0)[OpeningButton(EOpening::Window, "Window", LOCTEXT("Window","方窗"))]
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Round, "Round", LOCTEXT("Round","圆窗"))]
        + SHorizontalBox::Slot().AutoWidth().Padding(4,0)[OpeningButton(EOpening::Arch, "Arch", LOCTEXT("Arch","拱门"))]
        + SHorizontalBox::Slot().AutoWidth()[OpeningButton(EOpening::Free, "FreeCut", LOCTEXT("FreeCut","自由切割"))];
}

TSharedRef<SWidget> SGHPlanetView::BuildBlockBar()
{
    using namespace GH::ChartStyle;
    using EBlockTool = GH::Building::Block::ETool;
    const auto BlockButton = [this](EBlockTool Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).OnClicked_Lambda([this, Mode] { return SelectBlockTool(Mode); })
            .ButtonColorAndOpacity_Lambda([this, Mode]() -> FSlateColor { return BlockTool == Mode ? Cyan : Ink; })
            .ForegroundColor_Lambda([this, Mode]() -> FSlateColor { return BlockTool == Mode ? Ink : Light; })
            .Text(Label);
    };
    return SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding && ActionMode == EGHBuildAction::Block ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("BackToParts")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).Text_Lambda([this]{return Preferences->Hint(INVTEXT("G 构件"),true);})
            .OnClicked(this,&SGHPlanetView::ToggleBlockMode)
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(7,0)
        [
            SNew(SButton).Tag(TEXT("BlockMaterial")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(9,10))
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Gold)
            .OnClicked(this,&SGHPlanetView::SwitchBlockMaterial)
            .Text_Lambda([this]
            {
                const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                const auto Item = GH::Building::Block::Resource(BlockMaterial);
                return FText::Format(LOCTEXT("BlockStock","{2} {0} ×{1}"), FText::FromString(GH::Inventory::MaterialName(Item)),
                    Bag ? Bag->GetSnapshot().Quantity(Item) : 0,Preferences->Label(EKeys::C));
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Place, "BlockPlace", GH::Building::BuildText::Label(TEXT("单放"),TEXT("Place")))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Line, "BlockLine", GH::Building::BuildText::Label(TEXT("拉线"),TEXT("Line")))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Fill, "BlockFill", GH::Building::BuildText::Label(TEXT("框填"),TEXT("Fill")))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Erase, "BlockErase", GH::Building::BuildText::Label(TEXT("框擦"),TEXT("Erase")))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Replace, "BlockReplace", GH::Building::BuildText::Label(TEXT("换料"),TEXT("Replace")))]
        + SHorizontalBox::Slot().AutoWidth()[BlockButton(EBlockTool::Repair, "BlockRepair", GH::Building::BuildText::Label(TEXT("修复"),TEXT("Repair")))];
}

TSharedRef<SWidget> SGHPlanetView::BuildPartBar()
{
    using namespace GH::ChartStyle;
    using GH::Building::EPart;
    const auto WallButton = [this](EGHBuildAction Mode, FName Name, FText Label)
    {
        return SNew(SButton).Tag(Name).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ((ActionMode == EGHBuildAction::Place && Part == EPart::Wall) ||
                ActionMode == EGHBuildAction::Reinforce || ActionMode == EGHBuildAction::DoorFrame) ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan).Text(Label)
            .OnClicked_Lambda([this, Mode] { return ActionMode == Mode ? SelectPart(EPart::Wall) : SelectAction(Mode); });
    };
    return SNew(SHorizontalBox)
        .Visibility_Lambda([this] { return bBuilding && ActionMode != EGHBuildAction::Block ?
            EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
        [
            SNew(SButton).Tag(TEXT("ChooseBuildItem")).ButtonStyle(Button()).TextStyle(Action())
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).ContentPadding(FMargin(9,10))
            .Text_Lambda([this] { return FText::Format(GH::Building::BuildText::Label(TEXT("{0}  ·  换件"),TEXT("{0}  ·  Change")), ActiveTool()); })
            .OnClicked(this,&SGHPlanetView::ToggleBag,GH::Pack::EPage::Building)
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("RotateBuild")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .IsFocusable(false).ButtonColorAndOpacity(Ink)
            .ForegroundColor_Lambda([this]() -> FSlateColor { return RemovesCells() ? Gold : Cyan; })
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
                    Action = JointIndex ? INVTEXT("切到 A") : INVTEXT("切到 B");
                else if (Construction.HasRecipe())
                    Action = FText::Format(INVTEXT("朝向 {0}°"),Construction.Turns * (Part == EPart::Foundation ? 15 : 90));
                else if (ActionMode == EGHBuildAction::Cut) Action = INVTEXT("换形状");
                else if (Part == EPart::Stairs) Action = INVTEXT("换边");
                else if (IsGridTool()) Action = GridModeName();
                else if ((Part == EPart::Wall || Part == EPart::Foundation) && Walker.IsValid())
                    Action = FText::Format(INVTEXT("转 {0}°"), TurnStep(Part));
                else Action = SlotCount(Part) ? INVTEXT("换位") : GH::Building::BuildText::Label(TEXT("旋转"),TEXT("Rotate"));
                return FText::Format(INVTEXT("{0} {1}"),Preferences->Label(EKeys::R),Action);
            })
            .OnClicked_Lambda([this] { return ActionMode == EGHBuildAction::Winch ?
                ControlWinch(EGHBuildAction::Reel) : RotatePart(); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("TurnInPlace")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::Place && Part != EPart::Wall && SlotCount(Part) ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Text_Lambda([this] { return Part == EPart::Post && Walker.IsValid() ?
                FText::Format(INVTEXT("转向 {0}°"), TurnStep(Part)) : INVTEXT("翻面"); })
            .OnClicked_Lambda([this] { return RotatePart(1,true); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag("MaterialSwap").ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return Part == EPart::Module &&
                (ActionMode == EGHBuildAction::Place || ActionMode == EGHBuildAction::MaterialSwap) ?
                    EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Ink).ForegroundColor(Cyan)
            .Text_Lambda([this] { return ActionMode == EGHBuildAction::MaterialSwap ?
                GH::Building::BuildText::Label(TEXT("返回拼装"),TEXT("Resume building")) : GH::Building::BuildText::Label(TEXT("原位换料"),TEXT("Replace material")); })
            .OnClicked_Lambda([this] { return SelectAction(ActionMode == EGHBuildAction::MaterialSwap ?
                EGHBuildAction::Place : EGHBuildAction::MaterialSwap); })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag("ModuleMaterial").ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this] { return ActionMode == EGHBuildAction::MaterialSwap ?
                EVisibility::Visible : EVisibility::Collapsed; })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Gold)
            .Text_Lambda([this] { return FText::Format(GH::Building::BuildText::Label(TEXT("换成 {0}"),TEXT("Use {0}")),GH::Building::BuildText::Material(PartSpec.Material)); })
            .OnClicked_Lambda([this]
            {
                PartSpec.Material = uint8(PartSpec.Material % 9 + 1);
                ClearBuildPreview();
                return FReply::Handled().SetUserFocus(SharedThis(this));
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::Reinforce,"Reinforce",INVTEXT("改石墙"))]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Tag(TEXT("WallMaterial")).ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(6,10))
            .Visibility_Lambda([this]
            {
                const auto* Catalog = ActionMode == EGHBuildAction::Reinforce ? WallOptions() : nullptr;
                return Catalog && Catalog->Entries.Num() > 1 ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .IsFocusable(false).ButtonColorAndOpacity(Panel).ForegroundColor(Gold)
            .Text_Lambda([this]
            {
                const auto* Catalog = WallOptions();
                const auto* Entry = Catalog ? Catalog->Find(WallDefinitionId) : nullptr;
                return Entry ? FText::Format(INVTEXT("换料 · {0}"), FText::FromString(Entry->Label)) : GH::Building::BuildText::Label(TEXT("换料"),TEXT("Replace"));
            })
            .OnClicked_Lambda([this]
            {
                const auto* Catalog = WallOptions();
                if (Catalog && Catalog->Entries.Num() > 1)
                {
                    const auto& Entries = Catalog->Entries;
                    const int32 Current = Entries.IndexOfByPredicate([this](const FGHWallDefinition& Entry)
                        { return Entry.Id == WallDefinitionId; });
                    WallDefinitionId = Entries[(Current + 1) % Entries.Num()].Id;
                    ClearBuildPreview();
                }
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()[WallButton(EGHBuildAction::DoorFrame,"DoorFrame",INVTEXT("改门框"))]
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
