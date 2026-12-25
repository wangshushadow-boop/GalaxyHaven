#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    namespace
    {
        TSharedRef<SWidget> BlueprintLabel(const FString& Value, FLinearColor Tint = ChartStyle::Light, int32 Size = 11)
        {
            return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Tint)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", Size)).AutoWrapText(true);
        }

        template<class F>
        TSharedRef<SWidget> BlueprintButton(const FString& Value, F Click, FLinearColor Tint = ChartStyle::Light, FName WidgetTag = NAME_None)
        {
            return SNew(SButton).Tag(WidgetTag).IsFocusable(false).ButtonStyle(ChartStyle::Button()).TextStyle(ChartStyle::Action())
                .ContentPadding(FMargin(10,6)).ButtonColorAndOpacity(Tint).ForegroundColor(ChartStyle::Ink)
                .Text(FText::FromString(Value)).OnClicked_Lambda(MoveTemp(Click));
        }

        FString WallNote(const FPiece& Piece, const TArray<FPiece>& All)
        {
            if (Piece.Kind != EPart::Wall || Piece.bDoorFrame || Piece.Cells.IsEmpty()) return {};
            if (All.ContainsByPredicate([&](const FPiece& Other)
                { return Other.Id != Piece.Id && Other.OriginalId() == Piece.OriginalId(); }))
                return TEXT("   多片残墙，请取消选择");
            for (int32 I = 0; I < Piece.Cells.Num(); ++I)
                if (Piece.Cells[I] && !Wall::Original(I)) return TEXT("   超出原墙，请取消选择");
            return TEXT("   按现有墙格复制缺口");
        }
    }

    FString SBlueprintPanel::PieceLabel(const FPiece& Part, const FBlueprintDesign& Design)
    {
        const auto Label = [](const TCHAR* Zh, const TCHAR* En){ return BuildText::Label(Zh,En).ToString(); };
        switch (Part.Kind)
        {
        case EPart::Module:
            if (const auto* Shape = Module::Find(Part.Spec.Shape))
                return BuildText::Shape(*Shape).ToString() + TEXT(" · ") + BuildText::Material(Part.Spec.Material).ToString();
            break;
        case EPart::Foundation: return Label(TEXT("地基"),TEXT("Foundation"));
        case EPart::Wall: return Part.bDoorFrame ? Label(TEXT("门框"),TEXT("Door frame")) :
            Part.bStone ? Label(TEXT("加固墙"),TEXT("Reinforced wall")) : Label(TEXT("木墙"),TEXT("Wood wall"));
        case EPart::Beam: return Label(TEXT("横梁"),TEXT("Beam"));
        case EPart::Post: return Label(TEXT("立柱"),TEXT("Post"));
        case EPart::Roof: return Label(TEXT("屋顶"),TEXT("Roof"));
        case EPart::Deck:
            if (Part.LinkId || Design.Sockets.ContainsByPredicate([&](const auto& S){ return S.Member == Part.Id && S.Endpoint != 0; }))
                return Label(TEXT("跨缝板"),TEXT("Bridge deck"));
            return Label(TEXT("整板"),TEXT("Deck"));
        case EPart::StairDeck: return Label(TEXT("开口板"),TEXT("Stair deck"));
        case EPart::Stairs: return Label(TEXT("折返梯"),TEXT("Stairs"));
        case EPart::Decor: return Label(TEXT("摆件"),TEXT("Decoration"));
        default: break;
        }
        return Label(TEXT("不支持的构件"),TEXT("Unsupported part"));
    }

    void SBlueprintPanel::Construct(const FArguments&, SGHPlanetView* Owner)
    {
        View = Owner;
        SetTag("BlueprintPanel");
        SetVisibility(EVisibility::Collapsed);
    }

    UGHBlueprintComponent* SBlueprintPanel::Service() const
    {
        return View->Player.IsValid() ? View->Player->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
    }

    const AGHGalaxyGameState* SBlueprintPanel::State() const
    {
        return View->Player.IsValid() ? View->Player->GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr;
    }

    FReply SBlueprintPanel::Open()
    {
        const bool bFromWorld = !View->bBagOpen;
        View->bBagOpen = View->bBuilding = false;
        if (bFromWorld) return Record();
        Notice.Reset();
        return Switch(EMode::Browse);
    }

    void SBlueprintPanel::Close()
    {
        CancelPress();
        Remaining = 0;
        if (Registering && !bRecording)
        {
            if (auto* Component = Service()) Component->CancelUpload(Registering);
            Registering = 0;
        }
        Mode = EMode::Closed;
        if (View->Hotbar)
        {
            View->Hotbar->SetActiveDesign({});
            View->Hotbar->ReloadDesigns();
        }
        bQuick = bPreparing = bRefitSent = false;
        PlacementPorts = RefitSerial = 0;
        bBridgeSeat = bGroundDesign = false;
        AssemblyDraft.Reset();
        Preview.Clear();
        Source = {};
        Roots.Reset();
        Selected = {};
        Edited = {};
        Undo.Reset();
        Candidate.Reset();
        TitleBox.Reset();
        SetVisibility(EVisibility::Collapsed);
        ChildSlot[SNullWidget::NullWidget];
    }

    FReply SBlueprintPanel::Exit()
    {
        Close();
        View->ClearWalkInput();
        return View->MouseLook(View->bResumeLook);
    }

    FReply SBlueprintPanel::Back()
    {
        Remaining = 0;
        Notice.Reset();
        if (Quick()) return Exit();
        if (Mode == EMode::Browse)
        {
            const bool bResume = View->bResumeLook;
            Close();
            auto Reply = View->ToggleBag(Pack::EPage::Building);
            View->bResumeLook = bResume;
            return Reply;
        }
        if (Mode == EMode::Edit && bChooseTarget)
        {
            bChooseTarget = false;
            ConfirmOverwrite.Invalidate();
            Refresh();
            return FReply::Handled().SetUserFocus(View->AsShared());
        }
        // 改造完成后仍可返回组合编辑并另存。再次应用必须重新核对原现场版本。
        if (RefitSerial && Mode == EMode::Place && AssemblyDraft && !Operation)
            return Switch(EMode::Edit);
        if (Mode == EMode::Edit && AssemblyDraft)
        {
            if (AssemblyDraft->Picker != FAssemblyDraft::EPicker::None)
                return PickDesign(FAssemblyDraft::EPicker::None);
            AssemblyDraft.Reset();
            ConfirmOverwrite.Invalidate();
            Refresh();
            return FReply::Handled().SetUserFocus(View->AsShared());
        }
        if (Mode == EMode::Edit && SourceRevision != INDEX_NONE) return Switch(EMode::Capture);
        return Switch(EMode::Browse);
    }

    FReply SBlueprintPanel::Switch(EMode Next)
    {
        Mode = Next;
        if (Next != EMode::Place)
        {
            bRefitSent = bBridgeSeat = bGroundDesign = false;
            RefitSerial = PlacementPorts = 0;
        }
        if (Next == EMode::Browse || Next == EMode::Capture) AssemblyDraft.Reset();
        ConfirmDelete.Invalidate();
        ConfirmOverwrite.Invalidate();
        bChooseTarget = false;
        CancelPress();
        Preview.Clear();
        Hint.Reset();
        NextUpdate = 0;
        Candidate.Reset();
        View->ClearWalkInput();
        if (Mode == EMode::Browse)
        {
            Entries = Library.List();
            Source = {};
            Undo.Reset();
        }
        Refresh();
        return View->MouseLook(Mode == EMode::Place && (!bQuick || View->bResumeLook));
    }

    void SBlueprintPanel::Refresh()
    {
        using namespace GH::ChartStyle;
        TitleBox.Reset();
        const auto* Scene = State();
        PriceVersion = Scene ? Scene->GetWallCatalog().Version : 0;
        SetVisibility(EVisibility::SelfHitTestInvisible);
        const auto Content = Mode == EMode::Browse ? Browse() : Mode == EMode::Edit ? Editor() : Toolbar();
        ChildSlot.HAlign(Aiming() ? HAlign_Center : HAlign_Left).VAlign(Aiming() ? VAlign_Bottom : VAlign_Center)
        .Padding(18,22,18,bQuick ? 124 : 22)
        [
            SNew(SBox).WidthOverride(Aiming() ? 690.f : 640.f)
            [
                SNew(SBorder).BorderImage(Frame()).Padding(15).Cursor(EMouseCursor::Default)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Content]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,7,0,0)
                    [
                        SNew(STextBlock).ColorAndOpacity(Cyan).AutoWrapText(true)
                        .Text_Lambda([this]
                        {
                            if (Mode != EMode::Capture || !TargetSite.IsValid()) return FText::FromString(Hint);
                            return FText::FromString(Hint + FString::Printf(TEXT("   ·   原址 %s  (%d/%d)"),
                                *TargetSite.ToString().Left(6), MatchingSites.IndexOfByKey(TargetSite) + 1, MatchingSites.Num()));
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(STextBlock).ColorAndOpacity(Gold).AutoWrapText(true)
                        .Text_Lambda([this] { return FText::FromString(Notice); })
                    ]
                ]
            ]
        ];
    }

    FString SBlueprintPanel::CostText(const FConstructionCost& Cost, const FGHInventorySnapshot* Bag)
    {
        if (!Cost.HasCharge()) return BuildText::Label(TEXT("无需建材"),TEXT("No materials required")).ToString();
        FString Text;
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
        {
            if (!Cost.Required(I)) continue;
            if (!Text.IsEmpty()) Text += TEXT("   ");
            Text += BuildText::Ingredient(I);
            Text += Bag ? FString::Printf(TEXT(" %d / %d"), Bag->Quantity(I), Cost.Required(I)) :
                FString::Printf(TEXT(" %d"), Cost.Required(I));
        }
        return Text;
    }

    FString SBlueprintPanel::Summary(const TArray<FPiece>& Parts) const
    {
        const auto* Scene = State();
        FConstructionCost Cost;
        int32 Count = 0;
        for (const auto& Part : Parts)
        {
            if (Part.Kind == EPart::Foundation || Part.GroundModule()) ++Count;
            if (Part.bStone && (!Scene || !Cost.AddWall(Scene->GetWallCatalog(), Part)))
                return TEXT("墙体方案不可用，请检查材质及配方");
            if (Part.Kind == EPart::Module && !Cost.AddModule(Part.Spec)) return TEXT("形状或材料不可用");
        }
        return BuildText::English() ? FString::Printf(TEXT("%d bases   ·   %d parts   ·   %s"),Count,Parts.Num(),*CostText(Cost)) :
            FString::Printf(TEXT("%d 个落地件   ·   %d 件   ·   %s"),Count,Parts.Num(),*CostText(Cost));
    }

    FReply SBlueprintPanel::SelectTab(ETab Next)
    {
        Tab = Next;
        ConfirmDelete.Invalidate();
        Notice.Reset();
        if (Tab == ETab::Personal) Entries = Library.List();
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Remove(FGuid Id)
    {
        if (ConfirmDelete != Id)
        {
            ConfirmDelete = Id;
            Notice = Tab == ETab::Sites ? TEXT("再点一次移除本局原址，本机设计和现场建筑保留") :
                TEXT("再点一次删除本机设计，已登记的原址和现场建筑保留");
        }
        else
        {
            ConfirmDelete.Invalidate();
            if (Tab == ETab::Sites)
            {
                if (auto* Component = Service()) Component->Forget(Id);
                Notice = TEXT("已申请移除原址");
            }
            else
            {
                const auto* Entry = Entries.FindByPredicate([Id](const auto& Item){ return Item.Id == Id; });
                if (Entry && Library.Remove(*Entry, Notice)) Notice = TEXT("已删除本机蓝图");
                Entries = Library.List();
            }
        }
        Refresh();
        return FReply::Handled();
    }

    TSharedRef<SWidget> SBlueprintPanel::Browse()
    {
        using namespace GH::ChartStyle;
        auto Rows = SNew(SScrollBox);
        const auto AddEntry = [&](const FBlueprintEntry& Item)
        {
            const bool bValid = Item.Error.IsEmpty();
            const FString Name = Item.Id.IsValid() ? Item.Name + FString::Printf(TEXT("   v%d"), Item.Revision) : Item.Name;
            auto Row = SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(Name, Light, 13)]
                    + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(bValid ? Summary(Item.Design.Parts) : Item.Error, bValid ? Muted : Alert)]
                ];
            if (bValid)
            {
                Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3)
                    [BlueprintButton(TEXT("新址建造"), [this,Item]{ return Place(Item); }, Cyan, "BlueprintPlace")];
                Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3)
                    [BlueprintButton(Item.Id.IsValid() ? TEXT("编辑 / 改名") : TEXT("定制副本"), [this,Item]{ return Customize(Item); }, Light, "BlueprintCustomize")];
            }
            if (Item.Id.IsValid())
                Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3)
                    [BlueprintButton(ConfirmDelete == Item.Id ? TEXT("确认删除") : TEXT("删除"), [this,Id=Item.Id]{ return Remove(Id); }, Alert)];
            Rows->AddSlot().Padding(0,7)[Row];
        };
        if (Tab == ETab::Presets)
        {
            static const TCHAR* Names[] = {TEXT("双柱平台"), TEXT("两层前哨"), TEXT("带窗矮墙"),
                TEXT("带栏阳台"), TEXT("双坡屋架"), TEXT("四分弧塔"), TEXT("连廊"), TEXT("回转楼梯")};
            for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
            {
                FBlueprintEntry Entry;
                Entry.Name = Names[I];
                Entry.Design = BlueprintPreset(I);
                AddEntry(Entry);
            }
        }
        if (Tab == ETab::Personal)
        {
            for (const auto& Item : Entries) AddEntry(Item);
            if (Entries.IsEmpty()) Rows->AddSlot()[BlueprintLabel(TEXT("从现场记录一栋建筑，或将预设定制为自己的设计。"), Muted)];
        }
        if (Tab == ETab::Sites)
        {
            const auto* Component = Service();
            if (!Component || Component->Sites().IsEmpty())
                Rows->AddSlot()[BlueprintLabel(TEXT("本局还没有原址。记录现场或在新址建造后可在此补建。"), Muted)];
            if (Component)
            for (int32 I = Component->Sites().Num() - 1; I >= 0; --I)
            {
                const auto& Record = Component->Sites()[I];
                if (Record.Built.IsEmpty()) continue;
                const FGuid Id = Record.Id;
                const double Distance = FVector::Distance(View->Walker->GetActorLocation(), Record.Built[0].Floor.GetLocation());
                const FString Name = FString::Printf(TEXT("原址 %s   ·   %.1f m   ·   v%d"), *Id.ToString().Left(6), Distance/100., Record.Revision);
                Rows->AddSlot().Padding(0,6)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(Name, Light, 13)]
                        + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(TEXT("原设计   ") + Summary(Record.Built), Muted)]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3)[BlueprintButton(TEXT("原址重建"), [this,Id]{ return Rebuild(Id); }, Cyan)]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3)
                    [BlueprintButton(Id == ConfirmDelete ? TEXT("确认移除") : TEXT("移除记录"), [this,Id]{ return Remove(Id); }, Alert)]
                ];
            }
        }
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,14)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)[BlueprintLabel(TEXT("建筑蓝图"), Cyan, 17)]
                + SHorizontalBox::Slot().AutoWidth()[BlueprintButton(TEXT("记录建筑"), [this]{ return Record(); }, Gold, "BlueprintRecord")]
                + SHorizontalBox::Slot().AutoWidth().Padding(6,0)[BlueprintButton(TEXT("返回建造页"), [this]{ return Back(); })]
                + SHorizontalBox::Slot().AutoWidth()[BlueprintButton(TEXT("退出"), [this]{ return Exit(); })]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[BlueprintButton(TEXT("预设"), [this]{ return SelectTab(ETab::Presets); }, Tab == ETab::Presets ? Cyan : Muted)]
                + SHorizontalBox::Slot().Padding(5,0)[BlueprintButton(TEXT("我的蓝图"), [this]{ return SelectTab(ETab::Personal); }, Tab == ETab::Personal ? Cyan : Muted)]
                + SHorizontalBox::Slot()[BlueprintButton(TEXT("本局原址"), [this]{ return SelectTab(ETab::Sites); }, Tab == ETab::Sites ? Cyan : Muted)]
            ]
            + SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight_Lambda([this]
            {
                return FOptionalSize(FMath::Max(100.f, float(View->GetCachedGeometry().GetLocalSize().Y) * .48f));
            })[Rows]];
    }

    int32 SBlueprintPanel::PageStart(const TSharedRef<SScrollBox>& Rows,int32 Count,bool bGroups)
    {
        const int32 Pages = FMath::Max(1,FMath::DivideAndRoundUp(Count,RowsPerPage));
        int32& Current = bGroups ? AssemblyDraft->Page : MemberPage;
        Current = FMath::Clamp(Current,0,Pages-1);
        if (Pages == 1) return 0;
        const auto Flip = [this,bGroups,Pages](int32 Step)
        {
            if (bGroups && !AssemblyDraft) return FReply::Handled();
            int32& Page = bGroups ? AssemblyDraft->Page : MemberPage;
            Page = FMath::Clamp(Page+Step,0,Pages-1);
            EditorList.Reset();
            Refresh();
            return FReply::Handled();
        };
        Rows->AddSlot()[SNew(SHorizontalBox)
            + SHorizontalBox::Slot()[BlueprintButton(TEXT("‹"),[Flip]{ return Flip(-1); })]
            + SHorizontalBox::Slot()[BlueprintLabel(FString::Printf(TEXT("%d / %d"),Current+1,Pages))]
            + SHorizontalBox::Slot()[BlueprintButton(TEXT("›"),[Flip]{ return Flip(1); })]];
        return Current*RowsPerPage;
    }

    TSharedRef<SWidget> SBlueprintPanel::Editor()
    {
        using namespace GH::ChartStyle;
        auto Rows = SNew(SScrollBox);
        if (const auto Previous = EditorList.Pin()) Rows->SetScrollOffset(Previous->GetScrollOffset());
        if (!AssemblyDraft || bChooseTarget) EditorList = Rows;
        FBlueprintDesign Draft;
        const auto Result = ReadDraft(Draft);
        Hint = Result == EPlacement::Ready ? Summary(Draft.Parts) :
            FString::Printf(TEXT("已勾选 %d 件   ·   %s"), Selected.Ids.Num(), *PlacementMessage(Result).ToString());
        if (bChooseTarget)
        {
            for (const auto& Item : Entries)
            {
                if (!Item.Error.IsEmpty()) continue;
                Rows->AddSlot().Padding(0,3)[BlueprintButton(Item.Name + TEXT("   ·   ") + Summary(Item.Design.Parts),
                    [this,Item]
                    {
                        Edited = Item;
                        ConfirmOverwrite = Item.Id;
                        bChooseTarget = false;
                        Notice = TEXT("再次确认覆盖「") + Edited.Name + TEXT("」，旧址将保留原设计");
                        Refresh();
                        return FReply::Handled();
                    })];
            }
        }
        else if (!AssemblyDraft)
        {
            const int32 First = PageStart(Rows,Source.Parts.Num(),false);
            const TSet<int32> Included(Selected.Ids);
            for (int32 I = First; I < FMath::Min(First+RowsPerPage,Source.Parts.Num()); ++I)
            {
                const auto& Part = Source.Parts[I];
                const bool bIncluded = Included.Contains(Part.Id);
                const FString Caption = PieceLabel(Part,Source);
                const FString Label = FString::Printf(TEXT("%s   #%d   %s    %.1f m"),
                    bIncluded ? TEXT("✓") : TEXT("○"), Part.Id, *Caption, (Part.Kind == EPart::Module ? double(Part.LocalCm.Z) : double(Part.Level) * StoreyCm) / 100.);
                auto Row = SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()[BlueprintButton(Label + WallNote(Part, Source.Parts),
                        [this,Id=Part.Id]{ return ToggleMember(Id, false); }, bIncluded ? Cyan : Muted)];
                if (bIncluded)
                    Row->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Selected.Base == Part.Id ? TEXT("当前基准") : TEXT("设为基准"),
                        [this,Id=Part.Id]{ return ToggleMember(Id, true); }, Gold)];
                Rows->AddSlot().Padding(0,2)[Row];
            }
        }
        auto Actions = SNew(SHorizontalBox);
        if (!bChooseTarget)
        {
            if (Edited.Id.IsValid())
                Actions->AddSlot().AutoWidth()[BlueprintButton(ConfirmOverwrite.IsValid() ? TEXT("确认覆盖") : TEXT("保存修改"),
                    [this]{ return Save(false); }, ConfirmOverwrite.IsValid() ? Alert : Cyan)];
            Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Edited.Id.IsValid() ? TEXT("另存副本") : TEXT("保存蓝图"),
                [this]{ return Save(true); }, Cyan, "BlueprintSave")];
            if (Entries.ContainsByPredicate([](const auto& Item){ return Item.Error.IsEmpty(); }))
                Actions->AddSlot().AutoWidth()[BlueprintButton(TEXT("覆盖已有…"), [this]
                {
                    bChooseTarget = true;
                    Notice = TEXT("选择要替换的本机设计");
                    Refresh();
                    return FReply::Handled();
                })];
            if (!AssemblyDraft) Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(TEXT("撤销"), [this]
            {
                if (Undo) Swap(Selected, Undo.GetValue());
                Notice.Reset();
                Refresh();
                return FReply::Handled();
            })];
        }
        Actions->AddSlot().AutoWidth()[BlueprintButton(TEXT("返回"), [this]{ return Back(); })];
        Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(TEXT("退出"), [this]{ return Exit(); })];
        auto Filters = SNew(SHorizontalBox);
        if (!bChooseTarget)
        {
            if (AssemblyDraft)
            {
                if (SourceRevision != INDEX_NONE)
                    Filters->AddSlot().AutoWidth()[BlueprintButton(
                        BuildText::Label(TEXT("应用到现场…"),TEXT("Preview on site")).ToString(),
                        [this]{ return Refit(); }, Gold, "AssemblyRefit")];
            }
            else
            {
                Filters->AddSlot().AutoWidth().Padding(0,0,4,0)[BlueprintButton(
                    BuildText::Label(TEXT("组合编辑"),TEXT("Edit groups")).ToString(),
                    [this]{ return OpenAssembly(); }, Cyan, "AssemblyEdit")];
                Filters->AddSlot().AutoWidth()[BlueprintButton(TEXT("仅结构"), [this]
                {
                    Undo = Selected;
                    for (const auto& P : Source.Parts)
                        if (P.Kind == EPart::Decor || P.Spec.Shape == EGHShape::Rail || P.Spec.Shape == EGHShape::Window)
                            Selected.Ids.Remove(P.Id);
                    if (!Selected.Ids.Contains(Selected.Base))
                        Selected.Base = Selected.Ids.IsEmpty() ? 0 : Selected.Ids[0];
                    Refresh();
                    return FReply::Handled();
                })];
                if (SourceRevision != INDEX_NONE)
                    Filters->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(
                        bSaveSite ? TEXT("✓ 同时登记原址") : TEXT("同时登记原址"),
                        [this]{ bSaveSite = !bSaveSite; Refresh(); return FReply::Handled(); }, bSaveSite ? Gold : Light)];
            }
        }
        const bool bGroups = AssemblyDraft && !bChooseTarget;
        const TSharedRef<SWidget> Content = bGroups ? AssemblyEditor() : StaticCastSharedRef<SWidget>(Rows);
        if (Result == EPlacement::Ready)
            Hint += BuildText::English() ?
                FString::Printf(TEXT("   ·   %d groups   ·   %d attachments"),Draft.Groups.Num(),Draft.Sockets.Num()) :
                FString::Printf(TEXT("   ·   %d 组   ·   %d 处外接"),Draft.Groups.Num(),Draft.Sockets.Num());
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,3)[Filters]
            + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(bChooseTarget ? TEXT("选择覆盖目标") : bGroups ?
                BuildText::Label(TEXT("组合编辑"),TEXT("Edit groups")).ToString() : FString(TEXT("定制蓝图   ·   选择要保留的构件")), Cyan, 15)]
            + SVerticalBox::Slot().AutoHeight().Padding(0,10)
            [
                SAssignNew(TitleBox, SEditableTextBox).Tag("BlueprintName")
                .Text(FText::FromString(Title)).HintText(INVTEXT("蓝图名称，最多 32 个字符"))
                .OnTextChanged_Lambda([this](const FText& Text){ Title = Text.ToString(); })
            ]
            + SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight_Lambda([this]
            {
                return FOptionalSize(FMath::Max(100.f, float(View->GetCachedGeometry().GetLocalSize().Y) * .44f));
            })[Content]]
            + SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[Actions];
    }

    TSharedRef<SWidget> SBlueprintPanel::Toolbar()
    {
        using namespace GH::ChartStyle;
        auto Bar = SNew(SHorizontalBox);
        if (Mode == EMode::Capture)
        {
            Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("编辑选区"), [this]
            {
                if (Source.Parts.IsEmpty()) Notice = TEXT("请先单击落地结构或拖框选择构件");
                else return Switch(EMode::Edit);
                return FReply::Handled();
            }, Cyan)];
            Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("切换原址"), [this]{ return CycleSite(); })];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(TEXT("重建瞄准原址"), [this]
            {
                if (TargetSite.IsValid()) return Rebuild(TargetSite);
                Notice = TEXT("请瞄准已记录原址的幸存构件");
                return FReply::Handled();
            })];
        }
        else if (!Site.IsValid() && !RefitSerial)
        {
            Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("旋转  R"), [this]{ return Adjust(1, false); })];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(bMirror ? TEXT("取消镜像") : TEXT("镜像"), [this]
            {
                if (!Operation) bMirror = !bMirror;
                NextUpdate = 0;
                Refresh();
                return FReply::Handled();
            }, Cyan, "BlueprintMirror")];
        }
        Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("返回"), [this]{ return Back(); })];
        Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(TEXT("退出"), [this]{ return Exit(); })];
        Bar->AddSlot().VAlign(VAlign_Center)[BlueprintLabel(View->Preferences->Hint(INVTEXT("P 光标 / 环视   ·   右键转镜")).ToString(), Muted, 10)];
        return Bar;
    }
}
