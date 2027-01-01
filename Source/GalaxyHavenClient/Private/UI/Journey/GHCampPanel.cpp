#include "UI/GHResultText.h"
#include "UI/Journey/SGHCampPanel.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Journey/GHCampView.h"
#include "Debug/GHDebug.h"
#include "Economy/GHCommerce.h"
#include "UI/Coop/GHCoopPanel.h"
#include "Journey/GHJourneyPlans.h"
#include "Engine/World.h"
#include "UI/GHUIStyle.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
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

    using FCampCommands = TArray<A, TInlineAllocator<3>>;
    static TSharedRef<SWidget> Commands(TWeakObjectPtr<UGHJourney> Journal, const FCampCommands& Actions)
    {
        auto Row = SNew(SHorizontalBox);
        for (A Command : Actions)
        {
            const auto Tag = Command == A::Open ? FName(TEXT("CampReconnect")) :
                FName(*(TEXT("Camp") + StaticEnum<A>()->GetNameStringByValue(int64(Command))));
            const auto Enabled = [Journal,Command]{ return CanCommand(Journal, Command); };
            Row->AddSlot().Padding(3,3)
            [
                SNew(SButton).Tag(Tag).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4,7))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light)
                .Text_Lambda([Journal,Command]{return Journal.IsValid() ? Label(Command,*Journal.Get()) : FText::GetEmpty();})
                .IsEnabled_Lambda(Enabled)
                .OnClicked_Lambda([Journal,Command,Enabled]{
                    if (Enabled()) Journal->Send(Command);
                    return FReply::Handled();
                })
            ];
        }
        return Row;
    }
}

void SGHCampPanel::Construct(const FArguments& Args)
{
    Player = Args._Player;
    Preferences = Args._Preferences;
    Walker = Args._Walker;
    IsOpen = Args._IsOpen;
    OnClose = Args._OnClose;

    using namespace GH::Camp;
    using namespace GH::UIStyle;
    ChildSlot
    [
        Build()
    ];
}

