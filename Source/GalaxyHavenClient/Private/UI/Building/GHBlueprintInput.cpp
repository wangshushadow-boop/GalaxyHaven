#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/GHUIFocus.h"
#include "Settings/GHPlayerSettings.h"
#include "Building/GHBuildFocus.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHBlueprintComponent.h"
#include "Camera/GHCamera.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SBuildSurface.h"
#include "Building/GHBuildingView.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Key(const FKeyEvent& Event)
    {
        const FKey K = Event.GetKey();
        if (K == EKeys::Escape)
        {
            if (Event.IsRepeat()) return FReply::Handled();
            if (CancelStockDrop.IsBound()) return CancelStockDrop.Execute();
            if (Typing()) return GH::UI::FocusPanel(View->AsShared());
            const auto Inventory = StockInventory.Pin();
            if (Picking || (Inventory && Inventory->HasMouseCapture()))
                return GH::UI::FocusPanel(View->AsShared());
            return Back();
        }
        if (Typing()) return FReply::Handled();
        if (Browsing()) return FReply::Unhandled();
        if (!Aiming()) return FReply::Handled();
        if (K == EKeys::Enter && Session.NeedsConfirmation())
            return Event.IsRepeat() ? FReply::Handled() : Confirm();
        if ((K == EKeys::LeftAlt || K == EKeys::RightAlt) && !Event.IsRepeat() && AlignmentTarget())
        {
            Session.Alignment.ResetRotation();
            InvalidateCandidate();
            return FReply::Handled();
        }
        return FReply::Unhandled();
    }

    FReply SBlueprintPanel::AdjustLayers(int32 Step)
    {
        if (!Session.AdjustLayers(Step)) return FReply::Handled();
        Refresh();
        Aim();
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FReply SBlueprintPanel::Confirm()
    {
        if (Session.NeedsConfirmation() && Session.CanConfirm()) Aim(EProbe::Confirm);
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FBuildAlignment* SBlueprintPanel::AlignmentTarget()
    {
        return Mode == EMode::Place && !Held() && !Session.NeedsConfirmation() && !Session.Submitted() && !Typing()
            ? &Session.Alignment : nullptr;
    }

    bool SBlueprintPanel::BeginPress(FVector2D Point)
    {
        if (!Aiming() || Held() || Session.NeedsConfirmation()) return false;
        PressPoint = Point;
        if (Mode == EMode::Place)
        {
            if (!Session.CanConfirm()) return false;
            // 按下时重新确认当前光标对应的宿主，不能锁定刷新间隔内的旧预览。
            const auto Shown = *Session.Shown();
            Aim();
            if (!Session.Lock(Shown,Point)) return false;
            NextUpdate = 0;
        }
        else bSelecting = true;
        return true;
    }

    bool SBlueprintPanel::EndPress()
    {
        if (View->HasMouseCapture() && View->HasKeyboardFocus())
        {
            const FVector2D Point = View->AimPoint();
            if (Selecting() && FBuildGesture::Moved(PressPoint,Point,4.,Preferences->Get(Options::EId::Scale)))
                SelectBox(PressPoint,Point);
            else if (Held()) Aim(EProbe::Confirm);
        }
        CancelPress();
        return Session.Volume().IsSet();
    }

    void SBlueprintPanel::ReportUpdate(FBlueprintSession::FUpdate Change)
    {
        using EEvent = FBlueprintSession::EEvent;
        const auto Result = Change.Result;
        switch (Change.Event)
        {
        case EEvent::None: break;
        case EEvent::Registered:
            Notice = Result == EPlacement::Ready ? FString() :
                BuildText::String(TEXT("登记失败，请返回后重试   ·   "),TEXT("Registration failed. Go back and retry   ·   ")) +
                    BuildText::Reason(Result).ToString();
            NextUpdate = 0;
            break;
        case EEvent::Timeout:
            Notice = BuildText::String(TEXT("组合上传超时，请重新选择"),TEXT("Upload timed out. Select the design again."));
            break;
        case EEvent::Querying:
            Notice = BuildText::String(TEXT("正在查询原施工回执"),TEXT("Checking the original request"));
            break;
        case EEvent::Syncing:
            Notice = Result == EPlacement::Stale
                ? BuildText::String(TEXT("现场已变化，等待建筑和库存同步"),TEXT("Site changed. Syncing the building and inventory…"))
                : BuildText::String(TEXT("已收到回执，等待建筑和库存同步"),TEXT("Confirmed. Syncing the building and inventory…"));
            break;
        case EEvent::Replaced:
            Notice = TEXT("施工角色或操作已切换，请核对现场");
            break;
        case EEvent::Finished:
            Notice = Result == EPlacement::Ready ? BuildText::String(TEXT("本次施工已完成"),TEXT("Placement complete")) :
                BuildText::String(TEXT("施工失败   ·   "),TEXT("Rejected   ·   ")) + BuildText::Reason(Result).ToString();
            break;
        }
    }

    bool SBlueprintPanel::HasBuilder() const
    {
        return Player.IsValid() && Walker.IsValid() && View->BuildCamera().Active() &&
            Walker->Health() > 0 && Player->GetPawn() == Walker.Get();
    }

    void SBlueprintPanel::Update(TWeakObjectPtr<AGHPlanetCharacter> Pawn)
    {
        Walker = Pawn;
        if (!Active() && !Session.Busy()) return;
        if (!HasBuilder())
        {
            if (Active())
            {
                Close();
                View->SwitchBlueprintMode(false);
            }
            Session.Discard(*Placements,Walker.Get());
            return;
        }
        auto* Component = Service();
        const auto* Scene = State();
        const bool bSceneReady = Scene && Scene->Planet().LocalCoverage() && Scene->Planet().Structures().IsReady();
        if (Session.Busy())
        {
            const bool bReady = Session.Submitted() && bSceneReady && Player->FindComponentByClass<UGHInventoryComponent>();
            ReportUpdate(Session.Poll(Component,*Placements,Walker.Get(),bReady));
        }
        if (!Active()) return;
        if (!Component || !bSceneReady)
        {
            Hint = BuildText::String(TEXT("正在等待现场同步"),TEXT("Syncing the site…"));
            Session.Invalidate();
            Preview.Clear();
            return;
        }
        const double Now = FPlatformTime::Seconds();
        if (Now < NextUpdate) return;
        NextUpdate = Now + Debug::Read(Scene->GetWorld(), EGHParam::BlueprintRefresh);
        if (Aiming()) Aim(EProbe::Tick);
        else if (Mode == EMode::Edit && Selected.FromSite())
        {
            if (Selected.Matches(*Scene)) Highlight();
            else
            {
                Preview.Clear();
                Hint = TEXT("现场已变化，本草稿仍可保存到本机。请重新采集后编辑现场");
            }
        }
    }

    void SBlueprintPanel::Aim(EProbe Probe)
    {
        const auto* Scene = State();
        const auto* Component = Service();
        if (!Component || !HasBuilder() || !Scene || !Scene->Planet().LocalCoverage() || !Scene->Planet().Structures().IsReady() ||
            Walker->GetTraversal() != EGHTraversal::None ||
            !Walker->Actions().Allows(EGHMotion::Tool) || (Mode == EMode::Place && !Session.CanPreview(*Component)))
        {
            Session.Invalidate();
            Preview.Clear();
            return;
        }
        if (Session.RefitId()) return UpdatePlacement(*Component,*Scene,FVector::ZeroVector,FVector::UpVector,Probe);
        if (Session.Volume())
        {
            if (Walker->Construction().GetBuildArea().Contains(Session.Volume()->Hit))
                return UpdatePlacement(*Component,*Scene,Session.Volume()->Eye,Session.Volume()->Aim,Probe);
            Session.ResetPlacement();
            Notice = BuildText::Reason(EPlacement::TooFar).ToString();
            Refresh();
        }
        FVector2D Point = View->AimPoint();
        if (!Held() && OverPanel(Point))
        {
            if (!SurfacePoint || Mode != EMode::Place) return;
            Point = *SurfacePoint;
        }
        else if (!Held()) SurfacePoint = Point;
        FVector Eye, Direction;
        if (const auto& Anchor = Session.Locked())
        {
            View->SampleDrag(Session.Gesture,Point);
            return UpdatePlacement(*Component,*Scene,Anchor->Eye,Anchor->Aim,Probe);
        }
        const bool bBox = Selecting() && FBuildGesture::Moved(PressPoint,Point,
            Debug::Read(Scene->GetWorld(),EGHParam::BuildPixels),Preferences->Get(Options::EId::Scale));
        if (!View->PlacementRay(Point,Eye,Direction,bBox))
        {
            Focus->ClearUnpinned();
            Session.Invalidate();
            Preview.Clear();
            Hint = BuildText::String(TEXT("请瞄准施工范围内的可见表面"),TEXT("Aim at a visible surface within the build area"));
            return;
        }
        if (Mode == EMode::Capture) UpdateCapture(*Scene, Eye, Direction, Probe == EProbe::Confirm);
        else UpdatePlacement(*Component,*Scene,Eye,Direction,Probe);
    }

    void SBlueprintPanel::UpdatePlacement(const UGHBlueprintComponent& Component, const AGHGalaxyGameState& Scene,
        FVector Eye, FVector Direction, EProbe Probe)
    {
        const auto& Locked = Session.Locked();
        const bool bVolume = Session.Volume().IsSet();
        auto Intent = Session.Intent(Component.Handle(),Eye,Direction);
        if (!Locked && !bVolume) Intent.SnapTargets.X = Focus->SnapTarget();
        if (Preview.Reuse(Probe == EProbe::Tick && Session.Shown().IsSet(),*Walker.Get(),Intent,
            bVolume || Locked,Session.RefitId())) return;

        FConstructionPlan Plan;
        FGHBuildRequest Request;
        const auto Check = Session.Preview(Component,Intent,*Focus,!Session.RefitId() || Selected.Matches(Scene),Plan,Request);
        if (Locked) Session.Gesture.Observe(Request.Drag,Plan.Drag);
        Session.Alignment.ObserveGrip(Plan.Grip);
        const bool bReady = Check == EPlacement::Ready;
        const auto Color = bReady ? FLinearColor::White : FLinearColor::Red;
        const auto& Parts = Plan.BlueprintDraft.IsEmpty() ? Plan.Added : Plan.BlueprintDraft;
        Preview.AddPlacement(Parts,bReady);
        Preview.AddPieces(Plan.Updated,Color);
        Preview.AddPieces(Plan.Skipped,FLinearColor::Red);
        const bool bRetired = Preview.AddRetired(Plan.Retired,Scene.Planet().Structures().Pieces(),FLinearColor::Red);
        const int32 Total = Parts.Num() + Plan.Updated.Num();
        const bool bHasRed = (!bReady && Total > 0) || !Plan.Skipped.IsEmpty() || bRetired;
        Preview.ReportPreview(bHasRed,Session.RefitId() ? TEXT("Refit") : TEXT("Blueprint"),Check,Plan,Request);
        const auto& Shown = Parts.IsEmpty() ? Plan.Skipped : Parts;
        const bool bGuides = Preferences->On(Options::EId::Guides);
        if (!Shown.IsEmpty())
        {
            const auto Facing = Module::PlacementRotation(Request.Turns,Request.Twist);
            const auto ViewRotation = Shown[0].Floor.GetRotation()*Facing;
            Session.Alignment.ObserveView(ViewRotation.UnrotateVector(Walker->GetActorLocation()-Request.Hit));
            Preview.MarkSurface(Shown[0],Scene.Planet().Structures().Pieces(),Preferences->On(Options::EId::Grid),
                bGuides && !Plan.Snap,Color);
        }
        if (bGuides && Plan.Snap) Preview.MarkSnap(*Plan.Snap,View->BuildCamera());
        View->BuildingView().ShowPreview(Preview,true);
        Hint = FText::Format(BuildText::Label(TEXT("可放 {0} 组"),TEXT("Ready {0} sets")),bReady ? Session.Sets(Plan) : 0).ToString();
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
            const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            double Length = 0.;
            for (const auto& Part : Plan.Added) Length += Module::SpanCm(Part.Spec);
            Hint += TEXT("   ·   ") + BuildText::Quote(Plan.Cost,Length,Bag ? &Bag->GetSnapshot() : nullptr);
            if (Plan.SkipReasons.Contains(EPlacement::NoChange))
                Hint += BuildText::String(TEXT("   已跳过完全重合的组合"),TEXT("   Fully overlapping sets skipped"));
            if (Plan.bRisk) Hint += BuildText::String(TEXT("   拆改后可能坍塌"),TEXT("   Changes may cause collapse"));
        }
        else if (Check == EPlacement::NoChange && !Session.RefitId())
            Hint += BuildText::String(TEXT("   ·   组合已完全重合，无需重复放置"),
                TEXT("   ·   All pieces are already in place"));
        else Hint += TEXT("   ·   ") + BuildText::Reason(Check).ToString();

        using EDecision = FBlueprintSession::EDecision;
        switch (Session.Resolve(Request,Check,Probe == EProbe::Confirm,*Placements,*Walker.Get()))
        {
        case EDecision::Preview: break;
        case EDecision::Changed:
            Notice = BuildText::String(TEXT("预览已更新，请再次确认"),TEXT("Preview changed. Confirm again."));
            break;
        case EDecision::VolumeLocked:
            View->UnlockPlacement();
            Notice = BuildText::String(TEXT("底面已锁定，调整层数后确认"),TEXT("Footprint locked. Adjust layers and confirm."));
            Refresh();
            break;
        case EDecision::Submitted:
            View->UnlockPlacement();
            Focus->Reset();
            if (bVolume) Refresh();
            Notice = BuildText::String(TEXT("已提交，等待服务端回执"),TEXT("Pending server confirmation"));
            Hint.Reset();
            Preview.Clear();
            break;
        }
    }
}
