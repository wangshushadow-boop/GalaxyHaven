#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/GHItemControls.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/Building/GHBuildText.h"
#include "UI/Inventory/GHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/GHUIStyle.h"
#include "UI/GHUILayout.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/LayoutUtils.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::UIStyle;

    namespace Detail
    {
        // 与窗口同样在布局阶段缩放，菜单按点击点定位，提示卡跟随当前格子。
        class SItemPopup final : public SCompoundWidget
        {
        public:
            SLATE_BEGIN_ARGS(SItemPopup) {}
            SLATE_END_ARGS()

            void Construct(const FArguments&, TSharedRef<SWidget> Content, FVector2D InPoint, TWeakPtr<SBorder> InTile)
            {
                Point = InPoint;
                Tile = InTile;
                SetVisibility(EVisibility::SelfHitTestInvisible);
                ChildSlot[Content];
            }

            FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

            void OnArrangeChildren(const FGeometry& Geo, FArrangedChildren& Children) const override
            {
                const FVector2D Margin(8,8);
                const FVector2D Limit = FVector2D(Geo.GetLocalSize()) - Margin;
                const auto& Body = ChildSlot.GetWidget();
                const FVector2D Size = Body->GetDesiredSize();
                const double Scale = FMath::Min(1.,UI::FitScale(Limit - Margin, Size));
                if (Scale <= 0.) return;

                const FVector2D Extent = Size * Scale;
                FVector2D Origin = Point - FVector2D(0,12);
                double Left = Origin.X;
                if (const auto Cell = Tile.Pin())
                {
                    const auto& CellGeo = Cell->GetTickSpaceGeometry();
                    const auto& Layer = GetTickSpaceGeometry();
                    const FVector2f Edge(CellGeo.GetLocalSize());
                    Left = Layer.AbsoluteToLocal(CellGeo.LocalToAbsolute(FVector2f::ZeroVector)).X;
                    Origin = Layer.AbsoluteToLocal(CellGeo.LocalToAbsolute(FVector2f(Edge.X,Edge.Y * .5f)));
                    Origin.Y -= Extent.Y * .45;
                }
                Origin.X += 10.;
                const FSlateRect Anchor(FVector2D(Left - 10.,Origin.Y),Origin);
                const FVector2D Position = ComputePopupFitInRect(Anchor,FSlateRect(Origin,Origin + Extent),
                    Orient_Horizontal,FSlateRect(Margin,Limit));
                Children.AddWidget(Geo.MakeChild(Body,Size,FSlateLayoutTransform(float(Scale),FVector2f(Position))));
            }

        private:
            FVector2D Point;
            TWeakPtr<SBorder> Tile;
        };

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
                return Building::BuildText::English() ? TEXT("Material") : TEXT("材料");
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
            if (Item == EEntry::Soil) return INVTEXT("使用填土铲回填地形，也可作为生产原料。");
            if (MaterialIndex(Item) != Inventory::ResourceCount)
                return Building::BuildText::Label(TEXT("同种材料可堆叠。靠近私人箱子可存取，在营地工作台可查看配方。"),
                    TEXT("Stack matching materials, store them in your chest or check camp recipes."));
            if (WearSlot(Item) == BackSlot)
                return INVTEXT("在装备页双击换装。容量变小时，扩展格里的物品会移回空位。空间不足时保留原装备。");
            if (WearSlot(Item) == WearSlot(EWearSlot::Armor))
                return INVTEXT("穿戴后可减轻训练兽反击和野兽撕咬造成的伤害。");
            switch (Item)
            {
            case EEntry::Fill: return INVTEXT("瞄准地形后按左键填土，修补地坑或整平地面。");
            case EEntry::Tunnel: return INVTEXT("自动挖掘地形、破碎落石或局部拆除建筑。长按左键连续作业，松开即停，Shift + 滚轮调整范围。");
            case EEntry::Gun: return INVTEXT("瞄准已放置的零件试射，查看耐久与破坏效果。");
            case EEntry::Chest: return INVTEXT("在身旁建造私人箱子，靠近后按 E 存取材料。");
            case EEntry::Blast: return INVTEXT("选择爆破位置，对范围内的建筑造成伤害。");
            case EEntry::Winch: return INVTEXT("连接绞盘，牵引建筑残件。");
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

    void SFieldPack::ShowPopup(TSharedRef<SWidget> Content, bool bInteractive)
    {
        bMenu = bInteractive;
        Popup->SetContent(SNew(Detail::SItemPopup,Content,MenuAnchor,HoveredTile));
        Popup->SetVisibility(bMenu ? EVisibility::SelfHitTestInvisible : EVisibility::HitTestInvisible);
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
        ShowPopup(ItemInfo(Item,Index),false);
    }

    TSharedRef<SWidget> SFieldPack::ItemInfo(EEntry Item, int32 Index)
    {
        auto Rows = SNew(SVerticalBox);
        const bool bWorn = IsWearSlot(Index);
        const bool bHeld = Item == Held();
        auto Header = SNew(SVerticalBox);
        auto Title = MakeCaption(Label(Item),15,Light);
        Title->SetWrapTextAt(196.f);
        Header->AddSlot().AutoHeight()[Title];
        Header->AddSlot().AutoHeight().Padding(0,3,0,0)
            [MakeCaption(FText::FromString(Detail::Kind(Item)),10,Cyan)];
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
                + SHorizontalBox::Slot()[MakeCaption(FText::FromString(Name),10,Muted,false)]
                + SHorizontalBox::Slot().AutoWidth()[MakeCaption(Value,11,Gold)]
            ];
        };
        if (const auto Material = MaterialIndex(Item); Material != Inventory::ResourceCount)
        {
            const auto& Stock = Bag->GetSnapshot();
            Stat(Building::BuildText::English() ? TEXT("Stack") : TEXT("当前堆叠"), FText::AsNumber(Layout().Slots[Index].Count));
            Stat(Building::BuildText::English() ? TEXT("Stock") : TEXT("背包库存"), Stock.Limit(Material) == MAX_int32 ? FText::AsNumber(Stock.Quantity(Material)) :
                FText::Format(INVTEXT("{0} / {1}"),Stock.Quantity(Material),Stock.Limit(Material)));
        }
        else if (const auto* Definition = FindItem(Item); Definition && Definition->IsWearable())
        {
            Stat(TEXT("穿戴状态"), bWorn ? INVTEXT("已穿戴") : INVTEXT("未穿戴"));
            if (Definition->Slot == EWearSlot::Pack)
                Stat(TEXT("穿戴后容量"), FText::Format(INVTEXT("{0} 格（+{1}）"),
                    Cells + Definition->ExtraSlots, Definition->ExtraSlots));
        }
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
        // 说明中的玩法键跟随改键。下方的双击、右键菜单是 Slate 的固定手势。
        const FText Description = Detail::Description(Item);
        Rows->AddSlot().AutoHeight().Padding(0,10)
        [
            SNew(STextBlock).Text(Preferences.IsValid() ? Preferences->Hint(Description,true) : Description)
                .WrapTextAt(256).LineHeightPercentage(1.18f)
                .ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",11))
        ];
        FText Hint = INVTEXT("右键查看操作");
        if (const TCHAR* Primary = PrimaryAction(Item,Index))
            Hint = FText::Format(INVTEXT("双击{0}  ·  右键查看操作"),FText::FromString(Primary));
        else if (!OnUse.IsBound() && MaterialIndex(Item) == Inventory::ResourceCount)
            Hint = INVTEXT("返回地表后使用");
        Rows->AddSlot().AutoHeight()
        [SNew(SBorder).BorderImage(Frame()).Padding(9,5)[MakeCaption(Hint,10,Cyan)]];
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
        MenuAnchor = GetTickSpaceGeometry().AbsoluteToLocal(Mouse.GetScreenSpacePosition());
        MenuAmount = Mouse.IsShiftDown() && Index != INDEX_NONE ?
            Layout().Slots[Index].SelectQuantity(Layout().Slots[Index].Count / 2) : 1;
        ShowPopup(ItemMenu(false),true);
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
            ShowPopup(ItemMenu(true),true);
            return FReply::Handled();
        }
        Bag->ServerDrop(Selected,MenuAmount,Version,bDiscard);
        // 等服务端快照刷新时再复核选中项，部分丢弃或请求失败仍保留原选择。
        return ClosePopup();
    }

    TSharedRef<SWidget> SFieldPack::ItemMenu(bool bConfirm)
    {
        const int32 Count = Selected == INDEX_NONE ? 1 : Layout().Slots[Selected].Count;
        const bool bMaterial = MaterialIndex(MenuItem) != Inventory::ResourceCount;
        const bool bWorn = IsWearSlot(Selected);
        const bool bHeld = Held() == MenuItem;
        auto Rows = SNew(SVerticalBox);
        auto Title = MakeCaption(Label(MenuItem),13,Light);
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
                .OnClicked(Click)[MakeCaption(FText::FromString(Name),11,Tint)];
            Rows->AddSlot().AutoHeight().Padding(0,2)[Row];
            return Row;
        };
        if (bConfirm)
        {
            Rows->AddSlot().AutoHeight().Padding(6,4,6,10)
            [MakeCaption(FText::Format(INVTEXT("永久废弃 {0} 份？\n此操作无法撤销。"),MenuAmount),11,Alert,false)];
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
                    ShowPopup(BindingMenu(),true);
                    return FReply::Handled();
                }));
            }
            if (bMaterial && Count > 1)
            {
                Rows->AddSlot().AutoHeight().Padding(0,0,0,5)
                [
                    QuantityPicker(Layout().Slots[Selected], TAttribute<int32>::CreateLambda([this]{ return MenuAmount; }),
                        [this](int32 Value) {
                            if (ValidMenu()) MenuAmount = Value;
                            else HidePopup();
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
                Rows->AddSlot().AutoHeight().Padding(6,4)[MakeCaption(INVTEXT("返回地表后使用"),10,Muted,false)];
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
            Icon->AddSlot().AutoHeight()
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly).HAlign(HAlign_Center)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Previous == MenuItem ? Cyan : Light)
                    .Text(this,&SFieldPack::HotbarLabel,I)]
            ];
            if (Previous != EEntry::Empty)
                Icon->AddSlot().AutoHeight().HAlign(HAlign_Center)[Art(Previous,22)];
            GridKeys->AddSlot(I%5,I/5)
            [
                SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Fill)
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
                + SVerticalBox::Slot().AutoHeight().Padding(4,3,4,8)[MakeCaption(INVTEXT("选择快捷栏位置"),12,Cyan)]
                + SVerticalBox::Slot().AutoHeight()[GridKeys]
            ]
        ];
    }
}
