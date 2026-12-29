#include "UI/Building/SGHBlueprintPanel.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UI/SGHMovableWindow.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/Building/GHConstructionBar.h"
#include "Building/GHBlueprintComponent.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHBuildPresets.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Inventory/GHStock.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/GHUIStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SBuildSurface.h"
#include "Camera/GHCamera.h"
#include "UI/Building/GHBlueprintControls.h"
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
        TSharedRef<SWidget> BlueprintLabel(const FString& Value, FLinearColor Tint = UIStyle::Light, int32 Size = 11)
        {
            const auto Text = UIStyle::MakeCaption(FText::FromString(Value), Size, Tint);
            Text->SetAutoWrapText(true);
            return Text;
        }

        const auto BlueprintButton = EditorButtons(FMargin(10,6));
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
        PartMaterials.Init(1,Module::Catalog().Num()+BuildPresets::Count);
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
        // 普通开关保留目录位置，只有显式框选才指定返回构件页。
        if (bCapture) Tab = ETab::Parts;
        Notice.Reset();
        return bCapture ? Record() : Switch(EMode::Browse);
    }

    bool SBlueprintPanel::Typing() const
    {
        return CancelStockDrop.IsBound() || (TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants()));
    }

    void SBlueprintPanel::Close()
    {
        Session.Close(Service());
        bSelecting = false;
        Picking.Reset();
        Mode = EMode::Closed;
        HeldPlate = {};
        if (Hotbar)
        {
            Hotbar->Model().Select({});
            Hotbar->Model().ClearTarget();
        }
        AssemblyDraft.Reset();
        Preview.Clear();
        Selected = {};
        Edited = {};
        CancelStockDrop.Unbind();
        TitleBox.Reset();
        SetVisibility(EVisibility::Collapsed);
        PanelBody.Reset();
        ChildSlot[SNullWidget::NullWidget];
    }

    FReply SBlueprintPanel::Exit()
    {
        if (Mode == EMode::Plate) return Back();
        Close();
        return View->SwitchBlueprintMode(false);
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
        if (Browsing() && Replacing != INDEX_NONE) return SelectTab(ETab::Parts);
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
        const bool bEntering = !Active();
        Mode = Next;
        if (!Browsing()) Replacing = INDEX_NONE;
        Picking.Reset();
        if (Placing()) Session.ResetPlacement();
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
        auto Reply = View->SwitchBlueprintMode(bEntering);
        if (Mode == EMode::Browse)
        {
            Hotbar->Model().Select({});
            Hotbar->Model().ClearTarget();
            // 目录关闭期间设计可能被改名、重排或删除。换材页按设计身份恢复。
            const int32 Row = Replacing-PartMaterials.Num();
            const FGuid Id = Entries.IsValidIndex(Row) ? Entries[Row].Id : FGuid{};
            Entries = Library.List();
            if (Row >= 0)
            {
                const int32 Found = Entries.IndexOfByPredicate([Id](const auto& Entry){ return Entry.Id == Id; });
                Replacing = Found == INDEX_NONE ? INDEX_NONE : PartMaterials.Num()+Found;
            }
            Selected = {};
            Hotbar->Model().ReloadDesigns(Entries);
        }
        Refresh();
        return Reply;
    }

    void SBlueprintPanel::Refresh()
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_BlueprintPanel);
        using namespace GH::UIStyle;
        CancelStockDrop.Unbind();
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
        {
            Rows->AddSlot().AutoHeight()
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)[Content]
            ];
            ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(18,22,18,Session.Quick() ? 116 : 22)
            [
                SNew(SBox).WidthOverride(870.f)
                [SNew(SBorder).BorderImage(Frame()).Padding(5).Cursor(EMouseCursor::Default)[Rows]]
            ];
            PanelBody = ChildSlot.GetWidget();
            return;
        }
        // 窗口外仍可取点、转镜和拖放到快捷栏，仅面板本身挡住场景输入。
        const bool bEdit = Mode == EMode::Edit;
        const FName WindowId = bEdit ? "BuildEditor" : Browsing() ? "BuildCatalog" : "BuildPlate";
        const auto Body = SNew(SBox).WidthOverride(bEdit ? 640.f : 328.f).Padding(15,12,15,15)[Rows];
        PanelBody = Body;
        ChildSlot.HAlign(HAlign_Fill).VAlign(VAlign_Fill).Padding(0)
        [
            SNew(SGHMovableWindow,Preferences,WindowId).Anchor(FVector2D(bEdit ? 0. : 1.,.5))
            .Inset(bEdit ? FMargin(18,22) : FMargin(18,74,18,112)).BlockClicks(!bEdit)[Body]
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
            Notice = BuildText::String(TEXT("再次点击删除本机构件，已放的建筑保留"),TEXT("Click again to remove the design. Placed structures are kept."));
        }
        else
        {
            ConfirmDelete.Invalidate();
            const auto* Entry = Entries.FindByPredicate([Id](const auto& Item){ return Item.Id == Id; });
            if (Entry && Library.Remove(*Entry, Notice)) Notice = BuildText::String(TEXT("已删除构件"),TEXT("Design deleted"));
            Replacing = INDEX_NONE;
            Entries = Library.List();
            Hotbar->Model().ReloadDesigns(Entries);
        }
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Pick(const Pack::FBinding& Choice, const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton || Picking || !Browsing() || !View->BuildCamera().Active()) return FReply::Handled();
        Picking = Choice;
        PickStart = Mouse.GetScreenSpacePosition();
        return FReply::Handled().CaptureMouse(SharedThis(this));
    }

    FReply SBlueprintPanel::OnMouseMove(const FGeometry&,const FPointerEvent& Mouse)
    {
        if (!Picking || !View->BuildCamera().Active()) return FReply::Unhandled();
        const FVector2D Point = Mouse.GetScreenSpacePosition();
        if (!Pack::Dragged(PickStart,Point) || OverPanel(Point))
        {
            Hotbar->Model().ClearTarget();
            Hint.Reset();
            return FReply::Handled();
        }
        Hotbar->PointAt(Point,*Picking);
        Hint = Hotbar->Model().CanDropHere() ? BuildText::String(TEXT("松开绑定快捷格"),TEXT("Release to bind")) :
            BuildText::String(TEXT("拖到下方数字格，或点选后在场景中预览"),TEXT("Drag to a number slot or click to preview"));
        return FReply::Handled();
    }

    void SBlueprintPanel::OnMouseCaptureLost(const FCaptureLostEvent&)
    {
        CancelPick();
    }

    void SBlueprintPanel::CancelPick()
    {
        if (Picking) Hint.Reset();
        Picking.Reset();
        if (Hotbar) Hotbar->Model().ClearTarget();
    }

    FReply SBlueprintPanel::OnMouseButtonUp(const FGeometry&,const FPointerEvent& Mouse)
    {
        if (!Picking || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        const auto Choice = *Picking;
        CancelPick();
        if (!HasMouseCapture()) return FReply::Handled();
        // 切镜和松键可能落在同一帧，宿主还没来得及 Tick。
        if (!Browsing() || !View->BuildCamera().Active()) return FReply::Handled().ReleaseMouseCapture();
        const FVector2D Point = Mouse.GetScreenSpacePosition();
        auto Reply = FReply::Handled().ReleaseMouseCapture().SetUserFocus(View->AsShared());
        // 可移动目录可能覆盖快捷栏。单击只选中目录项，拖出目录后才允许绑定。
        if (!Pack::Dragged(PickStart,Point)) return View->UseChoice(Choice).ReleaseMouseCapture();
        if (!OverPanel(Point) && Hotbar->PointAt(Point,Choice))
        {
            const bool bBound = Hotbar->BindChoice(Choice);
            Hotbar->Model().ClearTarget();
            Notice = bBound ? BuildText::String(TEXT("已绑定快捷栏"),TEXT("Bound to hotbar")) :
                BuildText::String(TEXT("请拖入数字格内"),TEXT("Drop inside a slot"));
        }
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
        using namespace GH::UIStyle;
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
            Actions->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Edited.Id.IsValid() ? BuildText::String(TEXT("另存副本"),TEXT("Save as")) : BuildText::String(TEXT("保存构件"),TEXT("Save")),
                [this]{ return Save(true); }, Cyan, "BlueprintSave")];
            if (!Entries.IsEmpty())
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
        const auto Heading = BlueprintLabel(bChooseTarget ? BuildText::String(TEXT("选择覆盖目标"),TEXT("Choose a design to overwrite")) : bGroups ?
            BuildText::String(TEXT("组合编辑"),TEXT("Edit groups")) : BuildText::String(TEXT("定制构件   ·   选择要保留的零件"),TEXT("Customize   ·   Select the pieces to keep")), Cyan, 15);
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[SGHMovableWindow::TitleBar(Heading,FOnClicked::CreateSP(this,&SBlueprintPanel::Exit))]
            + SVerticalBox::Slot().AutoHeight().Padding(0,3)[Filters]
            + SVerticalBox::Slot().AutoHeight().Padding(0,10)
            [
                SAssignNew(TitleBox, SEditableTextBox).Tag("BlueprintName")
                .Text(FText::FromString(Title)).HintText(BuildText::Label(TEXT("构件名称，最多 32 个字符"),TEXT("Design name, up to 32 characters")))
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
        using namespace GH::UIStyle;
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
        else if (Session.NeedsConfirmation())
        {
            const bool bVolume = Session.Volume().IsSet();
            if (bVolume)
            {
                Bar->AddSlot().AutoWidth()[BlueprintButton(TEXT("−"),[this]{ return AdjustLayers(-1); },Cyan,"LayersMinus")];
                Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(
                    FText::Format(BuildText::Label(TEXT("{0} 层 +"),TEXT("{0} layers +")),Session.Volume()->Layers).ToString(),
                    [this]{ return AdjustLayers(1); },Cyan,"LayersPlus")];
            }
            const auto ConfirmText = TAttribute<FText>::CreateLambda([this,bVolume] {
                const auto Format = bVolume ? BuildText::Label(TEXT("{0} 确认"),TEXT("{0} Confirm")) :
                    BuildText::Label(TEXT("{0} 确认改造"),TEXT("{0} Apply changes"));
                return FText::Format(Format,Preferences->Label(EKeys::Enter));
            });
            Bar->AddSlot().AutoWidth().Padding(5,0)[ActionButton(bVolume ? "BuildConfirm" : "BuildRefitConfirm",
                ConfirmText,[this]{ return Confirm(); },Gold,FMargin(10,6))];
        }
        else
        {
            Bar->AddSlot().AutoWidth()[AlignmentControls(Session.Alignment, false, [this]{ InvalidateCandidate(); })];
            Bar->AddSlot().AutoWidth().Padding(4,0)[BlueprintButton(Session.Alignment.Mirrored() ? BuildText::String(TEXT("取消镜像"),TEXT("Unmirror")) :
                BuildText::String(TEXT("镜像"),TEXT("Mirror")), [this]
            {
                if (Session.Submitted() || Held()) return FReply::Handled();
                Session.Alignment.ToggleMirror();
                InvalidateCandidate();
                Refresh();
                return FReply::Handled();
            }, Cyan, "BlueprintMirror")];
        }
        Bar->AddSlot().AutoWidth()[BlueprintButton(BuildText::String(TEXT("返回"),TEXT("Back")), [this]{ return Back(); })];
        Bar->AddSlot().AutoWidth().Padding(5,0)[BlueprintButton(BuildText::String(TEXT("退出"),TEXT("Exit")), [this]{ return Exit(); })];
        if (Mode != EMode::Place || Session.RefitId() || Session.Volume()) return Bar;
        return AlignmentToolbar(Session.Alignment, View,Preferences,[this]
        {
            return Session.Alignment.Mirrored() ? BuildText::Label(TEXT("镜像组合"),TEXT("Mirrored set")) :
                BuildText::Label(TEXT("组合件"),TEXT("Set"));
        },Bar);
    }
}
