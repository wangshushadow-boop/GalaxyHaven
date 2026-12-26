#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildText.h"
#include "Building/GHBlueprintComponent.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"
#include "Widgets/Input/SEditableTextBox.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Key(const FKeyEvent& Event)
    {
        const FKey K = Event.GetKey();
        if (Typing())
            return K == EKeys::Escape ? FReply::Handled().SetUserFocus(View->AsShared()) : FReply::Handled();
        if (K == EKeys::Escape) return Event.IsRepeat() ? FReply::Handled() : Back();
        if ((Quick() || Browsing()) && (K == EKeys::One || K == EKeys::Two || K == EKeys::Three || K == EKeys::Four ||
            K == EKeys::Five || K == EKeys::Six || K == EKeys::Seven || K == EKeys::Eight ||
            K == EKeys::Nine || K == EKeys::Zero)) return FReply::Unhandled();
        if (!Aiming()) return FReply::Handled();
        if (K == EKeys::Enter && RefitSerial)
        {
            if (!Event.IsRepeat() && Candidate && bCandidateReady && !Operation && !bRefitSent) Aim(true);
            return FReply::Handled();
        }
        if (K == EKeys::Enter && VolumeBase) return Event.IsRepeat() ? FReply::Handled() : ConfirmVolume();
        if (K == EKeys::Z && !Event.IsRepeat()) { HoldFree(true); return FReply::Handled(); }
        if (K == EKeys::P && !Event.IsRepeat()) return View->MouseLook(!View->IsMouseLook());
        if ((K == EKeys::LeftAlt || K == EKeys::RightAlt) && !Event.IsRepeat() &&
            !bPressed && !VolumeBase && !RefitSerial && !Operation && Mode == EMode::Place)
        {
            Alignment.Adjust(EAlignmentCommand::Auto);
            Candidate.Reset();
            NextUpdate = 0;
            return FReply::Handled();
        }
        // 仅透传移动和视角键。建造、武器、交互和翻滚快捷键不会同时触发。
        if (K == EKeys::W || K == EKeys::S || K == EKeys::A || K == EKeys::D ||
            K == EKeys::Up || K == EKeys::Down || K == EKeys::Left || K == EKeys::Right ||
            K == EKeys::Home || K == EKeys::LeftShift || K == EKeys::RightShift ||
            K == EKeys::SpaceBar || K == EKeys::C) return FReply::Unhandled();
        return FReply::Handled();
    }

    void SBlueprintPanel::HoldFree(bool bHeld)
    {
        if (Alignment.bOverride == bHeld) return;
        Alignment.bOverride = bHeld;
        if (Mode == EMode::Place && !VolumeBase && !bPressed && !RefitSerial)
        {
            Candidate.Reset();
            NextUpdate = 0;
        }
    }

    FReply SBlueprintPanel::AdjustLayers(int32 Step)
    {
        if (!VolumeBase || Operation) return FReply::Handled();
        Alignment.Layers = FMath::Clamp(Alignment.Layers+Step,1,Construction::MaxSide);
        Candidate.Reset();
        Refresh();
        Aim(false);
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FReply SBlueprintPanel::ConfirmVolume()
    {
        if (VolumeBase && !Operation && Candidate && bCandidateReady) Aim(true);
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FBuildAlignment* SBlueprintPanel::RotationTarget()
    {
        return Mode == EMode::Place && !bPressed && !VolumeBase && !RefitSerial && !Operation && !Typing()
            ? &Alignment : nullptr;
    }

    FReply SBlueprintPanel::Press(const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return Back();
        if (!Aiming() || bPressed || VolumeBase || RefitSerial || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Handled();
        const bool bLook = View->IsMouseLook();
        View->PressPoint = View->LastPoint = bLook ? View->AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        if (ChildSlot.GetWidget()->GetCachedGeometry().IsUnderLocation(View->PressPoint) ||
            (!bLook && OverBadge(View->PressPoint))) return FReply::Handled();
        if (Mode == EMode::Place)
        {
            if (Operation || Registering || !bCandidateReady || !Candidate) return FReply::Handled();
            // 按下时重新确认当前光标对应的宿主，不能锁定刷新间隔内的旧预览。
            const auto Shown = *Candidate;
            Aim(false);
            if (!MatchesPreview(Shown)) return FReply::Handled();
            Locked = Candidate;
            NextUpdate = 0;
        }
        bPressed = true;
        return bLook ? FReply::Handled() : View->CapturePress();
    }

    FReply SBlueprintPanel::Release(const FPointerEvent& Mouse)
    {
        if (!bPressed || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Handled();
        const bool bLook = View->IsMouseLook();
        if (!bLook) View->LastPoint = Mouse.GetScreenSpacePosition();
        if (View->HasMouseCapture() && View->HasKeyboardFocus())
        {
            if (Selecting() && FBuildGesture::Moved(View->PressPoint, View->LastPoint, 4., View->Preferences->Get(Options::EId::Scale)))
                SelectBox(View->PressPoint, View->LastPoint);
            else if (Mode == EMode::Capture || Locked) Aim(true);
        }
        CancelPress();
        View->PointerState.Reset();
        if (VolumeBase) return View->MouseLook(false);
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }

    void SBlueprintPanel::RememberSetSize(const FBlueprintDesign& Design)
    {
        SetSize = Design.Parts.Num();
    }

    void SBlueprintPanel::FinishPlacement()
    {
        if (Operation && SubmittedBy == View->Walker) View->Placements.Finish(Operation);
        Operation = 0;
        SubmittedBy.Reset();
        Candidate.Reset();
    }

    void SBlueprintPanel::Poll()
    {
        const auto* Component = Service();
        if (Registering && Component && Component->Completed() >= Registering)
        {
            const auto Result = Component->Result();
            Registering = 0;
            Notice = Result == EPlacement::Ready ? FString() :
                    BuildText::Label(TEXT("登记失败，请返回后重试   ·   "),TEXT("Registration failed. Go back and retry   ·   ")).ToString() +
                        BuildText::Reason(Result).ToString();
            NextUpdate = 0;
        }
        if (Operation && (SubmittedBy != View->Walker ||
            (View->Placements.Pending() && View->Placements.Pending() != Operation)))
        {
            Notice = TEXT("施工角色或操作已切换，请核对现场");
            FinishPlacement();
        }
        if (Operation)
        {
            const auto& Reply = View->Walker->GetBuildReply();
            if (Reply.Operation == Operation)
            {
                const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
                const auto* Scene = State();
                // UpdateBuildFeedback 已轮询同一操作号。过期时不能由面板越过尚未追平的库存或现场。
                if (Reply.Result == EPlacement::Stale && View->Placements.Pending() == Operation)
                {
                    Notice = BuildText::Label(TEXT("现场已变化，等待建筑和库存同步"),
                        TEXT("Site changed. Syncing the building and inventory…")).ToString();
                }
                else if (Reply.Result != EPlacement::Ready)
                {
                    Notice = BuildText::Label(TEXT("施工失败   ·   "),TEXT("Rejected   ·   ")).ToString() +
                        BuildText::Reason(Reply.Result).ToString();
                    FinishPlacement();
                }
                else if (Bag && Scene && Scene->IsBuildingReady() && Scene->GetBuildRevision() >= Reply.Revision &&
                    Bag->GetSnapshot().Revision >= Reply.InventoryRevision)
                {
                    Notice = BuildText::Label(TEXT("本次施工已完成"),TEXT("Placement complete")).ToString();
                    FinishPlacement();
                }
                else Notice = BuildText::Label(TEXT("已收到回执，等待建筑和库存同步"),
                    TEXT("Confirmed. Syncing the building and inventory…")).ToString();
            }
        }
        if (FPlatformTime::Seconds() < Deadline) return;
        if (Registering)
        {
            if (Component && Component->UploadActive(Registering)) return;
            if (auto* Book = Service()) Book->CancelUpload(Registering);
            Registering = 0;
            Notice = BuildText::Label(TEXT("组合上传超时，请重新选择"),TEXT("Upload timed out. Select the design again.")).ToString();
        }
        if (Operation && View->Walker->GetBuildReply().Operation != Operation)
            Notice = BuildText::Label(TEXT("正在查询原施工回执"),TEXT("Checking the original request")).ToString();
    }

    void SBlueprintPanel::Update()
    {
        if (!Active() && !Registering && !Operation) return;
        if (!View->Player.IsValid() || !View->Walker.IsValid() || !View->Camera.IsValid() ||
            View->Walker->Health() <= 0 || View->Player->GetPawn() != View->Walker.Get())
        {
            Close();
            FinishPlacement();
            Registering = 0;
            return;
        }
        Poll();
        if (!Active()) return;
        const auto* Component = Service();
        const auto* Scene = State();
        if (!Component || !Scene || !Scene->IsBuildingReady())
        {
            Hint = BuildText::Label(TEXT("正在等待现场同步"),TEXT("Syncing the site…")).ToString();
            Candidate.Reset();
            Preview.Clear();
            return;
        }
        const double Now = FPlatformTime::Seconds();
        if (Now < NextUpdate) return;
        NextUpdate = Now + Debug::Read(Scene->GetWorld(), EGHParam::BlueprintRefresh);
        if (Aiming()) Aim(false);
        else if (Mode == EMode::Edit && SourceRevision != INDEX_NONE)
        {
            if (Scene->GetBuildRevision() == SourceRevision && Scene->GetTerrainRevision() == TerrainRevision)
                Highlight(*Scene, 0);
            else
            {
                Preview.Clear();
                Hint = TEXT("现场已变化，本草稿仍可保存到本机。请重新采集后编辑现场");
            }
        }
    }

    void SBlueprintPanel::Aim(bool bClick)
    {
        const auto* Scene = State();
        if (!Service() || !View->Walker.IsValid() || !View->Camera.IsValid() || !Scene ||
            !Scene->IsBuildingReady() || View->Walker->GetTraversal() != EGHTraversal::None ||
            !View->Walker->Actions().Allows(EGHMotion::Tool))
        {
            Candidate.Reset();
            Preview.Clear();
            return;
        }
        if (Mode == EMode::Place && RefitSerial &&
            (bRefitSent || Service()->Completed() != RefitSerial || Service()->Result() != EPlacement::Ready)) return;
        if (Mode == EMode::Place && (Registering || Operation || (bQuick &&
            (Service()->Completed() != QuickSerial || Service()->Result() != EPlacement::Ready)))) return;
        if (RefitSerial) return UpdatePlacement(*Scene,FVector::ZeroVector,FVector::UpVector,bClick);
        if (VolumeBase)
        {
            if (View->Walker->GetBuildArea().Contains(VolumeBase->Eye))
                return UpdatePlacement(*Scene, VolumeBase->Eye, VolumeBase->Aim, bClick);
            VolumeBase.Reset();
            Alignment.Layers = 1;
            Candidate.Reset();
            Notice = BuildText::Reason(EPlacement::TooFar).ToString();
            Refresh();
        }
        FVector2D Point = bPressed ? View->LastPoint : View->AimPoint();
        if (!View->IsMouseLook() && !bPressed && ChildSlot.GetWidget()->GetCachedGeometry().IsUnderLocation(Point))
        {
            if (!SurfacePoint || Mode != EMode::Place) return;
            Point = *SurfacePoint;
        }
        else if (!bPressed) SurfacePoint = Point;
        FVector Eye, Direction;
        const bool bDrag = bPressed && FBuildGesture::Moved(View->PressPoint,View->LastPoint,
            Debug::Read(Scene->GetWorld(),EGHParam::BuildPixels),View->Preferences->Get(Options::EId::Scale));
        if (!(bDrag ? View->AimRay(Point,Eye,Direction) : View->PlacementRay(Point,Eye,Direction)))
        {
            if (View->BuildPin == SGHPlanetView::EBuildPin::None) View->Construction.Focus.Reset();
            Candidate.Reset();
            Preview.Clear();
            Hint = BuildText::Label(TEXT("请瞄准施工范围内的可见表面"),TEXT("Aim at a visible surface within the build area")).ToString();
            return;
        }
        if (Mode == EMode::Capture) UpdateCapture(*Scene, Eye, Direction, bClick);
        else UpdatePlacement(*Scene, Eye, Direction, bClick, bDrag);
    }

    static bool SameAssemblyAnchor(const FGHBuildRequest& Shown, const FGHBuildRequest& Request)
    {
        // 数量与分区摘要随拖动变化，不参与按下时的基准比较。
        return Shown.ExpectedFloor.Equals(Request.ExpectedFloor,1.) &&
            Shown.Action == Request.Action && Shown.BlueprintId == Request.BlueprintId &&
            Shown.Revision == Request.Revision &&
            Shown.TerrainRevision == Request.TerrainRevision && Shown.PlacementRevision == Request.PlacementRevision &&
            Shown.InventoryRevision == Request.InventoryRevision && Shown.Turns == Request.Turns &&
            Shown.Twist.Equals(Request.Twist,1.e-6) && Shown.bFreeAlign == Request.bFreeAlign &&
            Shown.FaceOffset == Request.FaceOffset && Shown.bMirror == Request.bMirror &&
            Shown.TargetId == Request.TargetId &&
            Shown.HostId == Request.HostId &&
            Shown.LinkId == Request.LinkId && Shown.SupportDigest == Request.SupportDigest && Shown.LocalCm == Request.LocalCm;
    }

    bool SBlueprintPanel::MatchesPreview(const FGHBuildRequest& Request) const
    {
        // 终点必须与最后一次已显示且可施工的报价相同。基准还须与起按时一致。
        return bCandidateReady && Candidate && SameAssemblyAnchor(*Candidate, Request) &&
            Candidate->PartitionDigest == Request.PartitionDigest && Candidate->EndOffset == Request.EndOffset &&
            Candidate->Layers == Request.Layers && Candidate->Pattern == Request.Pattern &&
            (!Locked || SameAssemblyAnchor(*Locked, Request));
    }

    void SBlueprintPanel::UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick, bool bDrag)
    {
        const bool bLocked = Locked && bPressed && !RefitSerial;
        FVector EndAim = VolumeBase ? VolumeBase->EndAim : FVector::ZeroVector;
        if (bLocked)
        {
            if (bDrag) EndAim = View->DragEndAim(*Locked,Eye,Direction);
            Eye = Locked->Eye;
            Direction = Locked->Aim;
        }
        FGHBuildRequest Intent;
        Intent.Action = EGHBuildAction::Blueprint;
        Intent.BlueprintId = Service()->Handle();
        Intent.Eye = Eye;
        Intent.Aim = Direction;
        Intent.EndAim = EndAim;
        Intent.Turns = uint8(Alignment.Turns);
        Intent.bMirror = bMirror;
        Intent.FaceOffset = VolumeBase ? VolumeBase->FaceOffset : bLocked ? Locked->FaceOffset : Alignment.FaceOffset;
        Intent.Twist = Alignment.Twist;
        Intent.bFreeAlign = VolumeBase ? VolumeBase->bFreeAlign : bLocked ? Locked->bFreeAlign : Alignment.Free();
        Intent.Pattern = Alignment.Pattern;
        Intent.Layers = Alignment.Layers;
        if (Preview.Reuse(View->bPassivePreview && !bClick && Candidate.IsSet(),*View->Walker.Get(),Intent,
            View->BuildRotation ? Alignment.Axis : INDEX_NONE,bLocked || VolumeBase.IsSet(),RefitSerial)) return;

        FConstructionPlan Plan;
        FGHBuildRequest Request;
        auto Check = Service()->Preview(Intent.Eye,Intent.Aim,Intent.Turns,Intent.bMirror,Plan,Request,Intent.EndAim,
            Intent.FaceOffset,Intent.Twist,Intent.bFreeAlign,Intent.Pattern,Intent.Layers);
        if (!RefitSerial) View->UpdateBuildFocus(Request,Check);
        if (VolumeBase && Check == EPlacement::Ready && !SameAssemblyAnchor(*VolumeBase,Request))
            Check = EPlacement::Stale;
        if (Locked && Check == EPlacement::Ready && !SameAssemblyAnchor(*Locked, Request))
            Check = EPlacement::Stale;
        if (RefitSerial && (SourceRevision != Scene.GetBuildRevision() ||
            TerrainRevision != Scene.GetTerrainRevision() ||
            (Check == EPlacement::Ready && Request.TargetId != Selected.Base))) Check = EPlacement::Stale;
        const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
        const bool bReady = Check == EPlacement::Ready;
        const auto Color = bReady ? FLinearColor::Green : FLinearColor::Red;
        const auto& Parts = Plan.Built.IsEmpty() ? Plan.Added : Plan.Built;
        for (const auto& Part : Parts) Preview.Add(Part,Color);
        for (const auto& Part : Plan.Updated) Preview.Add(Part,Color);
        for (const auto& Part : Plan.Skipped) Preview.Add(Part,FLinearColor::Red);
        const int32 Total = Parts.Num() + Plan.Updated.Num();
        bool bHasRed = (!bReady && Total > 0) || !Plan.Skipped.IsEmpty();
        for (const int32 Index : Plan.Retired)
        {
            if (!Scene.GetHomePieces().IsValidIndex(Index)) continue;
            Preview.Add(Scene.GetHomePieces()[Index],FLinearColor::Red);
            bHasRed = true;
        }
        Preview.ReportPreview(bHasRed,RefitSerial ? TEXT("Refit") : TEXT("Blueprint"),Check,Plan,Request);
        const auto& Shown = Parts.IsEmpty() ? Plan.Skipped : Parts;
        const bool bGuides = View->Preferences->On(Options::EId::Guides);
        if (!Shown.IsEmpty())
        {
            Preview.MarkSurface(Shown[0],Scene.GetHomePieces(),View->Preferences->On(Options::EId::Grid),
                bGuides && Plan.Snap.Points.IsEmpty(),Color);
            if (View->BuildRotation)
            {
                const auto& Floor = Shown[0].Floor;
                const FVector Pivot = Plan.Snap.Points.IsEmpty() ? (Request.TargetId ? Request.Hit : Floor.GetLocation()) : Plan.Snap.Selected;
                Preview.MarkAxes(Pivot, Floor.GetRotation(), Alignment.Axis);
            }
        }
        if (bGuides) Preview.MarkSnap(Plan.Snap,*View->Camera.Get());
        Preview.Show(*View->Camera.Get(),true);
        // 复用件计入完整组数，只有新增件参与报价和损耗计算。
        const int32 Sets = RefitSerial || SetSize <= 0 ? 1 : (Plan.Added.Num() + Plan.ReusedCount) / SetSize;
        Hint = FText::Format(BuildText::Label(TEXT("可放 {0} 组"),TEXT("Ready {0} sets")),bReady ? Sets : 0).ToString();
        if (Plan.SkippedCount)
            Hint += FText::Format(BuildText::Label(TEXT("   跳过 {0}"),TEXT("   Skipped {0}")),Plan.SkippedCount).ToString();
        if (Plan.Shortage)
            Hint += FText::Format(BuildText::Label(TEXT("   缺料 {0}"),TEXT("   Short {0}")),Plan.Shortage).ToString();
        if (bReady)
        {
            if (Plan.ReusedCount > 0)
                Hint += FText::Format(BuildText::Label(TEXT("   新增 {0} 根   复用 {1} 根"),
                    TEXT("   New {0}   Reused {1}")),Plan.Added.Num(),Plan.ReusedCount).ToString();
            else
                Hint += FText::Format(BuildText::Label(TEXT("   共 {0} 根"),TEXT("   {0} pieces")),Total).ToString();
            Hint += TEXT("   ·   ") + CostText(Plan.Cost,Bag ? &Bag->GetSnapshot() : nullptr);
            double Length = 0.;
            for (const auto& Part : Plan.Added) Length += Module::SpanCm(Part.Spec);
            Hint += BuildText::Loss(Plan.Cost,Length);
            if (Plan.SkipReasons.Contains(EPlacement::NoChange))
                Hint += BuildText::Label(TEXT("   已跳过完全重合的组合"),TEXT("   Fully overlapping sets skipped")).ToString();
            if (Plan.bRisk) Hint += BuildText::Label(TEXT("   拆改后可能坍塌"),TEXT("   Changes may cause collapse")).ToString();
        }
        else if (Check == EPlacement::NoChange && !RefitSerial)
            Hint += BuildText::Label(TEXT("   ·   组合已完全重合，无需重复放置"),
                TEXT("   ·   All pieces are already in place")).ToString();
        else Hint += TEXT("   ·   ") + BuildText::Reason(Check).ToString();

        // 点击时重新求解。场景与私有版本变化后先展示新结果，不能收取上次预览未显示的费用。
        const bool bConfirm = bClick && bReady && !Operation && !View->Placements.Pending();
        if (!bConfirm || !MatchesPreview(Request))
        {
            Candidate = Request;
            bCandidateReady = bReady;
            if (bConfirm) Notice = BuildText::Label(TEXT("预览已更新，请再次确认"),TEXT("Preview changed. Confirm again.")).ToString();
            return;
        }
        // 拖动锁定底面后才调整层数。再次点击确认仍需重算并核对最后一次显示的报价。
        if (!VolumeBase && Request.Pattern == EGHBuildPattern::Volume && Request.EndAim.IsNormalized())
        {
            VolumeBase = Request;
            View->UnlockPlacement();
            Notice = BuildText::Label(TEXT("底面已锁定，调整层数后确认"),TEXT("Footprint locked. Adjust layers and confirm.")).ToString();
            Refresh();
            return;
        }
        Operation = View->SubmitPlacement(*Candidate);
        if (Operation)
        {
            View->Construction.Focus.Reset();
            if (VolumeBase)
            {
                VolumeBase.Reset();
                Alignment.Layers = 1;
                Refresh();
            }
            if (RefitSerial) bRefitSent = true;
            SubmittedBy = View->Walker;
            Candidate.Reset();
            Deadline = View->Placements.Deadline();
            Notice = BuildText::Label(TEXT("已提交，等待服务端回执"),TEXT("Pending server confirmation")).ToString();
            Hint.Reset();
            Preview.Clear();
        }
    }
}
