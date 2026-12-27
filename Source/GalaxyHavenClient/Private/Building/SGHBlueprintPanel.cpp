#include "Building/SGHBlueprintPanel.h"
#include "Settings/GHPlayerSettings.h"
#include "Building/GHConstructionBar.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/GHStock.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/SBuildSurface.h"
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

    }

    FString SBlueprintPanel::PieceLabel(const FPiece& Part)
    {
        return FString::Printf(TEXT("%s · %.2f m"),*BuildText::Material(Part.Spec.Material).ToString(),
            Module::SpanCm(Part.Spec)/100.);
    }

    void SBlueprintPanel::Construct(const FArguments& Args, SBuildSurface* Owner)
    {
        View = Owner;
        Player = Args._Player;
        Preferences = Args._Preferences;
        Hotbar = Args._Hotbar;
        Placements = Args._Placements;
        Focus = Args._Focus;
        SetTag("BlueprintPanel");
        SetVisibility(EVisibility::Collapsed);
    }

    UGHBlueprintComponent* SBlueprintPanel::Service() const
    {
        return Player.IsValid() ? Player->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
    }

    const AGHGalaxyGameState* SBlueprintPanel::State() const
    {
        return Player.IsValid() ? Player->GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr;
    }

    FReply SBlueprintPanel::Open(bool bCapture)
    {
        Tab = bCapture || Quick() ? ETab::Personal : ETab::Stock;
        Notice.Reset();
        return bCapture ? Record() : Switch(EMode::Browse);
    }

    bool SBlueprintPanel::Typing() const
    {
        return TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants());
    }

    void SBlueprintPanel::Close()
    {
        if (Active()) View->ResetBuildView();
        Session.Close(Service());
        bSelecting = false;
        Picking.Reset();
        Mode = EMode::Closed;
        PendingSet = INDEX_NONE;
        HeldPlate = {};
        Replacing = INDEX_NONE;
        if (Hotbar)
        {
            Hotbar->Model().Select({});
            Hotbar->Model().ClearTarget();
        }
        AssemblyDraft.Reset();
        Preview.Clear();
        Selected = {};
        Edited = {};
        TitleBox.Reset();
        SetVisibility(EVisibility::Collapsed);
        ChildSlot[SNullWidget::NullWidget];
    }

    FReply SBlueprintPanel::Exit()
    {
        if (Mode == EMode::Plate) return Back();
        // 骑乘等状态仍可浏览目录，关闭时不强制装备无法使用的工具。
        if (Browsing() && View->CanBuild())
        {
            if (Replacing != INDEX_NONE) return SelectTab(ETab::Personal);
            if (PendingSet != INDEX_NONE)
            {
                if (PendingSet < PresetCount) return UsePreset(PendingSet);
                return View->UseChoice(Hotbar->Model().DesignFor(Entries[PendingSet-PresetCount].Id));
            }
            if (Session.Quick()) return Switch(EMode::Place);
            const auto Choice = Pack::FBinding::Stock(Material,StockShape);
            return View->UseChoice(Choice);
        }
        Close();
        return View->SwitchBlueprintMode(true);
    }

    FReply SBlueprintPanel::Back()
    {
        Notice.Reset();
        if (Mode == EMode::Plate) return Switch(EMode::Place);
        if (Session.Volume())
        {
            Session.ResetPlacement();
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
        // 等待回执时允许返回另存。会话保留在途操作，再次应用仍要复核原现场版本。
        if (Session.RefitId() && Mode == EMode::Place && AssemblyDraft)
            return Switch(EMode::Edit);
        if (Mode == EMode::Edit && AssemblyDraft)
        {
            if (GroupPicker != EPicker::None)
                return PickDesign(EPicker::None);
            AssemblyDraft.Reset();
            ConfirmOverwrite.Invalidate();
            Refresh();
            return FReply::Handled().SetUserFocus(View->AsShared());
        }
        if (Mode == EMode::Edit && Selected.FromSite())
        {
            Selected.KeepSelected();
            return Switch(EMode::Capture);
        }
        return Switch(EMode::Browse);
    }

    FReply SBlueprintPanel::Switch(EMode Next)
    {
        const bool bFromCatalog = Browsing();
        Mode = Next;
        Replacing = INDEX_NONE;
        PendingSet = INDEX_NONE;
        if (Next == EMode::Place || Next == EMode::Plate || (Next == EMode::Browse && Session.Quick()))
            Session.ResetPlacement();
        else Session.Close(Service());
        bSelecting = false;
        if (Next == EMode::Browse || Next == EMode::Capture) AssemblyDraft.Reset();
        ConfirmDelete.Invalidate();
        ConfirmOverwrite.Invalidate();
        bChooseTarget = false;
        Preview.Clear();
        Hint.Reset();
        SurfacePoint.Reset();
        NextUpdate = 0;
        // 点击目录后保留光标，数字键快捷切换则沿用原镜头模式。
        auto Reply = View->SwitchBlueprintMode(!bFromCatalog && Quick());
        if (Mode == EMode::Browse)
        {
            if (!Session.Quick()) SetStock(Pack::FBinding::Stock(Material,StockShape).Spec);
            Entries = Library.List();
            Selected = {};
            Hotbar->Model().ReloadDesigns(Entries);
        }
        Refresh();
        return Reply;
    }

    void SBlueprintPanel::Refresh()
    {
        using namespace GH::ChartStyle;
        TitleBox.Reset();
        SetVisibility(EVisibility::SelfHitTestInvisible);
        const auto Content = Browsing() ? Browse() : Mode == EMode::Plate ? PlateEditor() :
            Mode == EMode::Edit ? Editor() : Toolbar();
        const auto Rows = SNew(SVerticalBox);
        if (!Aiming()) Rows->AddSlot().AutoHeight()[Content];
        Rows->AddSlot().AutoHeight()
        [
            SNew(STextBlock).AutoWrapText(true).Margin(FMargin(0,5))
            .Visibility_Lambda([this]{ return Hint.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
            .ColorAndOpacity_Lambda([this]() -> FSlateColor { return HasPlacementTarget() && !Session.CanConfirm() ? Alert : Cyan; })
            .Text_Lambda([this] { return FText::FromString(Hint); })
        ];
        Rows->AddSlot().AutoHeight()
        [
            SNew(STextBlock).ColorAndOpacity(Gold).AutoWrapText(true)
            .Visibility_Lambda([this]{ return Notice.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
            .Text_Lambda([this] { return FText::FromString(Notice); })
        ];
        if (Aiming())
            Rows->AddSlot().AutoHeight()
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)[Content]
            ];
        if (Browsing() || Mode == EMode::Plate)
        {
            static const FSlateRoundedBoxBrush Shell(FLinearColor(FColor(12,29,46,251)),16.f,
                FLinearColor(FColor(76,106,129,190)),1.f);
            ChildSlot.HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(18,74,18,112)
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                [
                    SNew(SBox).WidthOverride(328.f)
                    [
                        SNew(SBorder).BorderImage(&Shell).Padding(15,12,15,15).Cursor(EMouseCursor::Default)
                        .OnMouseButtonDown_Lambda([](const FGeometry&,const FPointerEvent&){ return FReply::Handled(); })
                        [Rows]
                    ]
                ]
            ];
            return;
        }
        ChildSlot.HAlign(Mode == EMode::Edit ? HAlign_Left : HAlign_Center).VAlign(Aiming() ? VAlign_Bottom : VAlign_Center)
        .Padding(18,22,18,Session.Quick() ? 116 : 22)
        [
            SNew(SBox).WidthOverride(Aiming() ? 870.f : 640.f)
            [
                SNew(SBorder).BorderImage(Frame()).Padding(Aiming() ? 5 : 15).Cursor(EMouseCursor::Default)[Rows]
            ]
        ];
    }

    FString SBlueprintPanel::Summary(const TArray<FPiece>& Parts) const
    {
        FConstructionCost Cost;
        const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        double Length = 0.;
        for (const auto& Part : Parts) Length += Module::SpanCm(Part.Spec);
        // 允许用长料代替已耗尽的短料，与落地时的整组报价使用同一份选料规则。
        const bool bReady = Bag && Stock::QuoteGroup(Bag->GetSnapshot().Stock,Parts,Cost);
        if (!bReady)
            for (const auto& Part : Parts)
                if (!Cost.AddPiece(Part)) return BuildText::String(TEXT("规格或材料不可用"),TEXT("Unavailable stock"));
        FString Result = FText::Format(BuildText::Label(TEXT("{0} 根"),TEXT("{0} pieces")),Parts.Num()).ToString();
        if (Bag && !bReady) Result += BuildText::String(TEXT(" · 缺料，原规格参考"),TEXT(" · Short of stock. Original sizes"));
        return Result + TEXT("   ·   ") + BuildText::Quote(Cost,Length);
    }

    FReply SBlueprintPanel::SelectTab(ETab Next)
    {
        if (Next == ETab::Stock && (Session.Quick() || PendingSet != INDEX_NONE))
            SetStock(Pack::FBinding::Stock(Material,StockShape).Spec);
        Tab = Next;
        Replacing = INDEX_NONE;
        ConfirmDelete.Invalidate();
        Notice.Reset();
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Remove(FGuid Id)
    {
        if (ConfirmDelete != Id)
        {
            ConfirmDelete = Id;
            Notice = BuildText::String(TEXT("再次点击删除本机组合，已放的建筑保留"),TEXT("Click again to remove the design. Placed structures are kept."));
        }
        else
        {
            ConfirmDelete.Invalidate();
            const auto* Entry = Entries.FindByPredicate([Id](const auto& Item){ return Item.Id == Id; });
            if (Entry && Library.Remove(*Entry, Notice)) Notice = BuildText::String(TEXT("已删除组合"),TEXT("Design deleted"));
            Replacing = INDEX_NONE;
            if (Session.Quick() || PendingSet >= PresetCount) SetStock(Pack::FBinding::Stock(Material,StockShape).Spec);
            Entries = Library.List();
            Hotbar->Model().ReloadDesigns(Entries);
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
        if ((FVector2D(Mouse.GetScreenSpacePosition()) - PickStart).SizeSquared() <= 64.) return FReply::Handled();
        Hotbar->PointAt(Mouse.GetScreenSpacePosition(),*Picking);
        Hint = Hotbar->Model().CanDropHere() ? BuildText::String(TEXT("松开绑定快捷格"),TEXT("Release to bind")) :
            BuildText::String(TEXT("拖到下方数字格，或点选后在场景中预览"),TEXT("Drag to a number slot or click to preview"));
        return FReply::Handled();
    }

    void SBlueprintPanel::OnMouseCaptureLost(const FCaptureLostEvent&)
    {
        if (Picking) Hint.Reset();
        Picking.Reset();
        if (Hotbar) Hotbar->Model().ClearTarget();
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
        if (Hotbar->PointAt(Point,Choice))
        {
            const bool bBound = Hotbar->BindChoice(Choice);
            Hotbar->Model().ClearTarget();
            Notice = bBound ? BuildText::String(TEXT("已绑定快捷栏"),TEXT("Bound to hotbar")) :
                BuildText::String(TEXT("请拖入数字格内"),TEXT("Drop inside a slot"));
            return Reply;
        }
        if ((Point-PickStart).SizeSquared() > 64.) return Reply;
        if (Choice.IsDesign()) return View->UseChoice(Choice).ReleaseMouseCapture();
        SetStock(Choice.Spec);
        Refresh();
        return Reply;
    }

    int32 SBlueprintPanel::PageStart(const TSharedRef<SScrollBox>& Rows,int32 Count,bool bGroups)
    {
        const int32 Pages = FMath::Max(1,FMath::DivideAndRoundUp(Count,RowsPerPage));
        int32& Current = bGroups ? GroupPage : MemberPage;
        Current = FMath::Clamp(Current,0,Pages-1);
        if (Pages == 1) return 0;
        const auto Flip = [this,bGroups,Pages](int32 Step)
        {
            if (bGroups && !AssemblyDraft) return FReply::Handled();
            int32& Page = bGroups ? GroupPage : MemberPage;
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
        FBlueprintDesign Selection;
        const auto Result = AssemblyDraft ? EPlacement::Ready : Selected.Read(Selection,State());
        const auto& Draft = AssemblyDraft ? AssemblyDraft->Design : Selection;
        Hint = Result == EPlacement::Ready ? Summary(Draft.Parts) :
            FString::Printf(TEXT("已勾选 %d 件   ·   %s"), Selected.Ids.Num(), *PlacementMessage(Result).ToString());
        if (bChooseTarget)
        {
            for (const auto& Item : Entries)
            {
                if (!Item.Error.IsEmpty()) continue;
                Rows->AddSlot().Padding(0,3)[BlueprintButton(Item.Name + TEXT("   ·   ") + Summary(Item.Design.Parts),
                    [this,Target=Item.OverwriteTarget()]
                    {
                        Edited = Target;
                        ConfirmOverwrite = Edited.Id;
                        bChooseTarget = false;
                        Notice = TEXT("再次确认覆盖「") + Edited.Name + TEXT("」，已放的建筑保留");
                        Refresh();
                        return FReply::Handled();
                    })];
            }
        }
        else if (!AssemblyDraft)
        {
            const int32 First = PageStart(Rows,Selected.Source.Parts.Num(),false);
            const TSet<int32> Included(Selected.Ids);
            for (int32 I = First; I < FMath::Min(First+RowsPerPage,Selected.Source.Parts.Num()); ++I)
            {
                const auto& Part = Selected.Source.Parts[I];
                const bool bIncluded = Included.Contains(Part.Id);
                const FString Caption = PieceLabel(Part);
                const FString Label = FString::Printf(TEXT("%s   #%d   %s"), bIncluded ? TEXT("✓") : TEXT("○"), Part.Id, *Caption);
                auto Row = SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()[BlueprintButton(Label,
                        [this,Id=Part.Id]{ return ToggleMember(Id, false); }, bIncluded ? Cyan : Muted)];
                if (bIncluded)
                    Row->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Selected.Base == Part.Id ? BuildText::String(TEXT("当前基准"),TEXT("Base")) : BuildText::String(TEXT("设为基准"),TEXT("Use as base")),
                        [this,Id=Part.Id]{ return ToggleMember(Id, true); }, Gold)];
                Rows->AddSlot().Padding(0,2)[Row];
            }
        }
        auto Actions = SNew(SHorizontalBox);
        if (!bChooseTarget)
        {
            if (Edited.Id.IsValid())
                Actions->AddSlot().AutoWidth()[BlueprintButton(ConfirmOverwrite.IsValid() ? BuildText::String(TEXT("确认覆盖"),TEXT("Confirm")) : BuildText::String(TEXT("保存修改"),TEXT("Save changes")),
                    [this]{ return Save(false); }, ConfirmOverwrite.IsValid() ? Alert : Cyan)];
            Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Edited.Id.IsValid() ? BuildText::String(TEXT("另存副本"),TEXT("Save as")) : BuildText::String(TEXT("保存组合"),TEXT("Save")),
                [this]{ return Save(true); }, Cyan, "BlueprintSave")];
            if (Entries.ContainsByPredicate([](const auto& Item){ return Item.Error.IsEmpty(); }))
                Actions->AddSlot().AutoWidth()[BlueprintButton(BuildText::String(TEXT("覆盖已有…"),TEXT("Overwrite…")), [this]
                {
                    bChooseTarget = true;
                    Notice = TEXT("选择要替换的本机设计");
                    Refresh();
                    return FReply::Handled();
                })];
        }
        Actions->AddSlot().AutoWidth()[BlueprintButton(BuildText::String(TEXT("返回"),TEXT("Back")), [this]{ return Back(); })];
        Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(BuildText::String(TEXT("退出"),TEXT("Exit")), [this]{ return Exit(); })];
        auto Filters = SNew(SHorizontalBox);
        if (!bChooseTarget)
        {
            if (AssemblyDraft)
            {
                if (Selected.FromSite())
                    Filters->AddSlot().AutoWidth()[BlueprintButton(
                        BuildText::String(TEXT("应用到现场…"),TEXT("Preview on site")),
                        [this]{ return Refit(); }, Gold, "AssemblyRefit")];
            }
            else
            {
                Filters->AddSlot().AutoWidth().Padding(0,0,4,0)[BlueprintButton(
                    BuildText::String(TEXT("组合编辑"),TEXT("Edit groups")),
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
            + SVerticalBox::Slot().AutoHeight()[BlueprintLabel(bChooseTarget ? BuildText::String(TEXT("选择覆盖目标"),TEXT("Choose a design to overwrite")) : bGroups ?
                BuildText::String(TEXT("组合编辑"),TEXT("Edit groups")) : BuildText::String(TEXT("定制组合   ·   选择要保留的构件"),TEXT("Customize   ·   Select the pieces to keep")), Cyan, 15)]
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
            Bar->AddSlot().AutoWidth()[BlueprintButton(BuildText::String(TEXT("编辑选区"),TEXT("Edit set")), [this]
            {
                if (Selected.Source.Parts.IsEmpty()) Notice = TEXT("请先单击或拖框选择方材");
                else return Switch(EMode::Edit);
                return FReply::Handled();
            }, Cyan,"BlueprintCaptureEdit")];
        }
        else if (Session.Volume())
        {
            Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("−"),[this]{ return AdjustLayers(-1); },Cyan,"LayersMinus")];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 层 +"),TEXT("{0} layers +")),Session.Volume()->Layers).ToString(),
                [this]{ return AdjustLayers(1); },Cyan,"LayersPlus")];
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 确认"),TEXT("{0} Confirm")),Preferences->Label(EKeys::Enter)).ToString(),
                [this]{ return Confirm(); },Gold,"BuildConfirm")];
        }
        else if (Session.RefitId())
        {
            Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                FText::Format(BuildText::Label(TEXT("{0} 确认改造"),TEXT("{0} Apply changes")),Preferences->Label(EKeys::Enter)).ToString(),
                [this]{ return Confirm(); },Gold,"BuildRefitConfirm")];
        }
        else
        {
            Bar->AddSlot().AutoWidth()[AlignmentControls(Session.Alignment, false, [this](EAlignmentCommand Command)
            {
                if (Session.Busy() || Held()) return FReply::Handled();
                Session.Alignment.Adjust(Command);
                InvalidateCandidate();
                Aim();
                return FReply::Handled().SetUserFocus(View->AsShared());
            },[this]{ InvalidateCandidate(); })];
            Bar->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Session.bMirror ? BuildText::String(TEXT("取消镜像"),TEXT("Unmirror")) :
                BuildText::String(TEXT("镜像"),TEXT("Mirror")), [this]
            {
                if (Session.Submitted() || Held()) return FReply::Handled();
                Session.bMirror = !Session.bMirror;
                InvalidateCandidate();
                Refresh();
                return FReply::Handled();
            }, Cyan, "BlueprintMirror")];
            Bar->AddSlot().AutoWidth().Padding(0,0,4,0)[View->BuildSectionButton()];
        }
        Bar->AddSlot().AutoWidth()[BlueprintButton(BuildText::String(TEXT("返回"),TEXT("Back")), [this]{ return Back(); })];
        Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(BuildText::String(TEXT("退出"),TEXT("Exit")), [this]{ return Exit(); })];
        if (Mode != EMode::Place || Session.RefitId() || Session.Volume()) return Bar;
        return AlignmentToolbar(Session.Alignment, View,Preferences,[this]
        {
            return Session.bMirror ? BuildText::Label(TEXT("镜像组合"),TEXT("Mirrored set")) :
                BuildText::Label(TEXT("组合件"),TEXT("Set"));
        },Bar);
    }
}
