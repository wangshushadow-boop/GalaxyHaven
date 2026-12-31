#include "UI/Inventory/SGHFieldPack.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/Inventory/GHItemControls.h"
#include "UI/Building/GHBuildText.h"
#include "Inventory/GHItemCatalog.h"
#include "UI/Inventory/GHHotbar.h"
#include "UI/Inventory/SGHSuitPreview.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/SGHMovableWindow.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Images/SImage.h"
#include "ImageUtils.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/SGHItemArt.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    using namespace GH::UIStyle;

    struct FSlotInfo
    {
        const TCHAR* Tag;
        const TCHAR* Name;
        const TCHAR* EnglishName;
    };

    static constexpr FSlotInfo Slots[] = {
        {TEXT("PackFill"),TEXT("填土铲"),TEXT("Shovel")},
        {TEXT("PackTunnel"),TEXT("钻机"),TEXT("Drill")},
        {TEXT("PackGun"),TEXT("试射枪"),TEXT("Gun")},
        {TEXT("PackEmpty"),TEXT("空手"),TEXT("Empty")},
        {TEXT("PackChest"),TEXT("私人箱子"),TEXT("Chest")},
        {TEXT("Helmet"),TEXT("头盔"),TEXT("Helmet")},
        {TEXT("Armor"),TEXT("护甲"),TEXT("Armor")},
        {TEXT("Gloves"),TEXT("手套"),TEXT("Gloves")},
        {TEXT("Guards"),TEXT("护腿"),TEXT("Guards")},
        {TEXT("Pendant"),TEXT("饰品"),TEXT("Pendant")},
        {TEXT("Backpack"),TEXT("背包"),TEXT("Pack")},
        {TEXT("Shield"),TEXT("护盾"),TEXT("Shield")},
        {TEXT("Boots"),TEXT("靴子"),TEXT("Boots")}
    };
    static_assert(UE_ARRAY_COUNT(Slots) == int32(EEntry::Boots) - int32(EEntry::Fill) + 1);

    FText Label(EEntry Entry)
    {
        if (Entry == EEntry::Stock) return Building::BuildText::Label(TEXT("方材"),TEXT("Stock"));
        if (Entry == EEntry::Assembly) return Building::BuildText::Label(TEXT("构件"),TEXT("Part"));
        if (Entry == EEntry::Trim) return Building::BuildText::Label(TEXT("截短"),TEXT("Trim"));
        if (Entry == EEntry::Blast) return Building::BuildText::Label(TEXT("爆破"),TEXT("Blast"));
        if (Entry == EEntry::Winch) return Building::BuildText::Label(TEXT("绞盘"),TEXT("Winch"));
        if (Building::BuildText::English())
        {
            const auto Resource = MaterialIndex(Entry);
            if (Resource != Inventory::ResourceCount)
                return FText::FromString(Building::BuildText::Ingredient(Resource));
            if (Entry >= EEntry::Fill && Entry <= EEntry::Boots)
                return FText::FromString(Slots[int32(Entry)-int32(EEntry::Fill)].EnglishName);
        }
        if (const auto* Definition = FindItem(Entry))
            return FText::FromString(Definition->Label);
        if (Entry >= EEntry::Fill && Entry <= EEntry::Boots)
            return FText::FromString(Slots[int32(Entry)-int32(EEntry::Fill)].Name);
        return FText::Format(INVTEXT("未知物品 {0}"),int32(Entry));
    }

    FText SFieldPack::HotbarLabel(int32 Slot) const
    {
        const FKey Key = Options::HotbarActions()[Slot].Key;
        return Preferences.IsValid() ? Preferences->Label(Key) : Key.GetDisplayName(false);
    }

    static const FSlateBrush* Shell()
    {
        static const FSlateRoundedBoxBrush Brush(FLinearColor(FColor(3,21,34,250)),12.f,Cyan,1.25f);
        return &Brush;
    }

    void SFieldPack::Construct(const FArguments& Args, TWeakObjectPtr<UGHInventoryComponent> Inventory,
        TSharedRef<FPackMemory> InMemory, UGHPlayerSettings* InPreferences)
    {
        Bag = Inventory;
        Surface = Args._Surface;
        Bindings = Args._Bindings;
        OnUse = Args._OnUse;
        if (OnUse.IsBound() && Bag.IsValid())
        {
            Bag->ChestResult.AddSP(this, &SFieldPack::OnChestResult);
            Bag->TransferResult.AddSP(this, &SFieldPack::OnTransferResult);
        }
        Preferences = InPreferences;
        check(Options::HotbarActions().Num() == FHotbar::Count);
        Memory = MoveTemp(InMemory);
        Tab = Memory->Tab;
        OnClose = Args._OnClose;
        // 两个入口共用图集，只采样无文字的美术区域。物品、数量和装备均由实时快照绘制。
        static TWeakObjectPtr<UTexture2D> Shared;
        if (!Shared.IsValid())
            Shared = FImageUtils::ImportFileAsTexture2D(FPaths::ProjectContentDir()/TEXT("GalaxyHaven/Inventory/PackAtlas.png"));
        Atlas.Reset(Shared.Get());
        Icons.SetNum(int32(EEntry::Boots)+3);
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
        ChildSlot
        [
            SNew(SOverlay)
            + SOverlay::Slot()
            [
                SAssignNew(Window,SGHMovableWindow,Preferences.Get(),Surface.IsValid() ? "FieldPack" : "ChartPack")
                .Anchor(FVector2D(Surface.IsValid() ? 1. : .5,.5)).VerticalSlack(48)[BuildWindow()]
            ]
            + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0,8)
            [
                SNew(SBorder).Tag("BagNotice").BorderImage(Shell()).Padding(14,6)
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
            + SOverlay::Slot()[SAssignNew(Popup,SBox).Visibility(EVisibility::Collapsed)]
            + SOverlay::Slot()[Surface.IsValid() ? SNullWidget::NullWidget : DragLayer()]
        ];
        FillGrid();
    }

    TSharedRef<SWidget> SFieldPack::Art(EEntry Item,float Size)
    {
        // 穿戴变体共享部位图标，带扩容效果的装备沿用侧袋外观。
        const auto* Definition = FindItem(Item);
        const int32 Index = Definition && Definition->IsWearable() && !Definition->ExtraSlots
            ? int32(EEntry::Helmet) + int32(Definition->Slot) : int32(Item);
        // 图集末尾两项用于面板装饰，新增道具走独立图标。
        if (Index >= Icons.Num()-2)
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
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[MakeCaption(Label(Item),10,Cyan)];
    }

    TSharedRef<SWidget> SFieldPack::MakeTile(int32 Index, int32 Position)
    {
        const bool bWear = IsWearSlot(Index);
        const bool bWornPack = Index == BackSlot;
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
        else if (Item == EEntry::Blast) TileTag = TEXT("Blast");
        else if (Item == EEntry::Winch) TileTag = TEXT("Winch");
        else if (Cell.Count && Item >= EEntry::Fill && Item <= EEntry::Boots)
            TileTag = Slots[int32(Item)-int32(EEntry::Fill)].Tag;
        else if (Cell.Count) TileTag = FString::Printf(TEXT("PackEntry%u"), uint32(Item));
        auto Content = SNew(SOverlay);
        if (!bWear && Cell.Count && ((Item >= EEntry::Blast && Item <= EEntry::Winch) || Item == EEntry::Chest))
            Content->AddSlot()[BuildIcon(Item)];
        else if (Cell.Count || bWear)
        {
            Content->AddSlot().Padding(0,0,0,bWear && !bWornPack ? 16 : 0)
            [
                SNew(SScaleBox).HAlign(HAlign_Center).VAlign(VAlign_Center).RenderOpacity(Cell.Count ? 1.f : .19f)
                .Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                [Art(Item,bWear ? 39.f : (bMaterial ? 36.f : 40.f))]
            ];
            if (const auto* Definition = FindItem(Item); Cell.Count && Definition && Definition->ExtraSlots)
                Content->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top)
                [SNew(SBorder).BorderImage(Frame()).Padding(3,0)
                    [MakeCaption(FText::Format(INVTEXT("+{0}"), Definition->ExtraSlots),10,Gold)]];
            if (bWornPack)
                Content->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                [SNew(SBorder).BorderImage(Frame()).Padding(3,0)
                    [MakeCaption(Cell.Count ? INVTEXT("已穿戴") : INVTEXT("背部"),9,Cyan)]];
            else if (bWear)
                Content->AddSlot().VAlign(VAlign_Bottom)
                [SNew(SScaleBox).HAlign(HAlign_Center).Stretch(EStretch::ScaleToFitX)
                    .StretchDirection(EStretchDirection::DownOnly)[MakeCaption(Label(Item),11,Cell.Count ? Light : Muted)]];
            if (bMaterial)
                Content->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(0,0,3,0)
                [
                    SNew(STextBlock).ColorAndOpacity(Gold).ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1.5,1.5))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",12))
                    .Text_Lambda([this,Index,Cell] {
                        const int32 LeftCount = Cell.Count - (Index == Drag.Source && Drag.Partial() ? Drag.Amount : 0);
                        return FText::AsNumber(LeftCount);
                    })
                ];
        }
        auto Tile = SAssignNew(Tiles[Index],SBorder).Tag(FName(*TileTag)).Padding(2)
            .Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this,Index]
            {
                const bool bFocus = Tiles[Index] && Tiles[Index]->IsHovered();
                return Card(bFocus || Drag.Source == Index || Selected == Index || Drag.Hover == Index);
            })
            .OnMouseButtonDown_Lambda([this,Index](const FGeometry&,const FPointerEvent& Mouse){ return Begin(Index,Mouse); })
            .OnMouseDoubleClick_Lambda([this,Index,Entry=Cell.Item()](const FGeometry&,const FPointerEvent& Mouse) {
                return DoubleClick(Index,Entry,Mouse);
            })
            [Content];
        return Tile;
    }

    TSharedRef<SWidget> SFieldPack::MakeBlank(int32 Position)
    {
        // 分类空格没有真实库存下标，不能显示其他物品的菜单或接收其双击。
        return SAssignNew(Blanks[Position],SBorder).Tag(FName(*FString::Printf(TEXT("BagCell%d"),Position)))
            .Padding(2).Cursor(EMouseCursor::Hand)
            .BorderImage_Lambda([this,Position] {
                if (!Blanks.IsValidIndex(Position)) return Card(false);
                const auto& Tile = Blanks[Position];
                return Card(Tile && (Tile->IsHovered() || (Drag.Active() &&
                    Tile->GetCachedGeometry().IsUnderLocation(Drag.Pointer))));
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
                if (Drag.Carrying())
                {
                    const auto Reply = Move(Drag.Source,INDEX_NONE,Drag.Amount,Version,Position);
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
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_PackGrid);
        Version = LayoutVersion(Layout());
        HidePopup();
        Grid->ClearChildren();
        Blanks.Reset();
        Left->ClearChildren();
        Right->ClearChildren();
        for (auto& Tile : Tiles) Tile.Reset();
        if (Version == INDEX_NONE) return;
        if (Bindings) Bindings->Initialize(Layout());
        Selected = Memory->Restore(Layout());
        // 手持格只映射当前武器或工具，背包仍使用原有的穿戴槽和扩容规则。
        for (int32 I = 0; I < Wearables; ++I)
            (I < 4 ? Left : Right)->AddSlot().FillHeight(1).Padding(0,3)
            [Cells+I == BackSlot ? StaticCastSharedRef<SWidget>(Hand.ToSharedRef()) : MakeTile(Cells+I)];
        const int32 Capacity = Layout().Capacity();
        // 六行内显示当前可用格，装备页另留一个明确标记的背部穿戴位。
        const int32 Columns = FMath::Max(6, FMath::DivideAndRoundUp(Capacity + int32(Tab == EPage::Equipment), 6));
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
        if (Tab == EPage::Equipment)
            Grid->AddSlot(Capacity % Columns,Capacity / Columns)[MakeTile(BackSlot)];
    }

    FText SFieldPack::Notice() const
    {
        if (Bindings && Bindings->IsTarget())
            return Bindings->CanDropHere() ? Building::BuildText::Label(TEXT("松开绑定到快捷栏"),TEXT("Release to bind")) : Building::BuildText::Label(TEXT("该物品无法绑定快捷栏"),TEXT("Cannot bind this item"));
        if (bChest || !Message.IsEmpty()) return Message;
        if (Drag.Carrying()) return INVTEXT("点击空格或同类材料放下，滚轮调整数量，右键取消");
        if (!Bindings) return FText::GetEmpty();
        if (Tab == EPage::Materials || Tab == EPage::All)
            return Building::BuildText::Label(TEXT("在营地工作台查看配方，靠近私人箱子可存取材料"),TEXT("Check camp recipes or store materials in your chest."));
        return FText::GetEmpty();
    }

    TSharedRef<SWidget> SFieldPack::ChestWindow()
    {
        auto Rows = SNew(SScrollBox);
        for (int32 I = 0; I < Inventory::MaterialCount(); ++I)
        {
            const auto Transfer = [this,I](bool bStore)
            {
                return SNew(SButton).IsFocusable(false).ButtonStyle(Button()).HAlign(HAlign_Center)
                    .Tag(FName(*FString::Printf(TEXT("%s%d"),bStore ? TEXT("Store") : TEXT("Take"),I)))
                    .IsEnabled_Lambda([this,I,bStore]{
                        return Bag.IsValid() && !Bag->IsPending() && Chest.Amount(I,bStore)>0;
                    })
                    .ToolTipText_Lambda([this,I,bStore]
                    {
                        return Interaction::Failure(Interaction::EVerb::OpenChest, Chest.Blocked[bStore][I]);
                    })
                    .ButtonColorAndOpacity(bStore ? Cyan : Gold).ForegroundColor(Ink)
                    .TextStyle(Action()).Text_Lambda([this,I,bStore]{
                        const int32 N = Chest.Amount(I,bStore);
                        return FText::FromString(FString::Printf(TEXT("%s %d"),bStore ? TEXT("存入") : TEXT("取出"),N));
                    })
                    .OnClicked_Lambda([this,I,bStore]{
                        if (Bag.IsValid()) Bag->RequestTransfer(I, bStore, Chest);
                        return FReply::Handled();
                    });
            };
            Rows->AddSlot().Padding(0,1)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Art(MaterialEntries()[I],32)]
                + SHorizontalBox::Slot().FillWidth(2).VAlign(VAlign_Center).Padding(10,0)
                [
                    SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Light)
                    .Text_Lambda([this,I]{
                        if (!Bag.IsValid()) return FText::GetEmpty();
                        return FText::FromString(FString::Printf(TEXT("%s    %d   /   %d"),
                            Building::BuildText::Ingredient(I),Chest.Held[I],Chest.Stored[I]));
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
        static const TCHAR* Names[] = {TEXT("全部"),TEXT("材料"),TEXT("工具"),TEXT("装备")};
        static const TCHAR* English[] = {TEXT("All"),TEXT("Materials"),TEXT("Tools"),TEXT("Gear")};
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
                    FillGrid();
                    // 切换分类后仍由地表视图处理关包和工具按键。
                    return FReply::Handled().SetUserFocus(InputTarget());
                })
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).Text_Lambda([I]{ return Building::BuildText::Label(Names[I],English[I]); })
                        .ColorAndOpacity_Lambda([this,I]{ return FSlateColor(Tab == EPage(I) ? Cyan : Light); })]
                    + SVerticalBox::Slot().AutoHeight().Padding(4,0)
                    [SNew(SSeparator).Thickness(3.f).SeparatorImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                        .ColorAndOpacity_Lambda([this,I]{ return FSlateColor(Tab == EPage(I) ? Cyan : FLinearColor::Transparent); })]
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
                return Card(Hand->IsHovered() || (Layout().Slots.IsValidIndex(Drag.Source) &&
                    IsHandItem(Layout().Slots[Drag.Source].Item()) && Hand->GetCachedGeometry().IsUnderLocation(Drag.Pointer)));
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
        const auto Header = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(34).HeightOverride(20)[SNew(SImage).Image(&Icons.Last())]]
            + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(8,0)
            [
                SNew(STextBlock).Tag("BagTitle").Font(FCoreStyle::GetDefaultFontStyle("Bold",17)).ColorAndOpacity(Light)
                .Text_Lambda([this]{
                    if (bChest) return Building::BuildText::Label(TEXT("私人箱子"),TEXT("Chest"));
                    return FText::Format(Building::BuildText::Label(TEXT("随身背包 · {0} 格"),TEXT("Pack · {0} slots")),
                        Layout().Capacity());
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",11)).ColorAndOpacity(Cyan)
                .Text_Lambda([this]{
                    return !bChest && Bag.IsValid() ? FText::Format(Building::BuildText::Label(TEXT("通用子弹  × {0}"),TEXT("Ammo  × {0}")),Bag->AmmoCount()) : FText::GetEmpty();
                })
            ];
        return SNew(SBox).Tag("BagWindow").WidthOverride(480).HeightOverride(743).Padding(14,3)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SBox).HeightOverride(37)
                [SGHMovableWindow::TitleBar(Header,OnClose,
                    "CloseMaterials",Building::BuildText::Label(TEXT("Esc  关闭"),TEXT("Esc  Close")))]
            ]
            + SVerticalBox::Slot().AutoHeight()[Divider()]
            + SVerticalBox::Slot().FillHeight(1).Padding(18,6,18,2)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(81)[Left.ToSharedRef()]]
                + SHorizontalBox::Slot()[Suit.ToSharedRef()]
                + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(81)[Right.ToSharedRef()]]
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
                        [MakeCaption(INVTEXT("材料        背包 / 箱内"),12,Cyan)]
                        + SVerticalBox::Slot().Padding(0,0,0,8)[ChestWindow()]
                    ]
                ]
            ]
        ];
    }
}
