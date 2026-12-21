#include "Inventory/SGHFieldPack.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/SGHPlanetView.h"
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
            case EGHHeldItem::Empty: return PartFor(Item).IsSet() ? TEXT("建筑构件") : TEXT("建造工具");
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
            if (PartFor(Item).IsSet()) return INVTEXT("双击进入放置预览，滚轮旋转，左键放置。也可以拖到场景中放置一次。");
            switch (Item)
            {
            case EEntry::Wood: return INVTEXT("用于搭建木结构、建造私人箱子，也可在锯木厂加工成木板。");
            case EEntry::Soil: return INVTEXT("使用填土铲回填地形，也可作为生产原料。");
            case EEntry::Stone: return INVTEXT("可铺设石材积木，或用于加固墙体。");
            case EEntry::Iron:
            case EEntry::Copper: return INVTEXT("可铺设矿石积木，也可送往营地加工。");
            case EEntry::Plank:
            case EEntry::Metal: return INVTEXT("制作勘探背包的原料，可在营地交易。");
            case EEntry::Brick: return INVTEXT("用于建造生产设施和加固墙体。");
            case EEntry::Fill: return INVTEXT("瞄准地形后按左键填土，修补地坑或整平地面。");
            case EEntry::Tunnel: return INVTEXT("自动挖掘地形、破碎落石或局部拆除建筑。长按左键连续作业，松开即停，Shift + 滚轮调整范围。");
            case EEntry::Gun: return INVTEXT("瞄准静态积木试射，检查积木的受损和破坏效果。");
            case EEntry::Chest: return INVTEXT("在身旁建造私人箱子，靠近后按 E 存取材料。");
            case EEntry::Cut: return INVTEXT("在现有墙体上选区开洞，留出门窗位置。");
            case EEntry::Patch: return INVTEXT("选中墙体缺口，修补损坏的墙格。");
            case EEntry::Grid: return INVTEXT("在墙面上选择要操作的格子。");
            case EEntry::Blast: return INVTEXT("选择爆破位置，对范围内的墙格造成伤害。");
            case EEntry::Winch: return INVTEXT("连接绞盘，牵引脱落的墙体或建筑残件。");
            case EEntry::Block: return INVTEXT("在地基上铺设积木，按 C 切换材质。");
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
        if (Source == INDEX_NONE && (!View || !View->PressedEntry) && Layout().Slots.Num() == Total)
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
            if (!Tile && !bChest)
                for (const auto& Pair : Templates)
                    if (Pair.Value->IsHovered()) { Tile = Pair.Value; Item = Pair.Key; break; }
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
            if (View && View->Hotbar && MaterialForEntry(Item))
            {
                const auto Choice = View->Hotbar->Selection(Item);
                const auto Name = Choice.Spec.Shape == EGHShape::None ?
                    Building::BuildText::Label(TEXT("单格积木"),TEXT("Block")) : Choice.Name();
                Stat(Building::BuildText::English() ? TEXT("Shape") : TEXT("当前形状"), Name);
                if (Choice.Spec.Shape != EGHShape::None)
                    Stat(Building::BuildText::English() ? TEXT("Cost") : TEXT("每件"),ModulePrice(Choice.Spec,1));
            }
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
        else if (!View && MaterialIndex(Item) == Inventory::ResourceCount)
            Hint = INVTEXT("返回地表后使用");
        if (View && MaterialForEntry(Item))
            Hint = Building::BuildText::Label(TEXT("左上角选形状，拖出放置或绑定"),TEXT("Choose a shape, then drag to place or bind"));
        Rows->AddSlot().AutoHeight()
        [SNew(SBorder).BorderImage(Frame()).Padding(9,5)[Text(Hint,10,Cyan,true)]];
        return SNew(SBox).Tag("BagItemInfo").WidthOverride(288)
            [SNew(SBorder).BorderImage(Detail::Surface(false)).Padding(15,13)[Rows]];
    }

    const TCHAR* SFieldPack::PrimaryAction(EEntry Item, int32 Index) const
    {
        if (WearSlot(Item) != INDEX_NONE) return IsWearSlot(Index) ? TEXT("卸下") : TEXT("穿戴");
        if (!View) return nullptr;
        if (Item == Held()) return TEXT("收起");
        if (IsHandItem(Item)) return TEXT("装备");
        if (Item == EEntry::Chest) return Bag->HasChest() ? TEXT("打开箱子") : TEXT("建造箱子");
        if (PartFor(Item).IsSet()) return TEXT("预览放置");
        if (Item == EEntry::Soil) return TEXT("使用填土铲");
        if (MaterialIndex(Item) != Inventory::ResourceCount) return MaterialForEntry(Item) ? TEXT("预览放置") : nullptr;
        return TEXT("使用");
    }

    bool SFieldPack::ValidMenu() const
    {
        return bMenu && ValidSelection(MenuItem,MenuAmount);
    }

    FReply SFieldPack::OpenMenu(EEntry Item, int32 Index, const FPointerEvent& Mouse)
    {
        if (!Bag.IsValid() || !DragValid() || Source != INDEX_NONE) return FReply::Handled();
        HidePopup();
        SelectSlot(Index,Item);
        MenuItem = Item;
        MenuAnchor = Mouse.GetScreenSpacePosition();
        const int32 Count = Index == INDEX_NONE ? 1 : Layout().Slots[Index].Count;
        MenuAmount = Mouse.IsShiftDown() ? FMath::Max(1,Count / 2) : 1;
        ShowPopup(ItemMenu(false),MenuAnchor,true);
        return FReply::Handled().SetUserFocus(View ? View->AsShared() : AsShared());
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
        Source = Selected;
        Amount = MenuAmount;
        bPartial = bCarrying = true;
        Start = Pointer = FSlateApplication::Get().GetCursorPos();
        return FReply::Handled();
    }

    FReply SFieldPack::DropItem(bool bDiscard, bool bConfirm)
    {
        if (!ValidMenu() || !View || bChest || !Layout().IsBagSlot(Selected) || MenuItem == Held() ||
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
            if (View && View->Hotbar && !bChest && FHotbar::Accepts(MenuItem))
            {
                Add("BagBind",TEXT("绑定快捷栏"),Light,FOnClicked::CreateLambda([this] {
                    if (!ValidMenu()) return ClosePopup();
                    ShowPopup(BindingMenu(),MenuAnchor,true);
                    return FReply::Handled();
                }));
            }
            if (View && !bChest && MaterialForEntry(MenuItem))
                Add("ChooseShape",TEXT("选择形状"),Cyan,FOnClicked::CreateLambda([this] {
                    if (!ValidMenu()) return ClosePopup();
                    ShowPopup(ShapeMenu(MenuItem),MenuAnchor,true);
                    return FReply::Handled();
                }));
            if (bMaterial && Count > 1)
            {
                Rows->AddSlot().AutoHeight().Padding(5,6,5,4)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                    .Text_Lambda([this,Count] { return FText::Format(INVTEXT("操作数量    {0} / {1}"),MenuAmount,Count); })
                ];
                auto Amounts = SNew(SHorizontalBox);
                const auto AmountButton = [this,Count,&Amounts](const TCHAR* Name, int32 Value, bool bRelative = false)
                {
                    Amounts->AddSlot().Padding(1,0)
                    [
                        SNew(SButton).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
                            .ButtonColorAndOpacity(Panel).ContentPadding(FMargin(0,4))
                            .OnClicked_Lambda([this,Count,Value,bRelative] {
                                MenuAmount = bRelative ? int32(FMath::Clamp<int64>(int64(MenuAmount)+Value,1,Count)) : Value;
                                return FReply::Handled();
                            })
                            [Detail::Text(FText::FromString(Name),10,Light)]
                    ];
                };
                AmountButton(TEXT("－"),-1,true);
                AmountButton(TEXT("一份"),1);
                AmountButton(TEXT("一半"),Count/2);
                AmountButton(TEXT("全部"),Count);
                AmountButton(TEXT("＋"),1,true);
                Rows->AddSlot().AutoHeight().Padding(0,0,0,5)[Amounts];
                Add("BagSplit",TEXT("拆分"),Light,FOnClicked::CreateSP(this,&SFieldPack::SplitStack))
                    ->SetEnabled(TAttribute<bool>::CreateLambda([this,Count]{ return MenuAmount < Count; }));
            }
            if (View && !bChest && !bWorn && !bHeld && CanDrop(MenuItem))
            {
                Add("BagDrop",TEXT("丢下"),Light,FOnClicked::CreateSP(this,&SFieldPack::DropItem,false,false));
                if (bMaterial)
                    Add("BagDiscard",TEXT("废弃"),Alert,FOnClicked::CreateSP(this,&SFieldPack::DropItem,true,false));
            }
            if (!View && !Primary && (!bMaterial || Count <= 1))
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
            const EEntry Previous = View->Hotbar->At(I);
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
                        if (ValidMenu() && View->Hotbar && View->Hotbar->BindSlot(I,MenuItem))
                            Message = FText::Format(INVTEXT("{0} 已绑定到第 {1} 格"),View->Hotbar->Get(I).Name(),I+1);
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
