#include "UI/Journey/GHCampWidgets.h"
#include "UI/GHUIStyle.h"
#include "Economy/GHCommerce.h"
#include "Galaxy/GHTransitRules.h"
#include "Home/GHHome.h"
#include "Inventory/GHInventoryComponent.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include <initializer_list>

namespace GH::Camp
{
    using namespace UIStyle;
    using TradeAction = EGHCommerceAction;
    using FarmAction = EGHFarmAction;

    // 绑定玩家实际看到的整行报价。区域收购量表示余量，每次只交一份。
    static FGHCommerceRequest OrderIntent(const FGHMarketEntry& Row, int64 Now)
    {
        FGHCommerceRequest Intent;
        Intent.Id = Row.Id;
        Intent.Material = Row.Material;
        Intent.ExpiresAt = Row.ExpiresAt;
        Intent.UnitPrice = Row.UnitPrice;
        Intent.Quantity = Row.bRegional ? 1 : Row.Quantity;
        Intent.Delivery = Row.Delivery;
        Intent.Action = Row.ActionAt(Now);
        return Intent;
    }

    class SCampCommerce final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCampCommerce) {}
        SLATE_END_ARGS()

        void Construct(const FArguments&, TWeakObjectPtr<UGHCommerceComponent> Owner, const FGHActorIntent& InActor, bool bHome)
        {
            Trade = Owner;
            Actor = InActor;
            Bag = Trade->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
            Session = Trade->GetOwner()->FindComponentByClass<UGHPlayerSession>();
            ChildSlot
            [
                SNew(SBorder).BorderImage(Frame()).Padding(16,12)
                .IsEnabled_Lambda([this]{ return Trade.IsValid() && !Trade->IsWaiting(); })
                [bHome ? FarmPanel() : MarketPanel()]
            ];
        }

        virtual void Tick(const FGeometry&, double, float) override
        {
            if (!Trade.IsValid() || !Actor.Resolve(Trade->GetOwner())) return;
            if (Orders && Version != Trade->Revision)
            {
                Version = Trade->Revision;
                const float Offset = Orders->GetScrollOffset();
                Orders->ClearChildren();
                NextArrival = 0;
                for (const auto& Row : Trade->Entries)
                {
                    Orders->AddSlot().Padding(0,3)[OrderRow(Row)];
                    if (Row.Incoming() && !Row.bArrived && (!NextArrival || Row.ArrivesAt < NextArrival))
                        NextArrival = Row.ArrivesAt;
                }
                if (Trade->Entries.IsEmpty())
                    Orders->AddSlot().Padding(0,12)[MakeCaption(INVTEXT("暂无收购需求或玩家挂单"),12,Muted)];
                Orders->SetScrollOffset(Offset);
            }
            // 倒计时只触发刷新。必须等专服持久化到站并回传后，才能显示到站、允许签收。
            if (NextArrival && !Trade->IsWaiting() && Trade->Now() >= NextArrival)
            {
                NextArrival = 0;
                Trade->Request({});
            }
            if (FarmStatus && Session.IsValid())
            {
                const int64 Now = Trade->Now();
                const auto& State = Session->State();
                if (Now == ShownTime && Version == State.Revision) return;
                ShownTime = Now;
                Version = State.Revision;
                FarmStatus->SetText(FText::FromString(State.Production.Farm.Describe(Now)));
            }
        }

    private:
        TWeakObjectPtr<UGHCommerceComponent> Trade;
        FGHActorIntent Actor;
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TWeakObjectPtr<UGHPlayerSession> Session;
        TSharedPtr<STextBlock> FarmStatus;
        TSharedPtr<SScrollBox> Orders;
        int64 ShownTime = 0;
        int64 NextArrival = 0;
        int32 Version = INDEX_NONE;

        auto Sender() const
        {
            return [Weak = Trade, Viewer = Actor](FGHCommerceRequest Intent)
            {
                if (Weak.IsValid() && Viewer.Resolve(Weak->GetOwner())) Weak->Request(Intent);
                return FReply::Handled();
            };
        }

        bool CanManage() const
        {
            const auto* Owner = Trade.IsValid() ? Trade->GetOwner() : nullptr;
            return Owner && Home::Allowed(*Owner, EGHHomeRight::Manage);
        }

        TSharedRef<SWidget> FarmPanel()
        {
            auto Rows = SNew(SVerticalBox);
            Rows->AddSlot().AutoHeight()[MakeCaption(INVTEXT("家园经营    ·    农田与养殖栏"),16,Cyan)];
            Rows->AddSlot().AutoHeight().Padding(0,10)
            [
                SNew(STextBlock).ColorAndOpacity(Gold).AutoWrapText(true).Text_Lambda([this]
                {
                    if (!CanManage()) return INVTEXT("仅家园主人可以管理生产。");
                    if (!Bag.IsValid() || !Bag->HasChest()) return INVTEXT("按 I 建造私人箱子，靠近后按 E 存入生产材料。");
                    const auto Items = Inventory::MaterialSummary(Bag->GetSnapshot().Chest);
                    return Items.IsEmpty() ? INVTEXT("私人箱子为空，按 E 存入生产材料。") :
                        FText::FromString(TEXT("私人箱子    ") + Items);
                })
            ];
            Rows->AddSlot().AutoHeight().Padding(0,6)
            [
                SAssignNew(FarmStatus,STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",13))
                .ColorAndOpacity(Light).AutoWrapText(true)
            ];
            const auto Group = [&](std::initializer_list<FarmAction> Actions)
            {
                const auto Buttons = SNew(SHorizontalBox).IsEnabled_Lambda([this]{
                    return CanManage() && Trade->FarmTerms.HirePrice > 0;
                });
                for (const auto Op : Actions)
                {
                    const auto ButtonTag = FName(*(TEXT("Farm") + StaticEnum<FarmAction>()->GetNameStringByValue(int64(Op))));
                    const auto Label = TAttribute<FText>::CreateLambda([Weak = Trade,Op]{
                        if (!Weak.IsValid() || !Weak->FarmTerms.HirePrice) return INVTEXT("同步中…");
                        return FText::FromString(Weak->FarmTerms.Label(Op));
                    });
                    Buttons->AddSlot().Padding(2,3)
                    [
                        ActionButton(ButtonTag, Label, [Weak = Trade, Send = Sender(), Op]
                        {
                            if (!Weak.IsValid() || !Weak->FarmTerms.HirePrice) return FReply::Handled();
                            FGHCommerceRequest Intent;
                            Intent.Action = TradeAction::Farm;
                            Intent.FarmAction = Op;
                            Intent.FarmTerms = Weak->FarmTerms;
                            return Send(Intent);
                        })
                    ];
                }
                Rows->AddSlot().AutoHeight()[Buttons];
            };
            Group({FarmAction::BuildField, FarmAction::Sow, FarmAction::Harvest});
            Group({FarmAction::BuildPen, FarmAction::Feed, FarmAction::CollectEggs});
            Group({FarmAction::Hire, FarmAction::Dismiss});
            Rows->AddSlot().AutoHeight().Padding(0,10)
            [
                MakeCaption(INVTEXT("在商店购买谷种。播种前把原料放入箱子，收获后可用谷物喂养。\n从箱子取出谷物，在服务站加工面粉。雇工后由农工代办公共工单。\n前往主星或资源星出售。"),12,Muted,false)
            ];
            return SNew(SScrollBox) + SScrollBox::Slot()[Rows];
        }

        TSharedRef<SWidget> MarketPanel()
        {
            const auto Draft = MakeShared<FGHCommerceRequest>();
            Draft->Action = TradeAction::List;
            Draft->Material = 0;
            Draft->Quantity = Draft->UnitPrice = 1;
            const auto Number = [Draft](FName InputTag, int32 FGHCommerceRequest::*Field, int32 Maximum)
            {
                return SNew(SSpinBox<int32>).Tag(InputTag).MinValue(1).MaxValue(Maximum).Delta(1)
                    .MinDesiredWidth(82).Justification(ETextJustify::Center).BroadcastValueChangesPerKey(true)
                    .Value_Lambda([Draft,Field]{ return Draft.Get().*Field; })
                    .OnValueChanged_Lambda([Draft,Field](int32 Next){ Draft.Get().*Field = Next; });
            };
            const auto Item = TAttribute<FText>::CreateLambda([Weak = Bag, Draft]
            {
                const int32 Held = Weak.IsValid() ? Weak->GetSnapshot().Quantity(Draft->Material) : 0;
                return FText::Format(INVTEXT("{0}    持有 {1}   ›"), FText::FromString(Inventory::MaterialName(Draft->Material)), Held);
            });
            const auto List = ActionButton("MarketList", TAttribute<FText>::CreateLambda([Draft]{
                return FText::Format(INVTEXT("挂售    共 {0} 星币"), int64(Draft->Quantity) * Draft->UnitPrice);
            }), [Draft, Send = Sender()]{ return Send(*Draft); }, Cyan);
            List->SetEnabled(TAttribute<bool>::CreateLambda([Weak = Bag, Draft]{
                return Weak.IsValid() && Weak->GetSnapshot().Quantity(Draft->Material) >= Draft->Quantity;
            }));

            return SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().VAlign(VAlign_Center)[MakeCaption(INVTEXT("星际市场    ·    本站收购与玩家挂单"),16,Cyan)]
                    + SHorizontalBox::Slot().AutoWidth()[ActionButton("MarketRefresh", INVTEXT("刷新报价"), [Send = Sender()]{ return Send({}); })]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,8)
                [
                    MakeCaption(FText::Format(INVTEXT("点击切换材料。整单托管 {0} 小时，最多挂售 {1} 单。原站自提或撤单，售出后各站可收款。\n托运到本站每单最多 {2} 件，限 {3} 单。余货留站并占用原额度，站点关闭后主星代领。"),
                        Commerce::ListingHours, Commerce::SellerLimit, Transit::Hold, Commerce::ShipmentLimit),12,Muted,false)
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,4,0,12)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()[ActionButton("MarketItem", Item, [Draft]{
                        Draft->Material = (Draft->Material + 1) % FMath::Max(1,Inventory::MaterialCount());
                        Draft->Quantity = 1;
                        return FReply::Handled();
                    })]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10,0)[MakeCaption(INVTEXT("数量"))]
                    + SHorizontalBox::Slot().AutoWidth()[Number("MarketQuantity", &FGHCommerceRequest::Quantity, Commerce::MaxQuantity)]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10,0)[MakeCaption(INVTEXT("单价"))]
                    + SHorizontalBox::Slot().AutoWidth()[Number("MarketPrice", &FGHCommerceRequest::UnitPrice, Commerce::MaxUnitPrice)]
                    + SHorizontalBox::Slot().Padding(12,0,0,0)[List]
                ]
                + SVerticalBox::Slot().AutoHeight()[Divider()]
                + SVerticalBox::Slot().Padding(0,8)[SAssignNew(Orders,SScrollBox)];
        }

        TSharedRef<SWidget> OrderRow(FGHMarketEntry Row) const
        {
            const auto& Terms = Row.Delivery;
            auto Summary = Terms.Pending ?
                FString::Printf(TEXT("待领余货 #%lld    %s ×%d    提货站 %s"),
                    Row.Id, Inventory::MaterialName(Row.Material), Terms.Pending, *Terms.Destination) :
                Row.bRegional ?
                FString::Printf(TEXT("本站收购    %s    每份 %d 星币    还收 %d 份"), Inventory::MaterialName(Row.Material), Row.UnitPrice, Row.Quantity) :
                FString::Printf(TEXT("%s #%lld    %s ×%d    货款 %lld 星币"), Row.Incoming() ? TEXT("我的托运") :
                    Row.bMine ? TEXT("我的挂单") : TEXT("玩家挂单"),
                    Row.Id, Inventory::MaterialName(Row.Material), Row.Quantity, int64(Row.Quantity) * Row.UnitPrice);
            if (!Terms.Pending && Row.Incoming()) Summary += FString::Printf(TEXT("\n%s → %s    运费 %d 星币已付"),
                *Terms.Origin, *Terms.Destination, Terms.Fee);
            else if (!Terms.Pending && !Row.bSold && !Row.bRegional)
            {
                if (Terms.Fee)
                    Summary += FString::Printf(TEXT("\n%s → %s    运费 %d 星币    约 %d 秒"),
                        *Terms.Origin, *Terms.Destination, Terms.Fee, Terms.Seconds);
                else Summary += FString::Printf(TEXT("    提货站 %s"), Row.bMine ? *Terms.Destination : *Terms.Origin);
            }
            const auto Quote = [Weak = Trade, Row]{ return Weak.IsValid() ? OrderIntent(Row, Weak->Now()) : FGHCommerceRequest{}; };
            const auto Label = TAttribute<FText>::CreateLambda([Quote,Row]{
                switch (Quote().Action)
                {
                case TradeAction::SellRegional: return INVTEXT("出售一份");
                case TradeAction::Buy: return INVTEXT("整单购买");
                case TradeAction::Ship: return FText::Format(INVTEXT("购买并托运 · {0} 星币"),
                    int64(Row.Quantity) * Row.UnitPrice + Row.Delivery.Fee);
                case TradeAction::Receive: return INVTEXT("签收货物");
                case TradeAction::Pickup: return INVTEXT("领取余货");
                case TradeAction::Cancel: return INVTEXT("撤单取回");
                case TradeAction::Claim: return Row.bSold ? INVTEXT("领取货款") : INVTEXT("取回货物");
                default:
                    if (Row.Incoming()) return Row.bAvailable ? INVTEXT("等待到站") : INVTEXT("请到目的站");
                    return !Row.bRegional && !Row.bAvailable ? INVTEXT("请到提货站") : INVTEXT("不可成交");
                }
            });
            auto Submit = ActionButton(FName(*FString::Printf(TEXT("MarketOrder%lld"),Row.Id)), Label,
                [Weak = Trade, Send = Sender(), Quote, Shown = Version]{
                    const auto Intent = Quote();
                    if (Intent.Action != TradeAction::Refresh && Weak.IsValid() && Shown == Weak->Revision) return Send(Intent);
                    return FReply::Handled();
                });
            Submit->SetEnabled(TAttribute<bool>::CreateLambda([Quote]{return Quote().Action != TradeAction::Refresh;}));
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)[MakeCaption(FText::FromString(Summary),12,Light,false)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10,0)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).Text_Lambda([Weak = Trade,Row]{
                        if (Row.Delivery.Pending) return INVTEXT("站内保管");
                        if (Row.bSold && Row.bMine) return INVTEXT("已售出");
                        const int64 End = Row.Incoming() ? Row.ArrivesAt : Row.ExpiresAt;
                        const int64 Left = Weak.IsValid() ? End - Weak->Now() : 0;
                        if (Row.Incoming() && Row.bArrived) return INVTEXT("已到站");
                        if (Row.Incoming() && Left <= 0) return INVTEXT("确认到站中");
                        if (Row.bExpired || Left <= 0) return INVTEXT("已到期");
                        return FText::FromString(FString::Printf(TEXT("%02lld:%02lld:%02lld"),Left / 3600,Left / 60 % 60,Left % 60));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth()[Submit];
        }
    };

    TSharedRef<SWidget> CommercePanel(TWeakObjectPtr<UGHCommerceComponent> Trade, const FGHActorIntent& Actor, bool bHome)
    {
        if (!Trade.IsValid()) return SNullWidget::NullWidget;
        return SNew(SCampCommerce, Trade, Actor, bHome);
    }
}
