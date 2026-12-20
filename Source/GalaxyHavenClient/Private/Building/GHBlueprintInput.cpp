#include "Building/SGHBlueprintPanel.h"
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
        if (TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants()))
            return K == EKeys::Escape ? FReply::Handled().SetUserFocus(View->AsShared()) : FReply::Handled();
        if (!Event.IsRepeat() && K == EKeys::B) return Exit();
        if (K == EKeys::Escape) return Event.IsRepeat() ? FReply::Handled() : Back();
        if (!Aiming()) return FReply::Handled();
        if (K == EKeys::P && !Event.IsRepeat()) return View->MouseLook(!View->IsMouseLook());
        if (K == EKeys::R && !Event.IsRepeat()) return Adjust(1, false);
        if (K == EKeys::LeftAlt || K == EKeys::RightAlt)
        {
            View->HeldKeys.Add(K);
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

    FReply SBlueprintPanel::Wheel(const FPointerEvent& Mouse)
    {
        if (!Mouse.GetWheelDelta()) return FReply::Handled();
        return Adjust(Mouse.GetWheelDelta() > 0 ? 1 : -1, Mouse.IsShiftDown());
    }

    FReply SBlueprintPanel::Adjust(int32 Step, bool bLift)
    {
        if (Mode != EMode::Place || Site.IsValid() || Operation || !View->Walker.IsValid()) return FReply::Handled();
        if (bLift)
        {
            if (!Candidate || !Candidate->TargetId)
                Lift = FMath::Clamp(Lift + Step, 0, Tuning(*View->Walker->GetWorld()).MaxLiftSteps);
        }
        else Turns = (Turns + (View->Preferences->On(GH::Options::EId::Reverse) ? -Step : Step) + 24) % 24;
        NextUpdate = 0;
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Press(const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return Back();
        if (Aiming() && Mouse.GetEffectingButton() == EKeys::LeftMouseButton)
        {
            if (!View->IsMouseLook()) View->LastPoint = Mouse.GetScreenSpacePosition();
            Aim(true);
        }
        return FReply::Handled().SetUserFocus(View->AsShared());
    }

    FReply SBlueprintPanel::Place(FBlueprintEntry Entry)
    {
        auto* Component = Service();
        if (Operation || Registering || !Component)
        {
            Notice = TEXT("请等待上一笔请求完成");
            return FReply::Handled();
        }
        Registering = Component->Register(Entry.Design);
        if (!Registering)
        {
            Notice = TEXT("无法登记此设计，请检查版本并刷新");
            return FReply::Handled();
        }
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        Site.Invalidate();
        bRecording = bMirror = false;
        Turns = Lift = 0;
        Notice = TEXT("正在登记「") + Entry.Name + TEXT("」");
        return Switch(EMode::Place);
    }

    FReply SBlueprintPanel::Rebuild(FGuid Id)
    {
        if (Operation || Registering || !Service())
        {
            Notice = TEXT("请等待上一笔请求完成");
            return FReply::Handled();
        }
        Site = Id;
        bMirror = false;
        Turns = Lift = 0;
        Notice.Reset();
        return Switch(EMode::Place);
    }

    void SBlueprintPanel::FinishPlacement()
    {
        if (Operation && View->PendingPlacement == Operation && SubmittedBy == View->Walker)
            View->PendingPlacement = 0;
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
            if (bRecording)
                Notice = Result == EPlacement::Ready ? TEXT("蓝图已保存，原址已登记") :
                    TEXT("蓝图已保存，原址需重新核对   ·   ") + PlacementMessage(Result).ToString();
            else
                Notice = Result == EPlacement::Ready ? FString() :
                    TEXT("登记失败，请返回后重试   ·   ") + PlacementMessage(Result).ToString();
            bRecording = false;
            NextUpdate = 0;
        }
        if (Operation && (SubmittedBy != View->Walker ||
            (View->PendingPlacement && View->PendingPlacement != Operation)))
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
                if (Reply.Result != EPlacement::Ready)
                {
                    Notice = TEXT("施工失败   ·   ") + PlacementMessage(Reply.Result).ToString();
                    FinishPlacement();
                }
                else if (Bag && Scene && Scene->IsBuildingReady() && Scene->GetBuildRevision() >= Reply.Revision &&
                    Bag->GetSnapshot().Revision >= Reply.InventoryRevision)
                {
                    Notice = Reply.Action == EGHBuildAction::Rebuild ? TEXT("已补齐缺件，原有损伤保留") : TEXT("整批建成，已记录新址");
                    FinishPlacement();
                }
                else Notice = TEXT("已收到回执，等待建筑和库存同步");
            }
            else if (Reply.Operation > Operation)
            {
                Notice = TEXT("已有新回执，请先核对现场和原址列表");
                FinishPlacement();
            }
        }
        if (FPlatformTime::Seconds() < Deadline) return;
        if (Registering)
        {
            Registering = 0;
            Notice = bRecording ? TEXT("蓝图已保存，原址登记超时，请核对本局原址") :
                TEXT("登记超时，请返回后重新选择蓝图");
            bRecording = false;
        }
        if (!Operation) return;
        // 服务端按角色和操作号缓存回执。仅在尚未收到回执时，以原号查询一次。
        if (!bRetried && View->Walker->GetBuildReply().Operation < Operation)
        {
            bRetried = true;
            View->Walker->ServerBuild(Submitted, Operation);
            View->PendingPlacement = Operation;
            Deadline = View->PlacementDeadline = FPlatformTime::Seconds() +
                FMath::Clamp(Debug::Read(View->Walker->GetWorld(), EGHParam::BuildReply), .5, 60.);
            Notice = TEXT("正在查询原施工回执");
            return;
        }
        FinishPlacement();
        Notice = TEXT("等待同步超时，请先核对现场和原址列表再施工");
    }

    bool SBlueprintPanel::UpdateSiteVersions(const TArray<FBuildSite>& Records)
    {
        bool bChanged = SiteVersions.Num() != Records.Num();
        SiteVersions.SetNum(Records.Num());
        for (int32 I = 0; I < Records.Num(); ++I)
        {
            auto& Version = SiteVersions[I];
            bChanged = bChanged || Version.Key != Records[I].Id || Version.Value != Records[I].Revision;
            Version = { Records[I].Id, Records[I].Revision };
        }
        return bChanged;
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
            Hint = TEXT("正在等待现场同步");
            Candidate.Reset();
            Preview.Clear();
            return;
        }
        if ((Mode == EMode::Browse && Tab == ETab::Sites && UpdateSiteVersions(Component->Sites())) ||
            (!Aiming() && PriceVersion != Scene->GetWallCatalog().Version))
        {
            ConfirmDelete.Invalidate();
            Refresh();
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
                Hint = TEXT("现场已变化，本草稿仍可保存到本机。请重新采集后登记原址");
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
        if (Mode == EMode::Place && (Registering || Operation)) return;
        const FVector2D Point = View->AimPoint();
        if (!View->IsMouseLook() && ChildSlot.GetWidget()->GetCachedGeometry().IsUnderLocation(Point)) return;
        FVector Eye, Direction;
        if (!View->AimRay(Point, Eye, Direction))
        {
            Candidate.Reset();
            Preview.Clear();
            Hint = TEXT("请瞄准角色附近的可见位置");
            return;
        }
        if (Mode == EMode::Capture) UpdateCapture(*Scene, Eye, Direction, bClick);
        else UpdatePlacement(*Scene, Eye, Direction, bClick);
    }

    bool SBlueprintPanel::MatchesPreview(const FGHBuildRequest& Request) const
    {
        if (!bCandidateReady || !Candidate || !Candidate->ExpectedFloor.Equals(Request.ExpectedFloor, 1.)) return false;
        // 准星可在同一吸附槽内移动。比较实际落点、槽位、朝向和全部版本，提交仍用预览时的射线。
        const auto& Shown = *Candidate;
        return Shown.Action == Request.Action && Shown.BlueprintId == Request.BlueprintId &&
            Shown.SiteRevision == Request.SiteRevision && Shown.Revision == Request.Revision &&
            Shown.TerrainRevision == Request.TerrainRevision && Shown.PlacementRevision == Request.PlacementRevision &&
            Shown.WallCatalogVersion == Request.WallCatalogVersion &&
            Shown.InventoryRevision == Request.InventoryRevision && Shown.Turns == Request.Turns &&
            Shown.bMirror == Request.bMirror && Shown.bFreeGround == Request.bFreeGround &&
            Shown.LiftSteps == Request.LiftSteps && Shown.TargetId == Request.TargetId &&
            Shown.ExpectedRotation == Request.ExpectedRotation && Shown.HostId == Request.HostId &&
            Shown.Slot == Request.Slot && Shown.Offset == Request.Offset && Shown.Level == Request.Level;
    }

    void SBlueprintPanel::UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FBlueprintPlan Plan;
        FGHBuildRequest Request;
        const bool bFree = !Site.IsValid() && !View->SnapHeld();
        const auto Settings = Tuning(*Scene.GetWorld());
        Lift = FMath::Min(Lift, Settings.MaxLiftSteps);
        const auto Check = Service()->Preview(Eye, Direction, Turns, bMirror, bFree, Lift, Site, Plan, Request);
        const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
        const bool bReady = Check == EPlacement::Ready;
        FString Problem;
        int32 Missing = 0, Injured = 0;
        // 遮挡等原因可能让规划中止，此时按冻结记录的缺件估算，不能用全图费用替代。
        FBlueprintCost Cost = Plan.Cost;
        bool bPriced = true;
        const auto* Record = Service()->Sites().FindByPredicate([this](const auto& Value){ return Value.Id == Site; });
        const auto& Parts = Record && Record->Built.Num() > Plan.Built.Num() ? Record->Built : Plan.Built;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& Part = Parts[I];
            const FPiece* Kept = Record ? Scene.GetHomePieces().FindByPredicate([&](const auto& P)
                { return P.Fixed() && P.Id == Part.Id; }) : nullptr;
            const bool bInjured = Kept && (Kept->JointDamageA || Kept->JointDamageB || !Kept->BrokenSupports.IsEmpty() ||
                (Kept->Kind == EPart::Foundation && Kept->Contacts != FPiece{}.Contacts));
            if (!Kept)
            {
                ++Missing;
                if (Part.bStone && !Plan.Cost.Version && !Cost.AddWall(Scene.GetWallCatalog(), Part)) bPriced = false;
            }
            if (bInjured) ++Injured;
            const bool bProblem = Plan.Problem == I + 1;
            if (bProblem) Problem = FString::Printf(TEXT("第 %d 层  #%d  槽 %d   ·   "), Part.Level + 1, I+1, Part.Slot);
            const bool bBlocked = bProblem || (!Plan.Problem && !Kept && !bReady);
            const FLinearColor Tint = bBlocked ? FLinearColor::Red : bInjured ? FLinearColor(FColor(255,140,24)) :
                Kept ? FLinearColor(.5f,.5f,.5f) : FLinearColor::Green;
            Preview.Add(Part, Tint);
        }
        if (!Parts.IsEmpty()) Preview.MarkOrigin(Parts[0].Floor);
        Preview.Show(*View->Camera.Get());
        if (Record)
        {
            const double Range = FVector::Distance(View->Walker->GetActorLocation(), Request.ExpectedFloor);
            Hint = FString::Printf(TEXT("原址锁定  %.1f m   ·   绿 缺 %d   灰 留 %d   橙 伤 %d   红 冲突"),
                Range/100., Missing, Parts.Num()-Missing-Injured, Injured);
        }
        else
        {
            Hint = Request.TargetId ? FString::Printf(TEXT("吸附 %d°   ·   松开 Alt 取消吸附"), (Turns%4)*90) :
                FString::Printf(TEXT("独立 %d°   ·   抬高 %d cm   ·   Alt 吸附   ·   Shift + 滚轮调高"), Turns*15,
                    Lift*Settings.LiftStepCm);
            Hint += TEXT("   ·   滚轮旋转");
        }
        const FString Price = !bPriced || Parts.IsEmpty() ? TEXT("暂无墙体报价") :
            CostText(Cost, Bag ? &Bag->GetSnapshot() : nullptr);
        Hint += FString::Printf(TEXT("   ·   %s\n%s%s"), *Price, *Problem,
            bReady ? TEXT("左键确认整批施工") : *PlacementMessage(Check).ToString());

        // 点击时重新求解。场景与私有版本变化后先展示新结果，不能收取上次预览未显示的费用。
        const bool bConfirm = bClick && bReady && !Operation && !View->PendingPlacement;
        if (!bConfirm || !MatchesPreview(Request))
        {
            Candidate = Request;
            bCandidateReady = bReady;
            if (bConfirm) Notice = TEXT("预览已更新，请再次确认");
            return;
        }
        Operation = View->SubmitPlacement(*Candidate);
        if (Operation)
        {
            Submitted = *Candidate;
            SubmittedBy = View->Walker;
            bRetried = false;
            Candidate.Reset();
            Deadline = View->PlacementDeadline;
            Notice = TEXT("已提交，等待服务端回执");
            Hint.Reset();
            Preview.Clear();
        }
    }
}
