#include "Inventory/GHFieldPack.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/SGHSuitPreview.h"
#include "Galaxy/SGHMovableWindow.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Images/SImage.h"
#include "ImageUtils.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/SGHItemArt.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::ChartStyle;

    // 新模板只出现在建造页，不占背包格，也不参与材料交易。
    using Building::EPart;
    struct FPartChoice
    {
        EEntry Item;
        EPart Kind;
        const TCHAR* Tag = nullptr;
        const TCHAR* Name = nullptr;
    };
    static constexpr FPartChoice Parts[] = {
        {EEntry::Foundation, EPart::Foundation},
        {EEntry::Wall, EPart::Wall},
        {EEntry::Post, EPart::Post},
        {EEntry::Beam, EPart::Beam},
        {EEntry::Roof, EPart::Roof},
        {EEntry::Deck, EPart::Deck, TEXT("Deck"), TEXT("整楼板")},
        {EEntry::StairDeck, EPart::StairDeck, TEXT("StairDeck"), TEXT("楼梯口板")},
        {EEntry::Stairs, EPart::Stairs, TEXT("Stairs"), TEXT("楼梯")},
        {EEntry::Fence, EPart::Fence, TEXT("Fence"), TEXT("防御墙")},
        {EEntry::Decor, EPart::Decor, TEXT("Decor"), TEXT("摆件")}
    };

    static const FPartChoice* FindPart(EEntry Item)
    {
        for (const auto& Choice : Parts)
            if (Choice.Item == Item) return &Choice;
        return nullptr;
    }

    TOptional<EPart> PartFor(EEntry Item)
    {
        if (const auto* Choice = FindPart(Item)) return Choice->Kind;
        return {};
    }

    EEntry EntryFor(EPart Part)
    {
        for (const auto& Choice : Parts)
            if (Choice.Kind == Part) return Choice.Item;
        return EEntry::Empty;
    }

    bool CatalogTemplate(EEntry Item)
    {
        const auto* Choice = FindPart(Item);
        return Choice && Choice->Tag;
    }

    bool Draggable(EEntry Item)
    {
        return Item <= EEntry::Copper || FindPart(Item);
    }

    struct FSlotInfo
    {
        const TCHAR* Tag;
        const TCHAR* Name;
    };

    static constexpr FSlotInfo Slots[] = {
        {TEXT("Foundation"),TEXT("地基")}, {TEXT("Wall"),TEXT("墙壁")},
        {TEXT("Post"),TEXT("立柱")}, {TEXT("Beam"),TEXT("横梁")},
        {TEXT("Roof"),TEXT("屋顶")}, {TEXT("Dismantle"),TEXT("拆除")},
        {TEXT("CutWall"),TEXT("开洞")}, {TEXT("PatchWall"),TEXT("补墙")},
        {TEXT("GridWall"),TEXT("墙格")}, {TEXT("Blast"),TEXT("爆破")},
        {TEXT("Winch"),TEXT("绞盘")}, {TEXT("Block"),TEXT("积木")},
        {TEXT("PackDig"),TEXT("挖掘镐")}, {TEXT("PackFill"),TEXT("填土铲")},
        {TEXT("PackTunnel"),TEXT("钻机")}, {TEXT("PackGun"),TEXT("试射枪")},
        {TEXT("PackEmpty"),TEXT("空手")}, {TEXT("PackChest"),TEXT("私人箱子")},
        {TEXT("Helmet"),TEXT("头盔")}, {TEXT("Armor"),TEXT("护甲")},
        {TEXT("Gloves"),TEXT("手套")}, {TEXT("Guards"),TEXT("护腿")},
        {TEXT("Pendant"),TEXT("饰品")}, {TEXT("Backpack"),TEXT("背包")},
        {TEXT("Shield"),TEXT("护盾")}, {TEXT("Boots"),TEXT("靴子")}
    };
    static_assert(UE_ARRAY_COUNT(Slots) == int32(EEntry::Boots) - int32(EEntry::Foundation) + 1);

    FText Label(EEntry Entry)
    {
        if (const auto* Definition = FindItem(Entry))
            return FText::FromString(Definition->Label);
        if (const auto* Choice = FindPart(Entry); Choice && Choice->Name)
            return FText::FromString(Choice->Name);
        if (Entry >= EEntry::Foundation && Entry <= EEntry::Boots)
            return FText::FromString(Slots[int32(Entry)-int32(EEntry::Foundation)].Name);
        return FText::Format(INVTEXT("未知物品 {0}"),int32(Entry));
    }

    static TSharedRef<STextBlock> Caption(const TCHAR* Text, int32 Size, FLinearColor Tint)
    {
        return SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(Tint)
            .Font(FCoreStyle::GetDefaultFontStyle("Bold",Size));
    }

    static const FSlateBrush* Card(bool bSelected = false)
    {
        static const FSlateRoundedBoxBrush Normal(FLinearColor(FColor(8,35,49)),7.f,FLinearColor(FColor(59,124,144)),1.f);
        static const FSlateRoundedBoxBrush Active(FLinearColor(FColor(11,63,70)),7.f,Cyan,2.f);
        return bSelected ? &Active : &Normal;
    }

    static const FSlateBrush* Shell()
    {
        static const FSlateRoundedBoxBrush Brush(FLinearColor(FColor(3,21,34,250)),12.f,Cyan,1.25f);
        return &Brush;
    }

    static TSharedRef<SWidget> Divider()
    {
        return SNew(SBox).HeightOverride(1)
            [SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(Cyan.CopyWithNewOpacity(.55f))];
    }

    TSharedRef<SWidget> MakePack(TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* View)
    {
        return SNew(SFieldPack,Inventory,View);
    }

    void SFieldPack::Construct(const FArguments& Args,TWeakObjectPtr<UGHInventoryComponent> Inventory,SGHPlanetView* Surface)
    {
        Bag = Inventory;
        View = Surface;
        OnClose = Args._OnClose;
        if (View) View->PackWidget = SharedThis(this);
        // 两个入口共用图集，只采样无文字的美术区域。物品、数量和装备均由实时快照绘制。
        static TWeakObjectPtr<UTexture2D> Shared;
        if (!Shared.IsValid())
            Shared = FImageUtils::ImportFileAsTexture2D(FPaths::ProjectContentDir()/TEXT("GalaxyHaven/Inventory/PackAtlas.png"));
        Atlas.Reset(Shared.Get());
        Icons.SetNum(int32(EEntry::SurveyPack)+3);
        const auto Region = [this](int32 Id,float X,float Y,float W,float H)
        {
            if (!Atlas.IsValid()) return;
            auto& Brush = Icons[Id];
            Brush.SetResourceObject(Atlas.Get());
            Brush.DrawAs = ESlateBrushDrawType::Image;
            Brush.ImageSize = FVector2f(W,H);
            Brush.SetUVRegion(FBox2f({X/1024,Y/1536},{(X+W)/1024,(Y+H)/1536}));
        };
        Region(Icons.Num()-1,96,38,62,36);
        Region(Icons.Num()-2,303,99,413,608);
        for (int32 Index = 0; Index < Wearables; ++Index)
            Region(int32(EEntry::Helmet)+Index,Index < 4 ? 151 : 758,118 + 148.3f*(Index%4),116,93);
        for (int32 I = 0; I < 5; ++I) Region(I,117+137.2f*I,869,109,63);
        for (int32 I = 0; I < 3; ++I) Region(int32(EEntry::Fill)+I,257+137.2f*I,975,109,84);
        for (int32 I = 0; I < 4; ++I) Region(int32(EEntry::Foundation)+I,394+137.2f*I,1080,109,84);
        Region(int32(EEntry::Roof),117,1187,109,84);
        ChildSlot[SAssignNew(Window,SGHMovableWindow).TitleHeight(43).Right(View != nullptr)[BuildWindow()]];
        FillGrid();
    }

    TSharedRef<SWidget> SFieldPack::Art(EEntry Item,float Size)
    {
        // 穿戴变体沿用对应装备位的图标，勘探背包保留独立图标。
        const int32 Slot = WearSlot(Item);
        const int32 Index = Slot != INDEX_NONE && Item != EEntry::SurveyPack
            ? int32(EEntry::Helmet) + Slot - Cells : int32(Item);
        // 图集末尾两项用于面板装饰，新增道具走独立图标。
        if (CatalogTemplate(Item) || Index >= Icons.Num()-2)
            return SNew(SItemArt,TAttribute<EEntry>(Item),Size);
        const auto& Icon = Icons[Index];
        if (Icon.GetResourceObject())
            return SNew(SBox).WidthOverride(Size*1.24f).HeightOverride(Size)
                [SNew(SImage).Image(&Icon).ColorAndOpacity(Index == int32(Item) ? FLinearColor::White : Cyan)
                    .Visibility(EVisibility::HitTestInvisible)];
        return SNew(SItemArt,TAttribute<EEntry>(Item),Size);
    }

    TSharedRef<SWidget> SFieldPack::BuildIcon(EEntry Item)
    {
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Art(Item,27)]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Caption(*Label(Item).ToString(),10,Cyan)];
    }

    TSharedRef<SWidget> SFieldPack::MakeTile(int32 Index)
    {
        const bool bWear = IsWearSlot(Index);
        const auto Cell = Layout().Slots[Index];
        const auto Item = bWear && !Cell.Count ? EEntry(int32(EEntry::Helmet)+Index-Cells) : Cell.Item();
        const auto Material = MaterialIndex(Item);
        const bool bMaterial = Material != Inventory::ResourceCount;
        FString TileTag = FString::Printf(TEXT("BagCell%d"),Index);
        if (bWear) TileTag = FString::Printf(TEXT("WearSlot%d"),Index-Cells);
        else if (bMaterial)
        {
            if (Layout().Slots.IndexOfByPredicate([Item](const FGHBagSlot& Other){return Other.Item()==Item;}) == Index)
                TileTag = FString::Printf(TEXT("PackResource%d"),int32(Material));
        }
        else if (Item == EEntry::Sword) TileTag = TEXT("PackSword");
        else if (Item == EEntry::Bow) TileTag = TEXT("PackBow");
        else if (Item == EEntry::SurveyPack) TileTag = TEXT("SurveyPack");
        else if (Cell.Count && Item >= EEntry::Foundation && Item <= EEntry::Boots)
            TileTag = Slots[int32(Item)-int32(EEntry::Foundation)].Tag;
        else if (Cell.Count) TileTag = FString::Printf(TEXT("PackEntry%u"), uint32(Item));
        auto Content = SNew(SOverlay);
        if (!bWear && Cell.Count && ((Item >= EEntry::Foundation && Item <= EEntry::Block) || Item == EEntry::Chest))
            Content->AddSlot()[BuildIcon(Item)];
        else if (Cell.Count || bWear)
        {
            Content->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,0,0,bWear ? 16 : 0)
            [
                SNew(SBox).RenderOpacity(Cell.Count ? 1.f : .19f)
                [Art(Item,bWear ? 39.f : (bMaterial ? 36.f : 40.f))]
            ];
            if (bWear)
                Content->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Bottom)
                [Caption(*Label(Item).ToString(),11,Cell.Count ? Light : Muted)];
            if (bMaterial)
                Content->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(0,0,3,0)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1.5,1.5))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                    .Text_Lambda([this,Index,Cell] {
                        const int32 LeftCount = Cell.Count - (Index == Source && bPartial ? Amount : 0);
                        return FText::AsNumber(LeftCount);
                    })
                ];
        }
        if (View && !bWear && Cell.Count && !FHotbar::Accepts(Item))
            Content->SetRenderOpacity(.52f);
        auto Tile = SAssignNew(Tiles[Index],SBorder).Tag(FName(*TileTag)).Padding(2)
            .Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this,Index,Item,Cell]
            {
                const bool bFocus = Tiles[Index] && Tiles[Index]->IsHovered();
                return Card(bFocus || Source == Index || Selected == Index || Hover == Index || (Cell.Count && Item == Held()));
            })
            .OnMouseButtonDown_Lambda([this,Index](const FGeometry&,const FPointerEvent& Mouse){ return Begin(Index,Mouse); })
            [Content];
        return Tile;
    }

    bool SFieldPack::Matches(EEntry Item) const
    {
        switch (Tab)
        {
        case EPage::Materials: return MaterialIndex(Item) != Inventory::ResourceCount;
        case EPage::Tools: return IsHandItem(Item);
        case EPage::Equipment: return WearSlot(Item) != INDEX_NONE || HandItem(Item) == EGHHeldItem::Sword ||
            HandItem(Item) == EGHHeldItem::Firearm || Item == EEntry::Bow;
        case EPage::Building: return (Item >= EEntry::Foundation && Item <= EEntry::Block) || Item == EEntry::Chest;
        default: return true;
        }
    }

    void SFieldPack::FillGrid()
    {
        Version = Layout().Version;
        Grid->ClearChildren();
        Left->ClearChildren();
        Right->ClearChildren();
        for (auto& Tile : Tiles) Tile.Reset();
        if (Layout().Slots.Num() != Total) return;
        for (int32 I = 0; I < Wearables; ++I)
            (I < 4 ? Left : Right)->AddSlot().FillHeight(1).Padding(0,3)
            [MakeTile(Cells+I)];
        int32 N = 0;
        const auto Add = [&](int32 I)
        {
            Grid->AddSlot(N%6,N/6)[MakeTile(I)];
            ++N;
        };
        const int32 Capacity = Layout().Capacity();
        for (int32 I = 0; I < Capacity; ++I)
            if (Matches(Layout().Slots[BagSlot(I)].Item())) Add(BagSlot(I));
        if (Tab == EPage::Building && View)
        {
            Grid->AddSlot(N%6,N/6)
            [
                SNew(SButton).Tag("BlueprintOpen").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).Text(INVTEXT("蓝图"))
                .ToolTipText(INVTEXT("记录、保存建筑或按本局原址重建"))
                .OnClicked_Lambda([this] { return DismissSplit() ? FReply::Handled() : View->OpenBlueprints(); })
            ];
            ++N;
            for (const auto& Choice : Parts)
            {
                if (!Choice.Tag) continue;
                Grid->AddSlot(N%6,N/6)
                [
                    SNew(SBorder).Tag(FName(Choice.Tag)).Cursor(EMouseCursor::Hand).Padding(1)
                    .BorderImage_Lambda([this,Item=Choice.Item] { return Card(View->PressedEntry == Item); })
                    .ToolTipText(INVTEXT("单击选择，拖到快捷栏绑定，或拖到场景放置一次"))
                    .OnMouseButtonDown_Lambda([this,Item=Choice.Item](const FGeometry&,const FPointerEvent& Mouse)
                    {
                        if (DismissSplit()) return FReply::Handled();
                        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return View->UseEntry(Item);
                        return View->PressEntry(Item,Mouse);
                    })
                    [BuildIcon(Choice.Item)]
                ];
                ++N;
            }
        }
        // 分类只筛选视图，空格仍对应同一组真实格子，绝不移动被隐藏的物品。
        if (Tab != EPage::All)
            for (int32 I = 0; I < Capacity && N < Capacity; ++I)
                if (!Layout().Slots[BagSlot(I)].Count) Add(BagSlot(I));
        while (N < Capacity)
        {
            Grid->AddSlot(N%6,N/6)[SNew(SBorder).BorderImage(Card()).RenderOpacity(.24f)];
            ++N;
        }
    }

    FText SFieldPack::Hint() const
    {
        if (View && View->Hotbar && View->Hotbar->IsTarget())
            return View->Hotbar->CanDropHere() ? INVTEXT("松开绑定到快捷栏") :
                INVTEXT("×  无法绑定，请选择手持物品、构件或建造工具");
        if (Bag.IsValid() && !Bag->DropFeedback.IsEmpty()) return Bag->DropFeedback;
        if (!Message.IsEmpty()) return Message;
        if (View && !View->PackNotice().IsEmpty()) return View->PackNotice();
        if (bCarrying && Source != INDEX_NONE) return INVTEXT("点空格放下    ·    滚轮微调    ·    右键取消");
        if (bChest) return Bag.IsValid() ? Bag->GetTransferFeedback() : FText::GetEmpty();
        if (bPartial) return INVTEXT("滚轮微调数量    ·    空格放下    ·    右键取消");
        if (Source != INDEX_NONE) return INVTEXT("拖到格子换位    ·    同类叠加    ·    右键取消");
        int32 Index = Selected;
        for (int32 I = 0; I < Total; ++I)
            if (Tiles[I] && Tiles[I]->IsHovered()) { Index = I; break; }
        if (!View) return INVTEXT("拖动换位    Shift 取半    Ctrl 取一    地表使用");
        if (Index == INDEX_NONE && Tab != EPage::Building) return INVTEXT("仅限手持物品、构件和建造工具");
        if (Tab == EPage::Building && Selected == INDEX_NONE && Index == INDEX_NONE)
            return INVTEXT("左键选构件   ·   滚轮转向   ·   再点左键放置");
        if (!Layout().Slots.IsValidIndex(Index)) return INVTEXT("右键使用    Shift 取半    Ctrl 取一    X 收起");
        const auto& Slot = Layout().Slots[Index];
        if (!Slot.Count) return INVTEXT("右键使用    Shift 取半    Ctrl 取一    X 收起");
        const auto Item = Slot.Item();
        if (Item == EEntry::Dismantle) return INVTEXT("单击拆除或拖到快捷栏    ·    Y 敲击柱脚接头");
        if (Item == EEntry::Chest)
        {
            if (Bag->HasChest()) return INVTEXT("私人箱子    靠近后按 E 打开");
            const int32 Cost = Bag->ChestCost();
            const FText Wood = Label(EEntry::Wood);
            if (Bag->GetSnapshot().Quantity(Inventory::Wood) < Cost)
                return FText::Format(INVTEXT("建造箱子需要 {0} 份{1}"),Cost,Wood);
            if (!Bag->GetTransferFeedback().IsEmpty())
                return FText::Format(INVTEXT("{0} 份{1}    {2}"),Cost,Wood,Bag->GetTransferFeedback());
            return FText::Format(INVTEXT("私人箱子    单击消耗 {0} {1}，在身旁建造"),Cost,Wood);
        }
        if (HandItem(Item) == EGHHeldItem::Sword)
            return FText::Format(INVTEXT("{0}    {1}装备，轻点左键连击，长按松开重劈，右键防御，X 收起"),
                Label(Item), Item == EEntry::Sword ? INVTEXT("单击或 K ") : INVTEXT("单击"));
        if (HandItem(Item) == EGHHeldItem::Firearm)
            return FText::Format(INVTEXT("{0}    ·    单击装备    左键开火    右键瞄准    R 换弹"), Label(Item));
        if (Item == EEntry::Bow)
            return FText::Format(INVTEXT("{0}    单击或 U 装备，右键瞄准，按住左键拉弓，松手发射，步行时 R 制箭"),Label(Item));
        if (Item == EEntry::SurveyPack)
            return FText::Format(INVTEXT("{0}    ·    增加 {1} 格    ·    {2}"), Label(Item), BonusCells,
                IsWearSlot(Index) ? INVTEXT("单击卸下") : INVTEXT("单击穿戴"));
        const TCHAR* Help = IsWearSlot(Index) ? TEXT("单击卸下") : WearSlot(Item) != INDEX_NONE ? TEXT("单击穿戴") :
            MaterialIndex(Item) != Inventory::ResourceCount && Item > EEntry::Copper ? TEXT("加工材料   Shift 取半   Ctrl 取一") :
            Item < EEntry::Foundation ? TEXT("右键使用   Shift 取半   Ctrl 取一") :
            PartFor(Item).IsSet() ? TEXT("左键选中后点地放置   拖出放一件") : TEXT("单击使用");
        return FText::FromString(FString::Printf(TEXT("%s    ·    %s"),*Label(Item).ToString(),Help));
    }

    TSharedRef<SWidget> SFieldPack::ChestWindow()
    {
        auto Rows = SNew(SVerticalBox);
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
        {
            const auto Transfer = [this,I](bool bStore)
            {
                return SNew(SButton).IsFocusable(false).ButtonStyle(Button()).HAlign(HAlign_Center)
                    .Tag(FName(*FString::Printf(TEXT("%s%d"),bStore ? TEXT("Store") : TEXT("Take"),I)))
                    .IsEnabled_Lambda([this,I,bStore]{
                        return Bag.IsValid() && !Bag->IsPending() && Bag->PreviewTransfer(I,bStore)>0;
                    })
                    .ButtonColorAndOpacity(bStore ? Cyan : Gold).ForegroundColor(Ink)
                    .TextStyle(Action()).Text_Lambda([this,I,bStore]{
                        const int32 N = Bag.IsValid() ? Bag->PreviewTransfer(I,bStore) : 0;
                        return FText::FromString(FString::Printf(TEXT("%s %d"),bStore ? TEXT("存入") : TEXT("取出"),N));
                    })
                    .OnClicked_Lambda([this,I,bStore]{
                        if (Bag.IsValid()) Bag->RequestTransfer(I,bStore);
                        return FReply::Handled();
                    });
            };
            Rows->AddSlot().FillHeight(1).Padding(0,1)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Art(MaterialEntries[I],32)]
                + SHorizontalBox::Slot().FillWidth(2).VAlign(VAlign_Center).Padding(10,0)
                [
                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Light)
                    .Text_Lambda([this,I]{
                        if (!Bag.IsValid()) return FText::GetEmpty();
                        const auto& Stock = Bag->GetSnapshot();
                        return FText::FromString(FString::Printf(TEXT("%s    %d   /   %d"),
                            Inventory::MaterialName(I),Stock.Quantity(I),Stock.Quantity(I,false)));
                    })
                ]
                + SHorizontalBox::Slot().Padding(3,2)[Transfer(true)]
                + SHorizontalBox::Slot().Padding(3,2)[Transfer(false)]
            ];
        }
        return Rows;
    }

    TSharedRef<SWidget> SFieldPack::Actions()
    {
        const auto Zone = [this](bool bDiscard)
        {
            return SNew(SButton).Tag(bDiscard ? TEXT("BagDiscard") : TEXT("BagDrop"))
                .IsFocusable(false).ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center)
                .ButtonColorAndOpacity(Panel).ForegroundColor(bDiscard ? Alert : Cyan)
                .Text(bDiscard ? INVTEXT("废弃") : INVTEXT("丢下"))
                .OnClicked_Lambda([this,bDiscard]{ return Exchange(bDiscard); });
        };
        DropZone = Zone(false);
        DiscardZone = Zone(true);
        return SNew(SBox).HeightOverride(33).Padding(0,3,0,0)
            .Visibility_Lambda([this]{ return View && !bChest ? EVisibility::Visible : EVisibility::Collapsed; })
            [
                SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]{ return DiscardIndex == INDEX_NONE ? 0 : 1; })
                + SWidgetSwitcher::Slot()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().Padding(2,0,4,0)[DropZone.ToSharedRef()]
                    + SHorizontalBox::Slot().Padding(4,0,2,0)[DiscardZone.ToSharedRef()]
                ]
                + SWidgetSwitcher::Slot()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).ColorAndOpacity(Alert).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                        .Text_Lambda([this]{
                            if (!Layout().Slots.IsValidIndex(DiscardIndex)) return FText::GetEmpty();
                            return FText::Format(INVTEXT("永久废弃 {0} × {1}？"),Label(Layout().Slots[DiscardIndex].Item()),
                                FText::AsNumber(DiscardCount));
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
                    [SNew(SButton).Tag("ConfirmDiscard").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                        .ContentPadding(FMargin(12,1)).ButtonColorAndOpacity(Alert).ForegroundColor(Ink)
                        .Text(INVTEXT("确定")).OnClicked(this,&SFieldPack::ConfirmDiscard)]
                    + SHorizontalBox::Slot().AutoWidth()
                    [SNew(SButton).Tag("CancelDiscard").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                        .ContentPadding(FMargin(12,1)).ButtonColorAndOpacity(Panel).ForegroundColor(Light)
                        .Text(INVTEXT("取消")).OnClicked_Lambda([this]{ ResetDrag(); return FReply::Handled(); })]
                ]
            ];
    }

    TSharedRef<SWidget> SFieldPack::BuildWindow()
    {
        auto Tabs = SNew(SHorizontalBox);
        const TCHAR* Names[] = {TEXT("全部"),TEXT("材料"),TEXT("工具"),TEXT("装备"),TEXT("建造")};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
        {
            Tabs->AddSlot()
            [
                SNew(SButton).ButtonStyle(FCoreStyle::Get(),"NoBorder").IsFocusable(false)
                .Tag(FName(*FString::Printf(TEXT("BagTab%d"),I)))
                .HAlign(HAlign_Fill).VAlign(VAlign_Fill).ContentPadding(0)
                .OnClicked_Lambda([this,I]{
                    Tab = EPage(I);
                    ResetDrag();
                    Selected=INDEX_NONE;
                    Message=FText::GetEmpty();
                    if (View) View->BagNotice=FText::GetEmpty();
                    FillGrid();
                    // 切换分类后仍由地表视图处理关包和工具按键。
                    if (View) return FReply::Handled().SetUserFocus(View->AsShared());
                    return FReply::Handled();
                })
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).Text(FText::FromString(Names[I]))
                        .ColorAndOpacity_Lambda([this,I]{ return FSlateColor(Tab == EPage(I) ? Cyan : Light); })]
                    + SVerticalBox::Slot().AutoHeight().Padding(4,0)
                    [SNew(SBox).HeightOverride(3)[SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
                        .ColorAndOpacity_Lambda([this,I]{ return FSlateColor(Tab == EPage(I) ? Cyan : FLinearColor::Transparent); })]]
                ]
            ];
        }
        Tabs->AddSlot().Padding(9,4,0,4)
        [
            SNew(SButton).Tag("BagSort").HAlign(HAlign_Center).IsFocusable(false).ButtonStyle(Button())
            .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).TextStyle(Action()).Text(INVTEXT("整理"))
            .OnClicked_Lambda([this]{
                ResetDrag();
                if (Bag.IsValid()) Bag->ServerSort(Version);
                return FReply::Handled();
            })
        ];
        SAssignNew(Left,SVerticalBox);
        SAssignNew(Right,SVerticalBox);
        Hand = SNew(SButton).Tag("PackEmpty").IsFocusable(false).ButtonStyle(FCoreStyle::Get(),"NoBorder")
            .ContentPadding(0).OnClicked_Lambda([this] {
                auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
                if (auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr) Pawn->Equip(EGHHeldItem::Empty);
                return FReply::Handled();
            })
            [
                SNew(SBorder).BorderImage(Shell()).Padding(16,1)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [SNew(SItemArt,TAttribute<EEntry>::CreateLambda([this]{ return Held(); }),29.f)]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(7,0)
                    [SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                        .Text_Lambda([this]{
                            const auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
                            if (!PC || !PC->GetPawn<AGHPlanetCharacter>()) return INVTEXT("角色示意图");
                            return FText::Format(INVTEXT("手持   ·   {0}"),Label(Held()));
                        })]
                ]
            ];
        Suit = SNew(SWidgetSwitcher)
            .WidgetIndex_Lambda([this]{
                const auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
                return PC && PC->GetPawn<AGHPlanetCharacter>() ? 0 : 1;
            })
            + SWidgetSwitcher::Slot()[SNew(SSuitPreview,Bag)]
            + SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(196).HeightOverride(288)[SNew(SImage).Image(&Icons[Icons.Num()-2])]];
        return SNew(SBox).Tag("BagWindow").WidthOverride(480).HeightOverride(805)
        [
            SNew(SBorder).BorderImage(Shell()).Padding(14,3)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(37)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [SNew(SBox).WidthOverride(34).HeightOverride(20)[SNew(SImage).Image(&Icons.Last())]]
                        + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(8,0)
                        [
                            SNew(SBox).Tag("BagTitle").Cursor(EMouseCursor::CardinalCross)
                            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",17)).ColorAndOpacity(Light)
                                .Text_Lambda([this]{
                                    if (bChest) return INVTEXT("私人箱子");
                                    return Layout().SurveyEquipped() ? FText::Format(INVTEXT("随身背包    ·    {0} 格"), Layout().Capacity()) : INVTEXT("随身背包");
                                })]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(SButton).Tag("CloseMaterials").ButtonStyle(Button()).TextStyle(Action())
                                .IsFocusable(false).ForegroundColor(Cyan).ButtonColorAndOpacity(Panel)
                                .Text(INVTEXT("Esc  关闭")).ContentPadding(FMargin(10,3)).OnClicked(this,&SFieldPack::Close)
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()[Divider()]
                + SVerticalBox::Slot().FillHeight(1).Padding(18,6,18,2)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(81)[Left.ToSharedRef()]]
                    + SHorizontalBox::Slot()[Suit.ToSharedRef()]
                    + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(81)[Right.ToSharedRef()]]
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,1,0,7)[Hand.ToSharedRef()]
                + SVerticalBox::Slot().AutoHeight()[Divider()]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(346)
                    [
                        SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]{return bChest ? 1 : 0;})
                        + SWidgetSwitcher::Slot()
                        [
                            SNew(SVerticalBox)
                            + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(37)[Tabs]]
                            + SVerticalBox::Slot().AutoHeight()[Divider()]
                            + SVerticalBox::Slot().Padding(0,3,0,6)
                            [SAssignNew(Grid,SUniformGridPanel).SlotPadding(FMargin(2.5f))]
                        ]
                        + SWidgetSwitcher::Slot()
                        [
                            SNew(SVerticalBox)
                            + SVerticalBox::Slot().AutoHeight().Padding(0,10)
                            [Caption(TEXT("材料        背包 / 箱内"),12,Cyan)]
                            + SVerticalBox::Slot().Padding(0,0,0,8)[ChestWindow()]
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()[Divider()]
                + SVerticalBox::Slot().AutoHeight()[Actions()]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(30).VAlign(VAlign_Center).HAlign(HAlign_Center)
                    [
                        SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                        .ColorAndOpacity_Lambda([this] {return FSlateColor(bPartial || !Message.IsEmpty() ||
                            (View && !View->PackNotice().IsEmpty()) ? Gold : Light);})
                        .Text(this,&SFieldPack::Hint)
                    ]
                ]
            ]
        ];
    }
}
