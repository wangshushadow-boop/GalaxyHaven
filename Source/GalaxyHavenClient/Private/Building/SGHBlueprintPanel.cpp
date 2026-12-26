#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/GHStock.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Images/SImage.h"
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
        FString PanelText(const TCHAR* Zh, const TCHAR* En)
        {
            return BuildText::English() ? En : Zh;
        }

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

    }

    FString SBlueprintPanel::PieceLabel(const FPiece& Part, const FBlueprintDesign&)
    {
        return FString::Printf(TEXT("%s · %.2f m"),*BuildText::Material(Part.Spec.Material).ToString(),
            Module::SpanCm(Part.Spec)/100.);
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

    FReply SBlueprintPanel::Open(bool bCapture)
    {
        View->bBagOpen = View->bBuilding = false;
        Notice.Reset();
        Tab = bCapture ? ETab::Personal : ETab::Stock;
        if (bCapture) return Record();
        return Switch(EMode::Browse);
    }

    bool SBlueprintPanel::Typing() const
    {
        return TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants());
    }

    void SBlueprintPanel::Close()
    {
        if (Active()) View->BuildRotation.Reset();
        CancelPress();
        VolumeBase.Reset();
        Picking.Reset();
        if (Registering)
        {
            if (auto* Component = Service()) Component->CancelUpload(Registering);
            Registering = 0;
        }
        Mode = EMode::Closed;
        if (View->Hotbar)
        {
            View->Hotbar->SetActiveDesign({});
            View->Hotbar->ClearTarget();
        }
        bQuick = bRefitSent = false;
        SetSize = RefitSerial = 0;
        AssemblyDraft.Reset();
        Preview.Clear();
        Source = {};
        Selected = {};
        Edited = {};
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
        Notice.Reset();
        if (VolumeBase)
        {
            VolumeBase.Reset();
            Alignment.Layers = 1;
            Candidate.Reset();
            NextUpdate = 0;
            Refresh();
            return FReply::Handled().SetUserFocus(View->AsShared());
        }
        if (Quick() || Browsing()) return Exit();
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
        if (Mode == EMode::Edit && SourceRevision != INDEX_NONE)
        {
            const TSet<int32> Included(Selected.Ids);
            Source.Parts.RemoveAll([&Included](const FPiece& P){ return !Included.Contains(P.Id); });
            return Switch(EMode::Capture);
        }
        return Switch(EMode::Browse);
    }

    FReply SBlueprintPanel::Switch(EMode Next)
    {
        const bool bFromCatalog = Browsing();
        Mode = Next;
        if (Next != EMode::Place)
        {
            bRefitSent = false;
            RefitSerial = SetSize = 0;
        }
        if (Next == EMode::Browse || Next == EMode::Capture) AssemblyDraft.Reset();
        ConfirmDelete.Invalidate();
        ConfirmOverwrite.Invalidate();
        bChooseTarget = false;
        CancelPress();
        VolumeBase.Reset();
        Preview.Clear();
        Hint.Reset();
        SurfacePoint.Reset();
        NextUpdate = 0;
        Candidate.Reset();
        View->ClearWalkInput();
        if (Mode == EMode::Browse)
        {
            Entries = Library.List();
            Source = {};
            View->Hotbar->ReloadDesigns();
        }
        Refresh();
        // 点击目录后保留光标，数字键快捷切换则沿用原镜头模式。
        return View->MouseLook(!bFromCatalog && Mode == EMode::Place && bQuick && View->bResumeLook);
    }

    void SBlueprintPanel::Refresh()
    {
        using namespace GH::ChartStyle;
        TitleBox.Reset();
        SetVisibility(EVisibility::SelfHitTestInvisible);
        const auto Content = Mode == EMode::Browse ? Browse() : Mode == EMode::Edit ? Editor() : Toolbar();
        TSharedRef<SWidget> Sized = Content;
        if (Aiming())
            Sized = SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)[Content];
        ChildSlot.HAlign(Mode == EMode::Edit ? HAlign_Left : HAlign_Center).VAlign(Aiming() ? VAlign_Bottom : VAlign_Center)
        .Padding(18,22,18,bQuick || Browsing() ? 116 : 22)
        [
            SNew(SBox).WidthOverride(Aiming() ? 870.f : Browsing() ? 700.f : 640.f)
            [
                SNew(SBorder).BorderImage(Frame()).Padding(15).Cursor(EMouseCursor::Default)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[Sized]
                    + SVerticalBox::Slot().AutoHeight().Padding(0,7,0,0)
                    [
                        SNew(STextBlock).AutoWrapText(true)
                        .ColorAndOpacity_Lambda([this]() -> FSlateColor { return HasPlacementTarget() && !bCandidateReady ? Alert : Cyan; })
                        .Text_Lambda([this] { return FText::FromString(Hint); })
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
        for (uint8 M=1; M<=Stock::MaterialCount; ++M)
            for (const auto& Def : Module::Catalog())
            {
                const int32 I = Stock::Index(M,Def.Shape);
                if (I == INDEX_NONE || !Cost.Required(I)) continue;
                if (!Text.IsEmpty()) Text += TEXT("   ");
                Text += BuildText::Material(M).ToString() + TEXT(" ") + BuildText::Shape(Def).ToString();
                Text += FString::Printf(TEXT(" ×%d"),Cost.Required(I));
                if (Bag && Bag->StockCount(M,Def.Shape) < Cost.Required(I))
                    Text += BuildText::Label(TEXT(" (缺料)"),TEXT(" (short)")).ToString();
            }
        for (int32 I=0; I<int32(Cost.Returns.size()); ++I)
        {
            if (!Cost.Returns[I]) continue;
            if (!Text.IsEmpty()) Text += TEXT("   ");
            Text += PanelText(TEXT("返还 "),TEXT("Refund ")) + FString::Printf(TEXT("%s × %g"),
                BuildText::Ingredient(I),double(Cost.Returns[I])/Stock::UnitsPerItem);
        }
        return Text;
    }

    FString SBlueprintPanel::Summary(const TArray<FPiece>& Parts) const
    {
        FConstructionCost Cost;
        const auto* Bag = View->Player.IsValid() ? View->Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        double Length = 0.;
        for (const auto& Part : Parts) Length += Module::SpanCm(Part.Spec);
        // 允许用长料代替已耗尽的短料，与落地时的整组报价使用同一份选料规则。
        auto Copy = Parts;
        auto Counts = Bag ? Bag->GetSnapshot().Stock : TArray<int32>{};
        const bool bReady = Bag && Stock::ReserveGroup(Counts,Copy,Cost);
        if (!bReady)
            for (const auto& Part : Parts)
                if (!Cost.AddPiece(Part)) return PanelText(TEXT("规格或材料不可用"),TEXT("Unavailable stock"));
        FString Result = FText::Format(BuildText::Label(TEXT("{0} 根"),TEXT("{0} pieces")),Parts.Num()).ToString();
        if (Bag && !bReady) Result += PanelText(TEXT(" · 缺料，原规格参考"),TEXT(" · Short of stock. Original sizes"));
        return Result + TEXT("   ·   ") + CostText(Cost) + BuildText::Loss(Cost,Length);
    }

    FReply SBlueprintPanel::SelectTab(ETab Next)
    {
        Tab = Next;
        ConfirmDelete.Invalidate();
        Notice.Reset();
        if (Tab == ETab::Personal) View->Hotbar->ReloadDesigns();
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Remove(FGuid Id)
    {
        if (ConfirmDelete != Id)
        {
            ConfirmDelete = Id;
            Notice = PanelText(TEXT("再次点击删除本机组合，已放的建筑保留"),TEXT("Click again to remove the design. Placed structures are kept."));
        }
        else
        {
            ConfirmDelete.Invalidate();
            const auto* Entry = Entries.FindByPredicate([Id](const auto& Item){ return Item.Id == Id; });
            if (Entry && Library.Remove(*Entry, Notice)) Notice = PanelText(TEXT("已删除组合"),TEXT("Design deleted"));
            Entries = Library.List();
            View->Hotbar->ReloadDesigns();
        }
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Pick(const Pack::FBinding& Choice, const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton || Picking || !Browsing()) return FReply::Handled();
        Picking = Choice;
        PickStart = Mouse.GetScreenSpacePosition();
        return FReply::Handled().CaptureMouse(SharedThis(this));
    }

    FReply SBlueprintPanel::OnMouseMove(const FGeometry&,const FPointerEvent& Mouse)
    {
        if (!Picking) return FReply::Unhandled();
        View->Hotbar->PointAt(Mouse.GetScreenSpacePosition(),Picking->Item,true);
        Hint = View->Hotbar->CanDropHere() ? PanelText(TEXT("松开绑定快捷格"),TEXT("Release to bind")) :
            PanelText(TEXT("拖到下方数字格，或点选后在场景中预览"),TEXT("Drag to a number slot or click to preview"));
        return FReply::Handled();
    }

    void SBlueprintPanel::OnMouseCaptureLost(const FCaptureLostEvent&)
    {
        if (Picking) Hint.Reset();
        Picking.Reset();
        if (View && View->Hotbar) View->Hotbar->ClearTarget();
    }

    FReply SBlueprintPanel::OnMouseButtonUp(const FGeometry&,const FPointerEvent& Mouse)
    {
        if (!Picking || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        const auto Choice = *Picking;
        Picking.Reset();
        Hint.Reset();
        const FVector2D Point = Mouse.GetScreenSpacePosition();
        auto Reply = FReply::Handled().ReleaseMouseCapture().SetUserFocus(View->AsShared());
        if (!HasMouseCapture() || !Browsing()) return Reply;
        if (View->Hotbar->PointAt(Point,Choice.Item,true))
        {
            const bool bBound = View->Hotbar->BindChoice(Choice);
            View->Hotbar->ClearTarget();
            Notice = bBound ? PanelText(TEXT("已绑定快捷栏"),TEXT("Bound to hotbar")) :
                PanelText(TEXT("请拖入数字格内"),TEXT("Drop inside a slot"));
            return Reply;
        }
        if ((Point-PickStart).SizeSquared() > 64.) return Reply;
        if (Choice.IsDesign())
        {
            if (!Prepare(Choice))
            {
                Notice = PanelText(TEXT("组合已变更或上次操作还未完成"),TEXT("The design changed or a request is pending"));
                return Reply;
            }
            View->Hotbar->SetActiveDesign(Choice);
            return Equip();
        }
        Close();
        // 返回自由指针，便于直接裁切和拖建。
        return View->UseEntry(Choice.Item,false,Choice.Spec);
    }

    TSharedRef<SWidget> SBlueprintPanel::StockList()
    {
        using namespace GH::ChartStyle;
        auto Materials = SNew(SUniformGridPanel).SlotPadding(FMargin(3));
        for (uint8 M=1; M<=Stock::MaterialCount; ++M)
        {
            Materials->AddSlot((M-1)%5,(M-1)/5)
            [
                BlueprintButton(BuildText::Material(M).ToString(),[this,M]
                {
                    Material = M;
                    Notice.Reset();
                    Refresh();
                    return FReply::Handled();
                },Material == M ? Cyan : Muted,FName(*FString::Printf(TEXT("StockMaterial%d"),M)))
            ];
        }
        const auto Lengths = SNew(SHorizontalBox);
        const auto Add = [&](EGHShape Shape)
        {
            const bool bAuto = Shape == EGHShape::None;
            const auto Choice = Pack::FBinding::Stock(Material,Shape);
            const double Cm = bAuto ? 0. : Module::StockCm(Shape);
            const FString TitleText = bAuto ? PanelText(TEXT("自动选料"),TEXT("Auto")) : FString::Printf(TEXT("%g m"),Cm/100.);
            Lengths->AddSlot().Padding(3,0)
            [
                SNew(SBorder).Tag(FName(*FString::Printf(TEXT("BuildLength%d"),int32(Cm))))
                .BorderImage(Frame()).Padding(8,10).Cursor(EMouseCursor::Hand)
                .OnMouseButtonDown_Lambda([this,Choice](const FGeometry&,const FPointerEvent& Mouse){ return Pick(Choice,Mouse); })
                .ToolTipText(BuildText::Label(TEXT("单击预览，拖入快捷栏绑定。缺料时到营地工作台加工。"),
                    TEXT("Click to preview, drag to bind. Craft at the camp workbench.")))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                    [BlueprintLabel(TitleText,bAuto ? Gold : Light,13)]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,10)
                    [
                        SNew(SBox).HeightOverride(10).WidthOverride(bAuto ? 56.f : float(10.+Cm*.2))
                        [SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(bAuto ? Gold : Cyan)]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                    [
                        SNew(STextBlock).ColorAndOpacity(Cyan).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                        .Text_Lambda([this,Choice,bAuto]
                        {
                            if (bAuto) return BuildText::Label(TEXT("按需拼接"),TEXT("Best fit"));
                            const auto* Bag = View->Player.IsValid() ? View->Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                            const int32 Count = Bag ? Bag->GetSnapshot().StockCount(Choice.Spec.Material,Choice.Spec.Shape) : 0;
                            return Count ? FText::Format(INVTEXT("× {0}"),Count) :
                                BuildText::Label(TEXT("缺料 · 0"),TEXT("Empty · 0"));
                        })
                    ]
                ]
            ];
        };
        Add(EGHShape::None);
        for (const auto& Def : Module::Catalog()) if (Def.Shape != EGHShape::None) Add(Def.Shape);
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(3,6)
            [BlueprintLabel(PanelText(TEXT("随身建材仓     /     方材截面 20 × 20 cm"),TEXT("Stock inventory    /    20 × 20 cm section")),Light)]
            + SVerticalBox::Slot().AutoHeight()[Materials]
            + SVerticalBox::Slot().AutoHeight().Padding(0,14)[Lengths]
            + SVerticalBox::Slot().AutoHeight().Padding(3,0)
            [BlueprintLabel(PanelText(TEXT("到营地工作台批量加工方材。自动选料只使用当前材质。"),
                TEXT("Craft at the camp workbench. Auto uses only the selected material.")),Muted)];
    }

    TSharedRef<SWidget> SBlueprintPanel::DesignList()
    {
        using namespace GH::ChartStyle;
        auto Rows = SNew(SScrollBox);
        if (Entries.IsEmpty()) Rows->AddSlot().Padding(6,14)
            [BlueprintLabel(PanelText(TEXT("先在场景框选方材，保存后可整组复用。"),
                TEXT("Select pieces in the scene, then save the set here.")),Muted)];
        for (int32 I = 0; I < Entries.Num(); ++I)
        {
            const auto& Entry = Entries[I];
            if (!Entry.Error.IsEmpty())
            {
                Rows->AddSlot().Padding(5)[BlueprintLabel(Entry.Name + TEXT("   ") + Entry.Error,Alert)];
                continue;
            }
            Pack::FBinding Choice;
            Choice.Item = Pack::EEntry::Assembly;
            Choice.Design = Entry.Id;
            Choice.Revision = Entry.Revision;
            Choice.Digest = Entry.Digest;
            Rows->AddSlot().Padding(0,4)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()
                [
                    SNew(SBorder).Tag(FName(*FString::Printf(TEXT("BuildSet%d"),I)))
                    .BorderImage(Frame()).Padding(10,6).Cursor(EMouseCursor::Hand)
                    .OnMouseButtonDown_Lambda([this,Choice](const FGeometry&,const FPointerEvent& Mouse){ return Pick(Choice,Mouse); })
                    [BlueprintLabel(Entry.Name + TEXT("   ·   ") + Summary(Entry.Design.Parts),Light)]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
                [BlueprintButton(PanelText(TEXT("编辑"),TEXT("Edit")),[this,I]{ return Customize(Entries[I]); },Cyan,"BlueprintEdit")]
                + SHorizontalBox::Slot().AutoWidth()
                [BlueprintButton(PanelText(TEXT("删除"),TEXT("Delete")),[this,Id=Entry.Id]{ return Remove(Id); },Alert)]
            ];
        }
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,6)
            [BlueprintButton(PanelText(TEXT("＋ 框选并保存"),TEXT("+ Capture a set")),[this] { return Record(); },Gold,"BlueprintRecord")]
            + SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight(235)[Rows]];
    }

    TSharedRef<SWidget> SBlueprintPanel::Browse()
    {
        using namespace GH::ChartStyle;
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().VAlign(VAlign_Center)[BlueprintLabel(PanelText(TEXT("建造"),TEXT("Build")),Light,18)]
                + SHorizontalBox::Slot().AutoWidth()[BlueprintButton(View->Preferences->Label(EKeys::B).ToString() +
                    PanelText(TEXT(" / Esc   关闭"),TEXT(" / Esc   Close")),[this]{ return Exit(); },Muted,"BuildClose")]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,12,0,5)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().Padding(0,0,3,0)
                [BlueprintButton(PanelText(TEXT("基础零件"),TEXT("Stock")),[this]{ return SelectTab(ETab::Stock); },
                    Tab == ETab::Stock ? Cyan : Muted,"BuildStock")]
                + SHorizontalBox::Slot().Padding(3,0,0,0)
                [BlueprintButton(PanelText(TEXT("我的组合"),TEXT("My sets")),[this]{ return SelectTab(ETab::Personal); },
                    Tab == ETab::Personal ? Cyan : Muted,"BuildSets")]
            ]
            + SVerticalBox::Slot().AutoHeight()[Tab == ETab::Stock ? StockList() : DesignList()]
            + SVerticalBox::Slot().AutoHeight().Padding(3,12,0,0)
            [BlueprintLabel(PanelText(TEXT("单击选择     /     拖到下方数字格绑定     /     右键取消"),
                TEXT("Click to select    /    Drag to a hotbar slot    /    Right-click to cancel")),Cyan)];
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
                        Notice = TEXT("再次确认覆盖「") + Edited.Name + TEXT("」，已放的建筑保留");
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
                const FString Label = FString::Printf(TEXT("%s   #%d   %s"), bIncluded ? TEXT("✓") : TEXT("○"), Part.Id, *Caption);
                auto Row = SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()[BlueprintButton(Label,
                        [this,Id=Part.Id]{ return ToggleMember(Id, false); }, bIncluded ? Cyan : Muted)];
                if (bIncluded)
                    Row->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Selected.Base == Part.Id ? PanelText(TEXT("当前基准"),TEXT("Base")) : PanelText(TEXT("设为基准"),TEXT("Use as base")),
                        [this,Id=Part.Id]{ return ToggleMember(Id, true); }, Gold)];
                Rows->AddSlot().Padding(0,2)[Row];
            }
        }
        auto Actions = SNew(SHorizontalBox);
        if (!bChooseTarget)
        {
            if (Edited.Id.IsValid())
                Actions->AddSlot().AutoWidth()[BlueprintButton(ConfirmOverwrite.IsValid() ? PanelText(TEXT("确认覆盖"),TEXT("Confirm")) : PanelText(TEXT("保存修改"),TEXT("Save changes")),
                    [this]{ return Save(false); }, ConfirmOverwrite.IsValid() ? Alert : Cyan)];
            Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Edited.Id.IsValid() ? PanelText(TEXT("另存副本"),TEXT("Save as")) : PanelText(TEXT("保存组合"),TEXT("Save")),
                [this]{ return Save(true); }, Cyan, "BlueprintSave")];
            if (Entries.ContainsByPredicate([](const auto& Item){ return Item.Error.IsEmpty(); }))
                Actions->AddSlot().AutoWidth()[BlueprintButton(PanelText(TEXT("覆盖已有…"),TEXT("Overwrite…")), [this]
                {
                    bChooseTarget = true;
                    Notice = TEXT("选择要替换的本机设计");
                    Refresh();
                    return FReply::Handled();
                })];
        }
        Actions->AddSlot().AutoWidth()[BlueprintButton(PanelText(TEXT("返回"),TEXT("Back")), [this]{ return Back(); })];
        Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(PanelText(TEXT("退出"),TEXT("Exit")), [this]{ return Exit(); })];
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
            }
        }
        const bool bGroups = AssemblyDraft && !bChooseTarget;
        const TSharedRef<SWidget> Content = bGroups ? AssemblyEditor() : StaticCastSharedRef<SWidget>(Rows);
        if (Result == EPlacement::Ready)
            Hint += BuildText::English() ?
                FString::Printf(TEXT("   ·   %d groups"),Draft.Groups.Num()) :
                FString::Printf(TEXT("   ·   %d 组"),Draft.Groups.Num());
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,3)[Filters]
            + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(bChooseTarget ? PanelText(TEXT("选择覆盖目标"),TEXT("Choose a design to overwrite")) : bGroups ?
                BuildText::Label(TEXT("组合编辑"),TEXT("Edit groups")).ToString() : PanelText(TEXT("定制组合   ·   选择要保留的构件"),TEXT("Customize   ·   Select the pieces to keep")), Cyan, 15)]
            + SVerticalBox::Slot().AutoHeight().Padding(0,10)
            [
                SAssignNew(TitleBox, SEditableTextBox).Tag("BlueprintName")
                .Text(FText::FromString(Title)).HintText(BuildText::Label(TEXT("组合名称，最多 32 个字符"),TEXT("Design name, up to 32 characters")))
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
            Bar->AddSlot().AutoWidth()[BlueprintButton(PanelText(TEXT("编辑选区"),TEXT("Edit set")), [this]
            {
                if (Source.Parts.IsEmpty()) Notice = TEXT("请先单击或拖框选择方材");
                else return Switch(EMode::Edit);
                return FReply::Handled();
            }, Cyan,"BlueprintCaptureEdit")];
        }
        else if (VolumeBase)
        {
            Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("−"),[this]{ return AdjustLayers(-1); },Cyan,"LayersMinus")];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 层 +"),TEXT("{0} layers +")),Alignment.Layers).ToString(),
                [this]{ return AdjustLayers(1); },Cyan,"LayersPlus")];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 确认"),TEXT("{0} Confirm")),View->Preferences->Label(EKeys::Enter)).ToString(),
                [this]{ return ConfirmVolume(); },Gold,"BuildConfirm")];
        }
        else if (RefitSerial)
        {
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 确认改造"),TEXT("{0} Apply changes")),View->Preferences->Label(EKeys::Enter)).ToString(),
                [this]
                {
                    if (Candidate && bCandidateReady && !Operation && !bRefitSent) Aim(true);
                    return FReply::Handled().SetUserFocus(View->AsShared());
                },Gold,"BuildRefitConfirm")];
        }
        else
        {
            Bar->AddSlot().AutoWidth()[BlueprintButton(PanelText(TEXT("旋转 90°"),TEXT("Rotate 90°")),
                [this]{ return Adjust(1); })];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(bMirror ? PanelText(TEXT("取消镜像"),TEXT("Unmirror")) : PanelText(TEXT("镜像"),TEXT("Mirror")), [this]
            {
                if (Operation || bPressed) return FReply::Handled();
                bMirror = !bMirror;
                Candidate.Reset();
                NextUpdate = 0;
                Refresh();
                return FReply::Handled();
            }, Cyan, "BlueprintMirror")];
        }
        Bar->AddSlot().AutoWidth()[BlueprintButton(PanelText(TEXT("返回"),TEXT("Back")), [this]{ return Back(); })];
        Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(PanelText(TEXT("退出"),TEXT("Exit")), [this]{ return Exit(); })];
        if (View->Preferences->On(GH::Options::EId::Hints))
        {
            const auto Controls = FText::Format(BuildText::Label(TEXT("{0} 光标 / 环视   ·   {1} 转镜   ·   按住 {2} 自由"),
                TEXT("{0} Cursor / look   ·   {1} Orbit   ·   Hold {2} Free")),View->Preferences->Label(EKeys::P),
                View->Preferences->Label(EKeys::RightMouseButton),View->Preferences->Label(EKeys::Z));
            Bar->AddSlot().VAlign(VAlign_Center)[BlueprintLabel(Controls.ToString(),Muted,10)];
        }
        if (Mode != EMode::Place || RefitSerial || VolumeBase) return Bar;
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[Bar]
            + SVerticalBox::Slot().AutoHeight().Padding(0,4)[Alignment.Modes([this]
            {
                Candidate.Reset();
                NextUpdate = 0;
            },false,View->Preferences)]
            + SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()[FBuildAlignment::Controls([this](EAlignmentCommand Command)
                {
                    if (Operation || bPressed || Registering) return FReply::Handled();
                    Alignment.Adjust(Command);
                    Candidate.Reset();
                    NextUpdate = 0;
                    Aim(false);
                    return FReply::Handled().SetUserFocus(View->AsShared());
                })]
                + SHorizontalBox::Slot().AutoWidth().Padding(5,0)[View->BuildSectionButton()]
            ];
    }
}
