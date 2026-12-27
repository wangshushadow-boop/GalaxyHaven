#include "Inventory/SGHFieldPack.h"
#include "Building/GHBuildText.h"
#include "Inventory/GHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::ChartStyle;

    namespace Detail
    {
        static TSharedRef<STextBlock> Text(const FText& Value, int32 Size, FLinearColor Tint, bool bBold = false)
        {
            return SNew(STextBlock).Text(Value).ColorAndOpacity(Tint)
                .Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular",Size));
        }

        static const FSlateBrush* Surface(bool bInteractive)
        {
            static const FSlateRoundedBoxBrush Tooltip(FLinearColor(FColor(5,22,34,233)),10.f,
                Cyan.CopyWithNewOpacity(.52f),1.f);
            static const FSlateRoundedBoxBrush Menu(FLinearColor(FColor(6,26,39,252)),9.f,
                Cyan.CopyWithNewOpacity(.75f),1.f);
            return bInteractive ? &Menu : &Tooltip;
        }

        static const TCHAR* Kind(EEntry Item)
        {
            if (MaterialIndex(Item) != Inventory::ResourceCount)
                return Item <= EEntry::Copper ? TEXT("基础材料") : TEXT("加工材料");
            if (WearSlot(Item) != INDEX_NONE) return TEXT("穿戴装备");
            switch (HandItem(Item))
            {
            case EGHHeldItem::Sword: return TEXT("近战武器");
            case EGHHeldItem::Bow: return TEXT("弓箭");
            case EGHHeldItem::Firearm: return TEXT("枪械");
            case EGHHeldItem::Empty:
                return Building::BuildText::English() ? TEXT("Tool") : TEXT("工具");
            default: return TEXT("手持工具");
            }
        }

        static FText Description(EEntry Item)
        {
            switch (HandItem(Item))
            {
            case EGHHeldItem::Sword: return INVTEXT("轻点左键连击，长按后松开重劈。右键防御。");
            case EGHHeldItem::Firearm: return INVTEXT("右键瞄准，左键开火。按 R 更换弹匣。");
            case EGHHeldItem::Bow: return INVTEXT("右键瞄准，按住左键蓄力，松开发射。步行时按 R 制箭。");
            default: break;
            }
            switch (Item)
            {
            case EEntry::Soil: return INVTEXT("使用填土铲回填地形，也可作为生产原料。");
            case EEntry::Wood:
            case EEntry::Stone:
            case EEntry::Iron:
            case EEntry::Copper:
            case EEntry::Plank:
            case EEntry::Metal:
            case EEntry::Brick: return Building::BuildText::Label(TEXT("原料可在营地工作台加工成标准方材，存入随身建材仓。"),
                TEXT("Process at the camp workbench to fill your stock inventory."));
            case EEntry::Fill: return INVTEXT("瞄准地形后按左键填土，修补地坑或整平地面。");
            case EEntry::Tunnel: return INVTEXT("自动挖掘地形、破碎落石或局部拆除建筑。长按左键连续作业，松开即停，Shift + 滚轮调整范围。");
            case EEntry::Gun: return INVTEXT("瞄准已放置的零件试射，查看耐久与破坏效果。");
            case EEntry::Chest: return INVTEXT("在身旁建造私人箱子，靠近后按 E 存取材料。");
            case EEntry::Blast: return INVTEXT("选择爆破位置，对范围内的建筑造成伤害。");
            case EEntry::Winch: return INVTEXT("连接绞盘，牵引建筑残件。");
            case EEntry::SurveyPack: return FText::Format(INVTEXT("穿戴后额外获得 {0} 个背包格。卸下前请留足空间。"),BonusCells);
            case EEntry::Pack: return INVTEXT("基础随身背包。换上勘探背包可以扩充容量。");
            case EEntry::Armor: return INVTEXT("穿戴后可减轻训练兽反击和野兽撕咬造成的伤害。");
            default: return INVTEXT("可在角色预览两侧的对应部位穿戴或卸下。");
            }
        }
    }

    void SFieldPack::HidePopup()
    {
        bMenu = false;
        HoveredTile.Reset();
        if (Popup)
        {
            Popup->SetVisibility(EVisibility::Collapsed);
            Popup->SetContent(SNullWidget::NullWidget);
        }
    }

    FReply SFieldPack::ClosePopup()
    {
        HidePopup();
        return FReply::Handled();
    }

    void SFieldPack::ShowPopup(TSharedRef<SWidget> Content, FVector2D Anchor, bool bInteractive)
    {
        bMenu = bInteractive;
        Popup->SetContent(Content);
        Popup->SetVisibility(bMenu ? EVisibility::Visible : EVisibility::HitTestInvisible);
        const auto& Geo = GetCachedGeometry();
        Popup->SlatePrepass(Geo.GetAccumulatedLayoutTransform().GetScale());
        const FVector2D Room(Geo.GetLocalSize());
        const FVector2D Size = Popup->GetDesiredSize();
        FVector2D P = Geo.AbsoluteToLocal(Anchor);
        // 提示卡贴在格子外侧，操作菜单紧邻点击点。两者都用视口坐标，避免跟随背包缩放。
        if (P.X + Size.X + 18. <= Room.X) P.X += 10.;
        else
        {
            if (const auto Tile = HoveredTile.Pin(); !bMenu && Tile)
                P.X = Geo.AbsoluteToLocal(Tile->GetCachedGeometry().LocalToAbsolute(FVector2f(0,0))).X;
            P.X -= Size.X + 10.;
        }
        P.Y -= bMenu ? 12. : Size.Y * .45;
        P = P.ComponentMin(Room - Size - FVector2D(8,8)).ComponentMax(FVector2D(8,8));
        Popup->SetRenderTransform(FSlateRenderTransform(FVector2f(P)));
    }

    void SFieldPack::UpdateHover()
    {
        if (bMenu) return;
        TSharedPtr<SBorder> Tile;
        EEntry Item = EEntry::Empty;
        int32 Index = INDEX_NONE;
        if (!Drag.Active() && Layout().Slots.Num() == Total)
        {
            for (int32 I = 0; I < Total; ++I)
            {
                if (!IsTileVisible(I) || !Tiles[I]->IsHovered() || !Layout().Slots[I].Count) continue;
                Tile = Tiles[I];
                Index = I;
                Item = Layout().Slots[I].Item();
                break;
            }
            if (!Tile && !bChest && Hand->IsHovered())
            {
                Index = HeldSlot();
                if (Index != INDEX_NONE)
                {
                    Tile = Hand;
                    Item = Layout().Slots[Index].Item();
                }
            }
        }
        if (Tile != HoveredTile.Pin())
        {
            HidePopup();
            HoveredTile = Tile;
            HoverSince = FPlatformTime::Seconds();
        }
        if (!Tile || Popup->GetVisibility().IsVisible() || FPlatformTime::Seconds() - HoverSince < .18) return;
        const auto& Geo = Tile->GetCachedGeometry();
        const auto Size = Geo.GetLocalSize();
        const FVector2D Edge = Geo.LocalToAbsolute(FVector2f(Size.X,Size.Y * .5f));
        ShowPopup(ItemInfo(Item,Index), Edge, false);
    }

    TSharedRef<SWidget> SFieldPack::ItemInfo(EEntry Item, int32 Index)
    {
        using Detail::Text;
        auto Rows = SNew(SVerticalBox);
        const bool bWorn = IsWearSlot(Index);
        const bool bHeld = Item == Held();
        auto Header = SNew(SVerticalBox);
        auto Title = Text(Label(Item),15,Light,true);
        Title->SetWrapTextAt(196.f);
        Header->AddSlot().AutoHeight()[Title];
        Header->AddSlot().AutoHeight().Padding(0,3,0,0)
            [Text(FText::FromString(Detail::Kind(Item)),10,Cyan,true)];
        Rows->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(SBorder).BorderImage(Frame()).Padding(6).HAlign(HAlign_Center)[Art(Item,34)]]
            + SHorizontalBox::Slot().Padding(12,0,0,0).VAlign(VAlign_Center)[Header]
        ];
        const auto Stat = [&Rows](const TCHAR* Name, FText Value)
        {
            Rows->AddSlot().AutoHeight().Padding(0,9,0,0)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[Text(FText::FromString(Name),10,Muted)]
                + SHorizontalBox::Slot().AutoWidth()[Text(Value,11,Gold,true)]
            ];
        };
        if (const auto Material = MaterialIndex(Item); Material != Inventory::ResourceCount)
        {
            const auto& Stock = Bag->GetSnapshot();
            Stat(Building::BuildText::English() ? TEXT("Stack") : TEXT("当前堆叠"), FText::AsNumber(Layout().Slots[Index].Count));
            Stat(Building::BuildText::English() ? TEXT("Stock") : TEXT("背包库存"), Stock.Limit(Material) == MAX_int32 ? FText::AsNumber(Stock.Quantity(Material)) :
                FText::Format(INVTEXT("{0} / {1}"),Stock.Quantity(Material),Stock.Limit(Material)));
        }
        else if (WearSlot(Item) != INDEX_NONE) Stat(TEXT("穿戴状态"), bWorn ? INVTEXT("已穿戴") : INVTEXT("未穿戴"));
        else if (IsHandItem(Item))
        {
            Stat(TEXT("手持状态"), bHeld ? INVTEXT("使用中") : INVTEXT("未装备"));
            if (Item == EEntry::Bow) Stat(TEXT("剩余箭矢"),FText::AsNumber(Bag->ArrowCount()));
            if (HandItem(Item) == EGHHeldItem::Firearm) Stat(TEXT("通用备弹"),FText::AsNumber(Bag->AmmoCount()));
        }
        else if (Item == EEntry::Chest)
        {
            if (Bag->HasChest()) Stat(TEXT("建造状态"),INVTEXT("已建造"));
            else Stat(TEXT("建造消耗"),FText::Format(INVTEXT("{0} × {1}"),Label(EEntry::Wood),Bag->ChestCost()));
        }
        Rows->AddSlot().AutoHeight().Padding(0,10)
        [
            SNew(STextBlock).Text(Detail::Description(Item)).WrapTextAt(256).LineHeightPercentage(1.18f)
                .ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",11))
        ];
        FText Hint = INVTEXT("右键查看操作");
        if (const TCHAR* Primary = PrimaryAction(Item,Index))
            Hint = FText::Format(INVTEXT("双击{0}  ·  右键查看操作"),FText::FromString(Primary));
        else if (!OnUse.IsBound() && MaterialIndex(Item) == Inventory::ResourceCount)
            Hint = INVTEXT("返回地表后使用");
        Rows->AddSlot().AutoHeight()
        [SNew(SBorder).BorderImage(Frame()).Padding(9,5)[Text(Hint,10,Cyan,true)]];
        return SNew(SBox).Tag("BagItemInfo").WidthOverride(288)
            [SNew(SBorder).BorderImage(Detail::Surface(false)).Padding(15,13)[Rows]];
    }

    const TCHAR* SFieldPack::PrimaryAction(EEntry Item, int32 Index) const
    {
        if (WearSlot(Item) != INDEX_NONE) return IsWearSlot(Index) ? TEXT("卸下") : TEXT("穿戴");
        if (!OnUse.IsBound()) return nullptr;
        if (Item == Held()) return TEXT("收起");
        if (IsHandItem(Item)) return TEXT("装备");
        if (Item == EEntry::Chest) return Bag->HasChest() ? TEXT("打开箱子") : TEXT("建造箱子");
        if (Item == EEntry::Soil) return TEXT("使用填土铲");
        if (MaterialIndex(Item) != Inventory::ResourceCount) return nullptr;
        return TEXT("使用");
    }

    bool SFieldPack::ValidMenu() const
    {
        return bMenu && ValidSelection(MenuItem,MenuAmount);
    }

    FReply SFieldPack::OpenMenu(EEntry Item, int32 Index, const FPointerEvent& Mouse)
    {
        if (!Bag.IsValid() || !DragValid() || Drag.Active()) return FReply::Handled();
        HidePopup();
        SelectSlot(Index,Item);
        MenuItem = Item;
        MenuAnchor = Mouse.GetScreenSpacePosition();
        MenuAmount = Mouse.IsShiftDown() && Index != INDEX_NONE ?
            Layout().Slots[Index].SelectQuantity(Layout().Slots[Index].Count / 2) : 1;
        ShowPopup(ItemMenu(false),MenuAnchor,true);
        return FReply::Handled().SetUserFocus(InputTarget());
    }

    FReply SFieldPack::UseMenuItem()
    {
        return ValidMenu() ? UseSelected(MenuItem) : ClosePopup();
    }

    FReply SFieldPack::SplitStack()
    {
        if (!ValidMenu() || Selected == INDEX_NONE || Layout().Slots[Selected].Count <= MenuAmount)
            return ClosePopup();
        HidePopup();
        Drag.Carry(Selected, MenuItem, MenuAmount, FSlateApplication::Get().GetCursorPos());
        return FReply::Handled();
    }

    FReply SFieldPack::DropItem(bool bDiscard, bool bConfirm)
    {
        if (!ValidMenu() || !OnUse.IsBound() || bChest || !Layout().IsBagSlot(Selected) || MenuItem == Held() ||
            !CanDrop(MenuItem) || (bDiscard && MaterialIndex(MenuItem) == Inventory::ResourceCount))
            return ClosePopup();
        if (bDiscard && !bConfirm)
        {
            ShowPopup(ItemMenu(true),MenuAnchor,true);
            return FReply::Handled();
        }
        Bag->ServerDrop(Selected,MenuAmount,Version,bDiscard);
        // 等服务端快照刷新时再复核选中项，部分丢弃或请求失败仍保留原选择。
        return ClosePopup();
    }

    TSharedRef<SWidget> QuantityButtons(int32 Count, TAttribute<int32> Current, TFunction<FReply(int64)> Select)
    {
        auto Buttons = SNew(SHorizontalBox);
        const auto Add = [&](FText Name, int32 Value, bool bRelative = false)
        {
            Buttons->AddSlot().Padding(1,0)
            [
                SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonColorAndOpacity(Panel).ContentPadding(FMargin(0,4))
                .OnClicked_Lambda([Select,Current,Value,bRelative] {
                    return Select(bRelative ? int64(Current.Get())+Value : Value);
                })
                [Detail::Text(Name,10,Light)]
            ];
        };
        Add(INVTEXT("－"),-1,true);
        Add(Building::BuildText::Label(TEXT("一份"),TEXT("One")),1);
        Add(Building::BuildText::Label(TEXT("一半"),TEXT("Half")),Count/2);
        Add(Building::BuildText::Label(TEXT("全部"),TEXT("All")),Count);
        Add(INVTEXT("＋"),1,true);
        return Buttons;
    }

    TSharedRef<SWidget> SFieldPack::ItemMenu(bool bConfirm)
    {
        using Detail::Text;
        const int32 Count = Selected == INDEX_NONE ? 1 : Layout().Slots[Selected].Count;
        const bool bMaterial = MaterialIndex(MenuItem) != Inventory::ResourceCount;
        const bool bWorn = IsWearSlot(Selected);
        const bool bHeld = Held() == MenuItem;
        auto Rows = SNew(SVerticalBox);
        auto Title = Text(Label(MenuItem),13,Light,true);
        Title->SetWrapTextAt(152.f);
        Rows->AddSlot().AutoHeight().Padding(6,4,6,8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Art(MenuItem,26)]
            + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(9,0,0,0)[Title]
        ];
        const auto Add = [&Rows](FName ButtonTag, const TCHAR* Name, FLinearColor Tint, FOnClicked Click)
        {
            auto Row = SNew(SButton).Tag(ButtonTag).ButtonStyle(Button()).IsFocusable(false)
                .HAlign(HAlign_Left).ContentPadding(FMargin(12,6)).ButtonColorAndOpacity(Panel)
                .OnClicked(Click)[Text(FText::FromString(Name),11,Tint,true)];
            Rows->AddSlot().AutoHeight().Padding(0,2)[Row];
            return Row;
        };
        if (bConfirm)
        {
            Rows->AddSlot().AutoHeight().Padding(6,4,6,10)
            [Text(FText::Format(INVTEXT("永久废弃 {0} 份？\n此操作无法撤销。"),MenuAmount),11,Alert)];
            Add("CancelDiscard",TEXT("取消"),Light,FOnClicked::CreateSP(this,&SFieldPack::ClosePopup));
            Add("ConfirmDiscard",TEXT("确认废弃"),Alert,FOnClicked::CreateSP(this,&SFieldPack::DropItem,true,true));
        }
        else
        {
            const TCHAR* Primary = PrimaryAction(MenuItem,Selected);
            if (Primary) Add("BagUse",Primary,Cyan,FOnClicked::CreateSP(this,&SFieldPack::UseMenuItem));
            if (Bindings && !bChest && FHotbar::Accepts(MenuItem))
            {
                Add("BagBind",TEXT("绑定快捷栏"),Light,FOnClicked::CreateLambda([this] {
                    if (!ValidMenu()) return ClosePopup();
                    ShowPopup(BindingMenu(),MenuAnchor,true);
                    return FReply::Handled();
                }));
            }
            if (bMaterial && Count > 1)
            {
                Rows->AddSlot().AutoHeight().Padding(5,6,5,4)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                    .Text_Lambda([this,Count] { return FText::Format(INVTEXT("操作数量    {0} / {1}"),MenuAmount,Count); })
                ];
                Rows->AddSlot().AutoHeight().Padding(0,0,0,5)
                [
                    QuantityButtons(Count,TAttribute<int32>::CreateLambda([this]{ return MenuAmount; }),[this](int64 Value) {
                        if (!ValidMenu()) return ClosePopup();
                        MenuAmount = Layout().Slots[Selected].SelectQuantity(Value);
                        return FReply::Handled();
                    })
                ];
                Add("BagSplit",TEXT("拆分"),Light,FOnClicked::CreateSP(this,&SFieldPack::SplitStack))
                    ->SetEnabled(TAttribute<bool>::CreateLambda([this,Count]{ return MenuAmount < Count; }));
            }
            if (OnUse.IsBound() && !bChest && !bWorn && !bHeld && CanDrop(MenuItem))
            {
                Add("BagDrop",TEXT("丢下"),Light,FOnClicked::CreateSP(this,&SFieldPack::DropItem,false,false));
                if (bMaterial)
                    Add("BagDiscard",TEXT("废弃"),Alert,FOnClicked::CreateSP(this,&SFieldPack::DropItem,true,false));
            }
            if (!OnUse.IsBound() && !Primary && (!bMaterial || Count <= 1))
                Rows->AddSlot().AutoHeight().Padding(6,4)[Text(INVTEXT("返回地表后使用"),10,Muted)];
        }
        return SNew(SBox).Tag("BagItemMenu").WidthOverride(226)
            [SNew(SBorder).BorderImage(Detail::Surface(true)).Padding(10)[Rows]];
    }

    TSharedRef<SWidget> SFieldPack::BindingMenu()
    {
        auto GridKeys = SNew(SUniformGridPanel).SlotPadding(FMargin(2));
        for (int32 I = 0; I < FHotbar::Count; ++I)
        {
            const EEntry Previous = Bindings->Get(I).Item;
            auto Icon = SNew(SVerticalBox);
            Icon->AddSlot().AutoHeight().HAlign(HAlign_Center)
                [Detail::Text(FText::AsNumber((I+1)%10),11,Previous == MenuItem ? Cyan : Light,true)];
            if (Previous != EEntry::Empty)
                Icon->AddSlot().AutoHeight().HAlign(HAlign_Center)[Art(Previous,22)];
            GridKeys->AddSlot(I%5,I/5)
            [
                SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
                    .ButtonColorAndOpacity(Panel).ContentPadding(FMargin(3,5))
                    .OnClicked_Lambda([this,I] {
                        if (ValidMenu() && Bindings->BindSlot(I,FBinding{MenuItem},Layout()))
                            Message = FText::Format(INVTEXT("{0} 已绑定到第 {1} 格"),Bindings->Get(I).Name(),I+1);
                        return ClosePopup();
                    })[Icon]
            ];
        }
        return SNew(SBox).WidthOverride(248)
        [
            SNew(SBorder).BorderImage(Detail::Surface(true)).Padding(10)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(4,3,4,8)[Detail::Text(INVTEXT("选择快捷栏位置"),12,Cyan,true)]
                + SVerticalBox::Slot().AutoHeight()[GridKeys]
            ]
        ];
    }
}