TSharedRef<SWidget> SGHCampPanel::Build()
{
    using namespace GH::Camp;
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Player->FindComponentByClass<UGHJourney>();
    const TWeakObjectPtr<UGHInventoryComponent> Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    const auto Role = GH::Planet::Role(*Player->GetWorld());
    const bool bHome = GH::Planet::IsHome(Role);
    const bool bHub = Role == EGHPlanetRole::Hub;

    const auto Line = [](auto Text, FLinearColor Color = GH::UIStyle::Light)
    {
        return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).ColorAndOpacity(Color)
            .Text_Lambda(Text);
    };
    auto Resources = SNew(SVerticalBox);
    if (Role == EGHPlanetRole::TestHome)
    {
        FCampCommands Harvest;
        for (const auto& Source : GH::Resource::CampSources) Harvest.Add(Source.Action);
        Harvest.Add(A::Open);
        Resources->AddSlot().VAlign(VAlign_Center)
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
        ];
        Resources->AddSlot().AutoHeight()[Commands(Journal, Harvest)];
    }
    else
    {
        Resources->AddSlot().AutoHeight().Padding(0,2,0,6)
        [
            Line([this,bHub,bHome,Journal]{
                if (bHome) return INVTEXT("仅家园主人能放置箱子、建厂与操作工单。\n在星港按 M 选择中央主星 C 免费返程。");
                if (Service == EGHHubService::Guide && Journal.IsValid())
                {
                    const auto& Task = Journal->State().Quest.Get(GH::Quests::FirstVoyage);
                    if (Task.Settled()) return Preferences->Hint(INVTEXT("旅程顺利！前往技能区学习疾步，按 L 施放。"),true);
                    if (Task.Stage == EGHQuest::Ready) return INVTEXT("在任务中心交单领取奖励，木材可以保留。");
                    if (Task.Stage == EGHQuest::Active) return Preferences->Hint(INVTEXT("星港按 M 乘免费航班去资源星。\n在野外使用钻机伐木，再返回这里交单。"),true);
                }
                return Preferences->Hint(bHub ? INVTEXT("星港按 M 选星，免费乘航班前往资源星。\n建议先接取「第一次远行」，也可直接出发。") :
                    INVTEXT("野外用钻机伐木，前往训练场召唤讨伐目标。\n在星港按 M 选择中央主星 C 免费返程。"),true);
            },Gold)
        ];
    }
    AddWorkOrders(Resources.Get(), Journal);

    auto Encounter = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[Line([Journal]{return QuestSummary(Journal);},Gold)]
        + SVerticalBox::Slot()[Entries(Journal, A::Accept)];
    if (GH::Journey::StationAllows(Role, A::Hunt))
        Encounter->AddSlot().AutoHeight()[GH::Debug::Enabled() ?
            Commands(Journal,{A::Hunt,A::Guard,A::MultiHit}) : Commands(Journal,{A::Hunt})];
    Encounter->AddSlot().AutoHeight()[Line([Journal]{return EncounterHint(Journal);})];
    Encounter->AddSlot().AutoHeight()[Commands(Journal,{A::Loot})];
    Encounter->AddSlot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Loot = Journal->State().Loot;
                const FText Source = Loot.HomeId.IsEmpty() ? INVTEXT("战利品") : FText::FromString(Loot.HomeId);
                return Loot.Pending ? FText::Format(INVTEXT("待领 {0} 份    ·    {1}    {2} ×{3}"),
                    FText::AsNumber(Loot.Pending), Source,
                    FText::FromString(GH::Inventory::MaterialName(Loot.Material)), FText::AsNumber(Loot.Amount)) :
                    INVTEXT("击败后个人领取战利品，交单另领奖励");
            },Muted)
        ];

    auto Workshop = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Log = Journal->State().Quest;
                return FText::FromString(FString::Printf(TEXT("熟练度    探索 %d    讨伐 %d    制造 %d"),
                    Log.Proficiency(EGHQuestKind::Gather), Log.Proficiency(EGHQuestKind::Defeat),
                    Log.Proficiency(EGHQuestKind::Craft)));
            },Gold)
        ]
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
        + SVerticalBox::Slot().AutoHeight()[Entries(Journal, A::CraftRecipe)];
    if (bHome)
    {
        Workshop->AddSlot().AutoHeight()[Line([]{return INVTEXT("在已接地的水平平台上建造设施");},Muted)];
        Workshop->AddSlot()[Entries(Journal, A::BuildMill)];
    }
    else
    {
        Workshop->AddSlot().AutoHeight().Padding(0,8,0,3)[Line([this,bHub]{
            return bHub ? Preferences->Hint(INVTEXT("技能中心    ·    学会疾步后按 L 施放"),true) :
                INVTEXT("技能    ·    前往 C 学习新技能");
        },Cyan)];
        Workshop->AddSlot()[Entries(Journal, A::Learn)];
    }

    auto Shop = SNew(SVerticalBox);
    Shop->AddSlot().AutoHeight()[Entries(Journal, A::Trade)];
    if (Role == EGHPlanetRole::TestHome) Shop->AddSlot()[Entries(Journal, A::Learn)];

    const auto Section = [this](EGHHubService Service, FText Title, TSharedRef<SVerticalBox> Content)
    {
        return SNew(SBorder).BorderImage(Frame()).Padding(14,10)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,4)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",15)).Text(Title)
                .ColorAndOpacity_Lambda([this,Service]() -> FSlateColor {
                    const auto Focus = this->Service == EGHHubService::Guide ? EGHHubService::Quests : this->Service;
                    return Focus != EGHHubService::None && Focus == Service ? Gold : Cyan;
                })
            ]
            + SVerticalBox::Slot()[Content]
        ];
    };
    const auto Services = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(6,0,6,5)
        [SNew(SBox).Visibility(bHome ? EVisibility::Visible : EVisibility::Collapsed)[StockBench(Journal,Bag)]]
        + SVerticalBox::Slot().FillHeight(1.18f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().Padding(4)[Section(EGHHubService::None, Role == EGHPlanetRole::TestHome ? INVTEXT("采集与加工") : INVTEXT("出行与加工"),Resources)]
            + SHorizontalBox::Slot().Padding(4)[Section(EGHHubService::Quests, INVTEXT("任务中心"),Encounter)]
        ]
        + SVerticalBox::Slot()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().Padding(4)[Section(EGHHubService::Skills, bHome ? INVTEXT("装备与建造") : INVTEXT("装备与技能"),Workshop)]
            + SHorizontalBox::Slot().Padding(4)[Section(EGHHubService::Shop, Role == EGHPlanetRole::TestHome ? INVTEXT("商店与技能") : INVTEXT("商店 · 每批收支"),Shop)]
        ];
    const TWeakObjectPtr<UGHCommerceComponent> Trade = Role == EGHPlanetRole::TestHome ? nullptr :
        Player->FindComponentByClass<UGHCommerceComponent>();
    const auto Switch = ActionButton("CampCommerce", TAttribute<FText>::CreateLambda([this,bHome]{
        if (Page == EPage::Commerce) return INVTEXT("返回服务站");
        return bHome ? INVTEXT("家园经营") : INVTEXT("星际市场");
    }), [this,Trade]{
        Page = Page == EPage::Commerce ? EPage::Services : EPage::Commerce;
        if (Page == EPage::Commerce && Trade.IsValid()) Trade->Request({});
        return FReply::Handled();
    }, Cyan);
    if (!Trade.IsValid()) Switch->SetVisibility(EVisibility::Collapsed);
    const TWeakObjectPtr<UGHCoopComponent> Coop = bHome ? nullptr : Player->FindComponentByClass<UGHCoopComponent>();
    const auto Group = ActionButton("CampCoop", TAttribute<FText>::CreateLambda([this]{
        return Page == EPage::Coop ? INVTEXT("返回服务站") : INVTEXT("银河协作");
    }), [this,Coop]{
        Page = Page == EPage::Coop ? EPage::Services : EPage::Coop;
        if (Page == EPage::Coop && Coop.IsValid()) Coop->Request({Coop->Current});
        return FReply::Handled();
    }, Gold);
    if (!Coop.IsValid()) Group->SetVisibility(EVisibility::Collapsed);

    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(Ink.CopyWithNewOpacity(.52f)).Padding(16).Cursor(EMouseCursor::Default)
        .Visibility_Lambda([this]{return IsOpen() ? EVisibility::Visible : EVisibility::Collapsed;})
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
                            [
                                SNew(STextBlock).Tag("CampTitle").Font(FCoreStyle::GetDefaultFontStyle("Bold",20)).ColorAndOpacity(Light)
                                .Text_Lambda([this,bHub] {
                                    if (Service != EGHHubService::None) return GH::Camp::Title(Service);
                                    return bHub ? INVTEXT("中央主星 · 公共服务站") : INVTEXT("地表服务站");
                                })
                            ]
                            + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(18,0)
                            [
                                Line([this,Journal]{
                                    const auto* Camp = Journal.IsValid() ? Journal->State().Camp.Get() : nullptr;
                                    if (!IsValid(Camp) || !Walker()) return INVTEXT("尚未连接");
                                    if (AGHFieldStation::StationAt(*Camp->GetWorld(), EGHStationSite::Training) &&
                                        AGHFieldStation::AtTraining(*Walker()))
                                        return INVTEXT("训练场    ·    交易、领货与交单请回服务站");
                                    return FText::FromString(Distance(*Walker(),*Camp) +
                                        FString::Printf(TEXT("    ·    %g 米内可交互"),Camp->ReachCm()/100.));
                                },Cyan)
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
                            [
                                SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))
                                .Text_Lambda([Journal]{
                                    if (!Journal.IsValid()) return FText::GetEmpty();
                                    const auto& Wallet = Journal->State().Wallet;
                                    if (!Wallet.RentGoal) return INVTEXT("正在同步钱包");
                                    return FText::Format(INVTEXT("{0} 星币  ·  首租目标 {1}"),
                                        FText::AsNumber(Wallet.Balance), FText::AsNumber(Wallet.RentGoal));
                                })
                                .ToolTipText_Lambda([Journal]{
                                    if (!Journal.IsValid()) return FText::GetEmpty();
                                    const auto& Wallet = Journal->State().Wallet;
                                    const auto Time = [](int64 Ms)
                                    {
                                        return Ms < 0 ? FString(TEXT("未达成")) :
                                            FString::Printf(TEXT("%lld 分 %02lld 秒"), Ms / 60000, Ms / 1000 % 60);
                                    };
                                    return FText::FromString(FString::Printf(
                                        TEXT("累计在线时长\n首笔收入    %s\n学会首个技能    %s\n首次攒够租金    %s"),
                                        *Time(Wallet.FirstIncomeMs), *Time(Wallet.FirstSkillMs), *Time(Wallet.FirstRentMs)));
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton).Tag("CampClose").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(12,7))
                                .Text_Lambda([this]{return Preferences->Hint(INVTEXT("J / Esc   关闭"),true);}).OnClicked(OnClose)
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
                                    const auto Items = GH::Inventory::MaterialSummary(MakeArrayView(Held->data(), GH::Inventory::MaterialCount()));
                                    return Items.IsEmpty() ? INVTEXT("暂无随身材料") : FText::FromString(Items);
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                Line([this,Journal]{
                                    return Walker() && Journal.IsValid() ?
                                        Vitals(*Walker(),Journal->State()) : FText::GetEmpty();
                                })
                            ]
                        ]
                        + SVerticalBox::Slot()
                        [
                            SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]{return int32(Page);})
                            + SWidgetSwitcher::Slot()[Services]
                            + SWidgetSwitcher::Slot()[CommercePanel(Trade, bHome)]
                            + SWidgetSwitcher::Slot()[GH::Coop::CoopPanel(Coop)]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,6,6,2)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().VAlign(VAlign_Center)
                            [
                                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                                .ColorAndOpacity(Gold).AutoWrapText(true).Text_Lambda([this,Journal,Trade,Coop]{
                                    if (Page == EPage::Coop && Coop.IsValid())
                                        return Coop->IsWaiting() ? INVTEXT("正在同步协作进度…") :
                                        Coop->Result == EGHResult::Success ? Coop->Feedback : UI::ResultText(Coop->Result);
                                    if (Page == EPage::Commerce && Trade.IsValid())
                                        return Trade->IsWaiting() ? INVTEXT("正在与服务站同步…") : Trade->Feedback;
                                    return Journal.IsValid() ? ReplyText(*Journal.Get()) : INVTEXT("正在同步营地信息");
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)[Group]
                            + SHorizontalBox::Slot().AutoWidth()[Switch]
                        ]
                    ]
                ]
            ]
        ];
}
