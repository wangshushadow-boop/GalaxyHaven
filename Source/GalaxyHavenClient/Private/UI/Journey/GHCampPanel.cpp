#include "UI/Surface/SGHPlanetView.h"
#include "UI/Journey/GHCampWidgets.h"
#include "UI/Journey/GHWorkPanel.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "UI/GHUIStyle.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    FString Distance(const AGHPlanetCharacter& Character, const AGHFieldStation& Station)
    {
        return FString::Printf(TEXT("%.1f m"),FVector::Dist(Character.GetActorLocation(),Station.GetActorLocation()) / 100.);
    }

    FString MaterialSummary(TConstArrayView<int32> Amounts)
    {
        FString Items;
        for (int32 Item = 0; Item < Amounts.Num(); ++Item)
        {
            if (!Amounts[Item]) continue;
            if (!Items.IsEmpty()) Items += TEXT(" + ");
            Items += FString::Printf(TEXT("%s ×%d"), Inventory::MaterialName(Item), Amounts[Item]);
        }
        return Items;
    }

    static TSharedRef<SWidget> Section(FText Title, TSharedRef<SVerticalBox> Content)
    {
        return SNew(SBorder).BorderImage(Frame()).Padding(14,10)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,4)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",15)).ColorAndOpacity(Cyan).Text(Title)]
            + SVerticalBox::Slot()[Content]
        ];
    }

    using FCampCommands = TArray<A, TInlineAllocator<3>>;
    static TSharedRef<SWidget> Commands(TWeakObjectPtr<UGHJourney> Journal, const FCampCommands& Actions)
    {
        auto Row = SNew(SHorizontalBox);
        for (A Command : Actions)
        {
            const auto Tag = Command == A::Open ? FName(TEXT("CampReconnect")) :
                FName(*(TEXT("Camp") + StaticEnum<A>()->GetNameStringByValue(int64(Command))));
            Row->AddSlot().Padding(3,3)
            [
                SNew(SButton).Tag(Tag).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4,7))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light)
                .Text_Lambda([Journal,Command]{return Journal.IsValid() ? Label(Command,*Journal.Get()) : FText::GetEmpty();})
                .IsEnabled_Lambda([Journal,Command]{ return CanCommand(Journal, Command); })
                .OnClicked_Lambda([Journal,Command]{
                    if (CanCommand(Journal, Command)) Journal->Send(Command);
                    return FReply::Handled();
                })
            ];
        }
        return Row;
    }
}

