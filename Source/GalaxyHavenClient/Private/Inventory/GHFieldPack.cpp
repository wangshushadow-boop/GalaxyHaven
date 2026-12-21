#include "Inventory/GHFieldPack.h"
#include "Building/GHBuildText.h"
#include "Building/GHBlockMaterial.h"
#include "Inventory/GHInventoryPanel.h"
#include "Engine/LocalPlayer.h"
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
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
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

    EEntry EntryForBlock(uint8 Material)
    {
        const auto Resource = Building::Block::Resource(Material);
        return Resource == Inventory::ResourceCount ? EEntry::Empty : MaterialEntries[Resource];
    }

    EEntry EntryForModule(uint8 Material)
    {
        switch (Material)
        {
        case 5: return EEntry::Plank;
        case 6:
        case 9: return EEntry::Metal;
        case 7: return EEntry::Brick;
        case 8: return EEntry::Stone;
        default: return EntryForBlock(Material);
        }
    }

    // 积木材质号、背包条目和库存下标不同。复用施工计价的材料表，泥土仍交给地形工具。
    uint8 MaterialForEntry(EEntry Item)
    {
        for (uint8 M = Building::Block::Wood; M <= Building::Block::Copper; ++M)
            if (EntryForBlock(M) == Item) return M;
        if (Item == EEntry::Plank) return 5;
        if (Item == EEntry::Metal) return 6;
        if (Item == EEntry::Brick) return 7;
        return 0;
    }

    bool Draggable(EEntry Item)
    {
        return Item == EEntry::Soil || MaterialForEntry(Item) || FindPart(Item);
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
        if (Building::BuildText::English())
        {
            const auto Resource = MaterialIndex(Entry);
            if (Resource != Inventory::ResourceCount)
                return FText::FromString(Building::BuildText::Ingredient(Resource));
            if (Entry >= EEntry::Foundation && Entry <= EEntry::Boots)
            {
                static const TCHAR* Names[] = {
                    TEXT("Base"),TEXT("Wall"),TEXT("Post"),TEXT("Beam"),TEXT("Roof"),TEXT("Remove"),
                    TEXT("Cut"),TEXT("Patch"),TEXT("Grid"),TEXT("Blast"),TEXT("Winch"),TEXT("Block"),
                    TEXT("Pick"),TEXT("Shovel"),TEXT("Drill"),TEXT("Gun"),TEXT("Empty"),TEXT("Chest"),
                    TEXT("Helmet"),TEXT("Armor"),TEXT("Gloves"),TEXT("Guards"),TEXT("Pendant"),TEXT("Pack"),
                    TEXT("Shield"),TEXT("Boots")
                };
                static_assert(UE_ARRAY_COUNT(Names) == UE_ARRAY_COUNT(Slots));
                return FText::FromString(Names[int32(Entry)-int32(EEntry::Foundation)]);
            }
            switch (Entry)
            {
            case EEntry::Deck: return INVTEXT("Floor");
            case EEntry::StairDeck: return INVTEXT("Opening");
            case EEntry::Stairs: return INVTEXT("Stairs");
            case EEntry::Fence: return INVTEXT("Fence");
            case EEntry::Decor: return INVTEXT("Decor");
            default: break;
            }
        }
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
        const auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
        if (auto* OwnerPanel = ULocalPlayer::GetSubsystem<UGHInventoryPanel>(PC ? PC->GetLocalPlayer() : nullptr))
            Memory = OwnerPanel->PackMemory();
        if (!Memory) Memory = MakeShared<FPackMemory>();
        Tab = Memory->Tab;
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
        ChildSlot
        [
            SNew(SOverlay)
            + SOverlay::Slot()[SAssignNew(Window,SGHMovableWindow).TitleHeight(43).Right(View != nullptr)
                .SavedOffset(View ? Memory->FieldOffset : nullptr)[BuildWindow()]]
            + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0,8)
            [
                SNew(SBorder).BorderImage(Shell()).Padding(14,6)
                .Visibility_Lambda([this] {
                    return !bMenu && FPlatformTime::Seconds() < NoticeUntil
                        ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
                })
                [SNew(STextBlock).Text_Lambda([this]{ return LastNotice; }).ColorAndOpacity(Gold)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).WrapTextAt(370)]
            ]
            + SOverlay::Slot()
            [
                SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("NoBrush"))
                .Visibility_Lambda([this]{ return bMenu ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnMouseButtonDown_Lambda([this](const FGeometry&,const FPointerEvent&){ return ClosePopup(); })
            ]
            + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)
            [SAssignNew(Popup,SBox).Visibility(EVisibility::Collapsed)]
            + SOverlay::Slot()[View ? SNullWidget::NullWidget : DragLayer()]
        ];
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

    TSharedRef<SWidget> SFieldPack::MakeTile(int32 Index, int32 Position)
    {
        const bool bWear = IsWearSlot(Index);
        const bool bWornPack = Index == WearSlot(EEntry::Pack);
        const auto Cell = Layout().Slots[Index];
        const auto Item = bWear && !Cell.Count ? EEntry(int32(EEntry::Helmet)+Index-Cells) : Cell.Item();
        const auto Material = MaterialIndex(Item);
        const bool bMaterial = Material != Inventory::ResourceCount;
        FString TileTag = FString::Printf(TEXT("BagCell%d"),Position == INDEX_NONE ? Index : Position);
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
            Content->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,0,0,bWear && !bWornPack ? 16 : 0)
            [
                SNew(SBox).RenderOpacity(Cell.Count ? 1.f : .19f)
                [Art(Item,bWear ? 39.f : (bMaterial ? 36.f : 40.f))]
            ];
            if (View && !bChest && MaterialForEntry(Item))
                Content->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top)[ShapeButton(Item,Index)];
            if (bWornPack)
                Content->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                [SNew(SBorder).BorderImage(Frame()).Padding(3,0)[Caption(TEXT("已穿戴"),9,Cyan)]];
            else if (bWear)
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
        auto Tile = SAssignNew(Tiles[Index],SBorder).Tag(FName(*TileTag)).Padding(2)
            .Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this,Index]
            {
                const bool bFocus = Tiles[Index] && Tiles[Index]->IsHovered();
                return Card(bFocus || Source == Index || Selected == Index || Hover == Index);
            })
            .OnMouseButtonDown_Lambda([this,Index](const FGeometry&,const FPointerEvent& Mouse){ return Begin(Index,Mouse); })
            .OnMouseDoubleClick_Lambda([this,Index,Entry=Cell.Item()](const FGeometry&,const FPointerEvent& Mouse) {
                return DoubleClick(Index,Entry,Mouse);
            })
            [Content];
        return Tile;
    }

    EPage Category(EEntry Item)
    {
        if (MaterialIndex(Item) != Inventory::ResourceCount) return EPage::Materials;
        if (WearSlot(Item) != INDEX_NONE) return EPage::Equipment;
        switch (HandItem(Item))
        {
        case EGHHeldItem::Sword:
        case EGHHeldItem::Bow:
        case EGHHeldItem::Firearm: return EPage::Equipment;
        case EGHHeldItem::Empty: break;
        default: return EPage::Tools;
        }
        if ((Item >= EEntry::Foundation && Item <= EEntry::Block) || Item == EEntry::Chest || CatalogTemplate(Item))
            return EPage::Building;
        return EPage::All;
    }

    void FCategoryLayout::Refresh(EPage Page, const FGHBagLayout& Bag)
    {
        if (Version == Bag.Version) return;
        const int32 Capacity = Bag.Capacity();
        TArray<FPageSlot> Next, Added;
        Next.SetNum(Capacity);
        // 先恢复仍然存在的物品，再给新增物品或扩容失效的物品找空格。不压缩中间的空位。
        for (int32 I = 0; I < Capacity; ++I)
        {
            const int32 Index = BagSlot(I);
            const auto& Cell = Bag.Slots[Index];
            if (!Cell.Count || Category(Cell.Item()) != Page) continue;
            const FPageSlot Entry{Cell.Item(),Cell.InstanceId,Index};
            const int32 Pos = Positions.IndexOfByPredicate([&](const FPageSlot& Old) {
                return Old.Item == Entry.Item && Old.Instance == Entry.Instance;
            });
            if (Next.IsValidIndex(Pos) && Next[Pos].Index == INDEX_NONE) Next[Pos] = Entry;
            else Added.Add(Entry);
        }
        int32 NewItem = 0;
        for (auto& Position : Next)
        {
            if (NewItem == Added.Num()) break;
            if (Position.Index == INDEX_NONE) Position = Added[NewItem++];
        }
        Positions = MoveTemp(Next);
        Version = Bag.Version;
    }

    bool FCategoryLayout::Relocate(int32 From, int32 To, int32 Blank)
    {
        const auto Find = [this](int32 Index) {
            return Positions.IndexOfByPredicate([Index](const FPageSlot& Slot) { return Slot.Index == Index; });
        };
        const int32 Start = Find(From);
        const int32 End = To == INDEX_NONE ? Blank : Find(To);
        if (From == INDEX_NONE || !Positions.IsValidIndex(Start) || !Positions.IsValidIndex(End) || Positions[End].Index != To)
            return false;
        Positions.Swap(Start,End);
        return true;
    }

    void FCategoryLayout::Sort()
    {
        Positions.StableSort([](const FPageSlot& A, const FPageSlot& B) {
            if (A.Index == INDEX_NONE || B.Index == INDEX_NONE) return B.Index == INDEX_NONE && A.Index != INDEX_NONE;
            return A.Item < B.Item;
        });
    }

    TSharedRef<SWidget> SFieldPack::MakeBlank(int32 Position)
    {
        // 分类空格没有真实库存下标，不能显示其他物品的菜单或接收其双击。
        return SAssignNew(Blanks[Position],SBorder).Tag(FName(*FString::Printf(TEXT("BagCell%d"),Position)))
            .Padding(2).Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this,Position] {
                if (!Blanks.IsValidIndex(Position)) return Card(false);
                const auto& Tile = Blanks[Position];
                return Card(Tile && (Tile->IsHovered() || (Source != INDEX_NONE &&
                    Tile->GetCachedGeometry().IsUnderLocation(Pointer))));
            })
            .OnMouseButtonDown_Lambda([this,Position](const FGeometry&,const FPointerEvent& Mouse) {
                if (Mouse.GetEffectingButton() == EKeys::RightMouseButton)
                {
                    DismissSplit();
                    return FReply::Handled();
                }
                if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
                if (!DragValid() || bChest || !Blanks.IsValidIndex(Position) || !Blanks[Position])
                    return FReply::Handled();
                if (bCarrying)
                {
                    const auto Reply = Move(Source,INDEX_NONE,Amount,Version,Position);
                    ResetDrag();
                    return Reply;
                }
                HidePopup();
                SelectSlot(INDEX_NONE);
                return FReply::Handled();
            });
    }

    void SFieldPack::FillGrid()
    {
        Version = Layout().Version;
        HidePopup();
        Templates.Reset();
        Grid->ClearChildren();
        TemplateGrid->ClearChildren();
        Blanks.Reset();
        Left->ClearChildren();
        Right->ClearChildren();
        for (auto& Tile : Tiles) Tile.Reset();
        if (Layout().Slots.Num() != Total) return;
        RestoreSelection();
        // 手持格只映射当前武器或工具，背包仍使用原有的穿戴槽和扩容规则。
        const int32 PackIndex = WearSlot(EEntry::Pack);
        for (int32 I = 0; I < Wearables; ++I)
            (I < 4 ? Left : Right)->AddSlot().FillHeight(1).Padding(0,3)
            [Cells+I == PackIndex ? StaticCastSharedRef<SWidget>(Hand.ToSharedRef()) : MakeTile(Cells+I)];
        constexpr int32 Columns = 6;
        const int32 Capacity = Layout().Capacity();
        if (Tab == EPage::All)
        {
            for (int32 I = 0; I < Capacity; ++I)
                Grid->AddSlot(I % Columns,I / Columns)[MakeTile(BagSlot(I))];
        }
        else
        {
            auto& Page = Memory->Pages[int32(Tab)];
            Page.Refresh(Tab,Layout());
            Blanks.SetNum(Capacity);
            for (int32 I = 0; I < Capacity; ++I)
            {
                const int32 Index = Page.Positions[I].Index;
                Grid->AddSlot(I % Columns,I / Columns)[Index == INDEX_NONE ? MakeBlank(I) : MakeTile(Index,I)];
            }
        }
        if (Tab == EPage::Equipment && Layout().Slots[PackIndex].Count)
            Grid->AddSlot(Capacity % Columns,Capacity / Columns)[MakeTile(PackIndex)];
        if (Tab == EPage::Building && View)
        {
            // 蓝图和建造模板单独成行，不占用可拖放的背包格。
            int32 Column = 0;
            TemplateGrid->AddSlot(Column++,0)
            [
                SNew(SButton).Tag("BlueprintOpen").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).Text(Building::BuildText::Label(TEXT("蓝图"),TEXT("Plans")))
                .ToolTipText(Building::BuildText::Label(TEXT("记录、保存建筑或按本局原址重建"),TEXT("Save designs or rebuild at their original sites")))
                .OnClicked_Lambda([this] { return DismissSplit() ? FReply::Handled() : View->OpenBlueprints(); })
            ];
            TemplateGrid->AddSlot(Column++,0)
            [
                SNew(SButton).Tag("MyDesigns").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                .ButtonColorAndOpacity(Gold).ForegroundColor(Ink).Text(Building::BuildText::Label(TEXT("组合"),TEXT("Sets")))
                .ToolTipText(Building::BuildText::Label(TEXT("拖放私人设计或绑定快捷栏"),TEXT("Drag a private design into the world or hotbar")))
                .OnClicked(this,&SFieldPack::ShowDesigns)
            ];
            for (const auto& Choice : Parts)
            {
                if (!Choice.Tag) continue;
                auto& Tile = Templates.Add(Choice.Item);
                TemplateGrid->AddSlot(Column++,0)
                [
                    SAssignNew(Tile,SBorder).Tag(FName(Choice.Tag)).Cursor(EMouseCursor::Hand).Padding(1)
                    .BorderImage_Lambda([this,Item=Choice.Item] {
                        return Card(View->PressedEntry == Item || Memory->Item == Item);
                    })
                    .OnMouseButtonDown_Lambda([this,Item=Choice.Item](const FGeometry&,const FPointerEvent& Mouse)
                    {
                        if (DismissSplit()) return FReply::Handled();
                        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return OpenMenu(Item,INDEX_NONE,Mouse);
                        if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton) SelectSlot(INDEX_NONE,Item);
                        return View->PressEntry(Item,Mouse);
                    })
                    .OnMouseDoubleClick_Lambda([this,Item=Choice.Item](const FGeometry&,const FPointerEvent& Mouse) {
                        return DoubleClick(INDEX_NONE,Item,Mouse);
                    })
                    [BuildIcon(Choice.Item)]
                ];
            }
        }
    }

    FText SFieldPack::Notice() const
    {
        if (View && View->Hotbar && View->Hotbar->IsTarget())
            return View->Hotbar->CanDropHere() ? Building::BuildText::Label(TEXT("松开绑定到快捷栏"),TEXT("Release to bind")) : Building::BuildText::Label(TEXT("该物品无法绑定快捷栏"),TEXT("Cannot bind this item"));
        if (bChest) return Bag.IsValid() ? Bag->GetTransferFeedback() : FText::GetEmpty();
        if (Bag.IsValid() && !Bag->DropFeedback.IsEmpty()) return Bag->DropFeedback;
        if (!Message.IsEmpty()) return Message;
        if (bCarrying) return INVTEXT("点击空格或同类材料放下，滚轮调整数量，右键取消");
        if (!View || !View->PackNotice().IsEmpty()) return View ? View->PackNotice() : FText::GetEmpty();
        if (Tab == EPage::Materials || Tab == EPage::All)
            return Building::BuildText::Label(TEXT("点材料左上角选形状  ·  拖到场景放置，拖到数字格绑定"),
                TEXT("Choose a shape on the material tile. Drag into the world or hotbar."));
        if (Tab == EPage::Building)
            return Building::BuildText::Label(TEXT("双击构件预览  ·  拖出放置一次  ·  蓝图里保存的组合也能拖放"),
                TEXT("Double-click to preview. Drag a part or saved set to place once."));
        return FText::GetEmpty();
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
                            Building::BuildText::Ingredient(I),Stock.Quantity(I),Stock.Quantity(I,false)));
                    })
                ]
                + SHorizontalBox::Slot().Padding(3,2)[Transfer(true)]
                + SHorizontalBox::Slot().Padding(3,2)[Transfer(false)]
            ];
        }
        return Rows;
    }

    TSharedRef<SWidget> SFieldPack::BuildWindow()
    {
        auto Tabs = SNew(SHorizontalBox);
        static const TCHAR* Names[] = {TEXT("全部"),TEXT("材料"),TEXT("工具"),TEXT("装备"),TEXT("建造")};
        static const TCHAR* English[] = {TEXT("All"),TEXT("Materials"),TEXT("Tools"),TEXT("Gear"),TEXT("Build")};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
        {
            Tabs->AddSlot()
            [
                SNew(SButton).ButtonStyle(FCoreStyle::Get(),"NoBorder").IsFocusable(false)
                .Tag(FName(*FString::Printf(TEXT("BagTab%d"),I)))
                .HAlign(HAlign_Fill).VAlign(VAlign_Fill).ContentPadding(0)
                .OnClicked_Lambda([this,I]{
                    ResetDrag();
                    if (Tab != EPage(I))
                    {
                        Tab = EPage(I);
                        SelectSlot(INDEX_NONE);
                    }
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
                    [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).Text_Lambda([I]{ return Building::BuildText::Label(Names[I],English[I]); })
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
            .ButtonColorAndOpacity(Panel).ForegroundColor(Cyan).TextStyle(Action()).Text(Building::BuildText::Label(TEXT("整理"),TEXT("Sort")))
            .OnClicked_Lambda([this]{
                ResetDrag();
                if (!Bag.IsValid() || !DragValid()) return FReply::Handled();
                if (Tab == EPage::All) Bag->ServerSort(Version);
                else
                {
                    Memory->Pages[int32(Tab)].Sort();
                    FillGrid();
                }
                return FReply::Handled();
            })
        ];
        SAssignNew(Left,SVerticalBox);
        SAssignNew(Right,SVerticalBox);
        SAssignNew(Hand,SBorder).Tag("BagHand").Padding(2).Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this] {
                return Card(Hand->IsHovered() || (Layout().Slots.IsValidIndex(Source) &&
                    IsHandItem(Layout().Slots[Source].Item()) && Hand->GetCachedGeometry().IsUnderLocation(Pointer)));
            })
            .OnMouseButtonDown_Lambda([this](const FGeometry&,const FPointerEvent& Mouse) {
                if (DismissSplit() || !DragValid() || bChest) return FReply::Handled();
                const int32 Index = HeldSlot();
                if (Index != INDEX_NONE && Mouse.GetEffectingButton() == EKeys::RightMouseButton)
                    return Begin(Index,Mouse);
                if (Mouse.GetEffectingButton() == EKeys::LeftMouseButton) SelectSlot(Index);
                return FReply::Handled();
            })
            .OnMouseDoubleClick_Lambda([this](const FGeometry&,const FPointerEvent& Mouse) {
                return bChest ? FReply::Handled() : DoubleClick(HeldSlot(),Held(),Mouse);
            })
            [
                SNew(SOverlay)
                + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0,0,0,16)
                [SNew(SItemArt,TAttribute<EEntry>::CreateLambda([this]{ return Held(); }),39.f)]
                + SOverlay::Slot().VAlign(VAlign_Bottom)
                [
                    SNew(SScaleBox).StretchDirection(EStretchDirection::DownOnly).HAlign(HAlign_Center)
                    [SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                        .Text_Lambda([this]{ return Held() == EEntry::Empty ? Building::BuildText::Label(TEXT("手持"),TEXT("Hand")) : Label(Held()); })]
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
        return SNew(SBox).Tag("BagWindow").WidthOverride(480).HeightOverride(743)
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
                                    if (bChest) return Building::BuildText::Label(TEXT("私人箱子"),TEXT("Chest"));
                                    return Layout().SurveyEquipped() ? FText::Format(Building::BuildText::Label(TEXT("随身背包    ·    {0} 格"),TEXT("Backpack  ·  {0} slots")), Layout().Capacity()) : Building::BuildText::Label(TEXT("随身背包"),TEXT("Backpack"));
                                })]
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)
                        [
                            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Cyan)
                            .Text_Lambda([this]{
                                return !bChest && Bag.IsValid() ? FText::Format(Building::BuildText::Label(TEXT("通用子弹  × {0}"),TEXT("Ammo  × {0}")),Bag->AmmoCount()) : FText::GetEmpty();
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(SButton).Tag("CloseMaterials").ButtonStyle(Button()).TextStyle(Action())
                                .IsFocusable(false).ForegroundColor(Cyan).ButtonColorAndOpacity(Panel)
                                .Text(Building::BuildText::Label(TEXT("Esc  关闭"),TEXT("Esc  Close"))).ContentPadding(FMargin(10,3)).OnClicked(this,&SFieldPack::Close)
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
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(50).Visibility_Lambda([this] {
                        return !bChest && View && Tab == EPage::Building ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    [SAssignNew(TemplateGrid,SUniformGridPanel).SlotPadding(FMargin(2.5f))]
                ]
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
            ]
        ];
    }
}