TSharedRef<SWidget> SGHPlanetView::BuildCampPanel()
{
    using namespace GH::Camp;
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Player->FindComponentByClass<UGHJourney>();
    const TWeakObjectPtr<UGHInventoryComponent> Bag = Player->FindComponentByClass<UGHInventoryComponent>();

    const auto Line = [](auto Text, FLinearColor Color = GH::UIStyle::Light)
    {
        return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).ColorAndOpacity(Color)
            .Text_Lambda(Text);
    };
    const auto Work = MakeShared<FWorkPreview>();
    FCampCommands Harvest;
    for (const auto& Source : GH::Resource::CampSources) Harvest.Add(Source.Action);
    Harvest.Add(A::Open);
    auto Resources = SNew(SVerticalBox)
        + SVerticalBox::Slot().VAlign(VAlign_Center)
        [
            Line([Journal]{
                const auto* Camp = Journal.IsValid() ? Journal->State().Camp.Get() : nullptr;
                if (!IsValid(Camp)) return INVTEXT("请连接公共营地");
                const auto Items = GH::Pack::MaterialEntries();
                TArray<FText> Stock;
                for (const auto& Source : GH::Resource::CampSources)
                    if (Items.IsValidIndex(Source.Item))
                        Stock.Add(FText::Format(INVTEXT("{0}  {1}"), GH::Pack::Label(Items[Source.Item]), Camp->Remaining(Source.Action)));
                return FText::Format(INVTEXT("{0}     下次耗尽 {1} 秒后刷新"), FText::Join(INVTEXT("     "), Stock),
                    GH::Debug::Read(Camp->GetWorld(),EGHParam::ResourceCooldownMs)/1000.);
            })
        ]
        + SVerticalBox::Slot().AutoHeight()[Commands(Journal,Harvest)]
        + SVerticalBox::Slot().VAlign(VAlign_Center)[WorkStatus(Journal, Work)]
        + SVerticalBox::Slot().AutoHeight()[Entries(Journal, A::StartRecipe, Work)]
        + SVerticalBox::Slot().AutoHeight()[WorkControls(Journal, Work)];

    auto Encounter = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[Line([Journal]{return QuestSummary(Journal);},Gold)]
        + SVerticalBox::Slot()[Entries(Journal, A::Accept)]
        + SVerticalBox::Slot().AutoHeight()
        [
            GH::Debug::Enabled() ? Commands(Journal,{A::Hunt,A::Guard,A::MultiHit}) : Commands(Journal,{A::Hunt})
        ]
        + SVerticalBox::Slot().AutoHeight()[Line([Journal]{return EncounterHint(Journal);})]
        + SVerticalBox::Slot().AutoHeight()[Commands(Journal,{A::Loot})]
        + SVerticalBox::Slot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Loot = Journal->State().Loot;
                return Loot.Pending ? FText::Format(INVTEXT("待领 {0} 份    ·    本份{1} ×{2}"),
                    FText::AsNumber(Loot.Pending), FText::FromString(GH::Inventory::MaterialName(Loot.Material)),
                    FText::AsNumber(Loot.Amount)) :
                    INVTEXT("击败后个人领取战利品，交单另领奖励");
            },Muted)
        ];

    auto Workshop = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)
        [
            Line([Bag]{
                if (!Bag.IsValid()) return FText::GetEmpty();
                const auto& Layout = Bag->GetSnapshot().Layout;
                return Layout.BonusSlots() > 0 ?
                    FText::Format(INVTEXT("背包容量 {0} 格    ·    已扩容 {1} 格"), Layout.Capacity(), Layout.BonusSlots()) :
                    FText::Format(INVTEXT("背包容量 {0} 格"), Layout.Capacity());
            })
        ]
        + SVerticalBox::Slot().AutoHeight()[Entries(Journal, A::CraftRecipe)]
        + SVerticalBox::Slot().AutoHeight()
        [Line([]{return INVTEXT("在已接地的水平平台上建造设施");},Muted)]
        + SVerticalBox::Slot()[Entries(Journal, A::BuildMill)];

    auto Shop = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[Entries(Journal, A::Trade)]
        + SVerticalBox::Slot()[Entries(Journal, A::Learn)];

    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(Ink.CopyWithNewOpacity(.52f)).Padding(16).Cursor(EMouseCursor::Default)
        .Visibility_Lambda([this]{return Modes.CampOpen() ? EVisibility::Visible : EVisibility::Collapsed;})
        [
            SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
            [
                SNew(SBox).WidthOverride(850).HeightOverride(650)
                [
                    SNew(SBorder).BorderImage(Frame()).Padding(18,12)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(5,4,5,6)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [SNew(STextBlock).Text(INVTEXT("地表营地")).ColorAndOpacity(Light)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold",20))]
                            + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(18,0)
                            [
                                Line([this,Journal]{
                                    const auto* Camp = Journal.IsValid() ? Journal->State().Camp.Get() : nullptr;
                                    if (!IsValid(Camp) || !Walker.IsValid()) return INVTEXT("尚未连接");
                                    return FText::FromString(Distance(*Walker.Get(),*Camp) +
                                        FString::Printf(TEXT("    ·    %g 米内可交互"),GH::Debug::Read(Camp->GetWorld(),EGHParam::CampReach)/100.));
                                },Cyan)
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
                            [
                                SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))
                                .Text_Lambda([Journal]{
                                    return Journal.IsValid() ? FText::Format(INVTEXT("{0} 星币"),
                                        FText::AsNumber(Journal->State().Wallet.Balance)) : FText::GetEmpty();
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton).Tag("CampClose").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(12,7))
                                .Text_Lambda([this]{return Preferences->Hint(INVTEXT("J / Esc   关闭"),true);}).OnClicked(this,&SGHPlanetView::ToggleCamp)
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,4,6,9)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot()
                            [
                                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                                .ColorAndOpacity(Light).AutoWrapText(true)
                                .Text_Lambda([Bag]
                                {
                                    if (!Bag.IsValid()) return FText::GetEmpty();
                                    const auto Held = Bag->GetSnapshot().Layout.Materials();
                                    if (!Held) return INVTEXT("正在同步材料");
                                    const auto Items = MaterialSummary(MakeArrayView(Held->data(), GH::Inventory::MaterialCount()));
                                    return Items.IsEmpty() ? INVTEXT("暂无随身材料") : FText::FromString(Items);
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                Line([this,Journal]{
                                    return Walker.IsValid() && Journal.IsValid() ?
                                        Vitals(*Walker.Get(),Journal->State()) : FText::GetEmpty();
                                })
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,0,6,5)[StockBench(Journal,Bag)]
                        + SVerticalBox::Slot().FillHeight(1.18f)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("采集与加工"),Resources)]
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("协作委托"),Encounter)]
                        ]
                        + SVerticalBox::Slot()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("装备与建造"),Workshop)]
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("商店与技能"),Shop)]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,8,6,4)
                        [
                            Line([Journal]{
                                return Journal.IsValid() ? ReplyText(*Journal.Get()) : INVTEXT("正在同步营地信息");
                            },Gold)
                        ]
                    ]
                ]
            ]
        ];
}
