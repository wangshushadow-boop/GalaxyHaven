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
        if (TitleBox && (TitleBox->HasKeyboardFocus() || TitleBox->HasFocusedDescendants()))
            return K == EKeys::Escape ? FReply::Handled().SetUserFocus(View->AsShared()) : FReply::Handled();
        if (K == EKeys::Escape) return Event.IsRepeat() ? FReply::Handled() : Back();
        if (Quick() && (K == EKeys::One || K == EKeys::Two || K == EKeys::Three || K == EKeys::Four ||
            K == EKeys::Five || K == EKeys::Six || K == EKeys::Seven || K == EKeys::Eight ||
            K == EKeys::Nine || K == EKeys::Zero)) return FReply::Unhandled();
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
        if (bPressed || RefitSerial || (Mode != EMode::Place && !bPreparing) || Site.IsValid() || Operation || !View->Walker.IsValid()) return FReply::Handled();
        if (bLift)
        {
            if (!PlacementPorts && !bGroundDesign && (!Candidate || !Candidate->TargetId))
                Lift = FMath::Clamp(Lift + Step, 0, Tuning(*View->Walker->GetWorld()).MaxLiftSteps);
        }
        else Turns = (Turns + (View->Preferences->On(GH::Options::EId::Reverse) ? -Step : Step) + 24) % 24;
        NextUpdate = 0;
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Press(const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() == EKeys::RightMouseButton) return Back();
        if (!Aiming() || bPressed || Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Handled();
        const bool bLook = View->IsMouseLook();
        View->PressPoint = View->LastPoint = bLook ? View->AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        if (ChildSlot.GetWidget()->GetCachedGeometry().IsUnderLocation(View->PressPoint)) return FReply::Handled();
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
        return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
    }

    void SBlueprintPanel::TrackPorts(const FBlueprintDesign& Design)
    {
        // 单宿主模板允许省略端口表。只有独立地基可抬高，地面件和外接件都锁定接触面。
        PlacementPorts = !Design.Parts.IsEmpty() && !Design.Parts[0].FloorId ? 1 : 0;
        bGroundDesign = !Design.Parts.IsEmpty() && Design.Parts[0].GroundModule();
        bBridgeSeat = false;
        for (const auto& Socket : Design.Sockets)
        {
            PlacementPorts = FMath::Max(PlacementPorts,Socket.Port);
            if (Socket.Port == 1 && Design.Parts.IsValidIndex(Socket.Member-1) &&
                Design.Parts[Socket.Member-1].Kind == EPart::Deck) bBridgeSeat = true;
        }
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
        TrackPorts(Entry.Design);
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
        if (Operation && SubmittedBy == View->Walker) View->Placements.Finish(Operation);
        Operation = Remaining = 0;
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
                if (Reply.Result != EPlacement::Ready)
                {
                    Notice = TEXT("施工失败   ·   ") + PlacementMessage(Reply.Result).ToString();
                    FinishPlacement();
                }
                else if (Bag && Scene && Scene->IsBuildingReady() && Scene->GetBuildRevision() >= Reply.Revision &&
                    Bag->GetSnapshot().Revision >= Reply.InventoryRevision)
                {
                    if (Remaining && Mode == EMode::Place && Component && Reply.SiteId.IsValid())
                        AdvancePartition(Reply,*Scene);
                    else
                    {
                        Notice = Reply.Action == EGHBuildAction::Rebuild ? TEXT("已补齐缺件，原有损伤保留") : TEXT("本次施工已完成");
                        FinishPlacement();
                    }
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
            if (Component && Component->UploadActive(Registering)) return;
            if (auto* Book = Service()) Book->CancelUpload(Registering);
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
            Deadline = FPlatformTime::Seconds() +
                FMath::Clamp(Debug::Read(View->Walker->GetWorld(), EGHParam::BuildReply), .5, 60.);
            View->Placements.Await(Operation, Deadline);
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
        if (Mode == EMode::Place && RefitSerial &&
            (bRefitSent || Service()->Completed() != RefitSerial || Service()->Result() != EPlacement::Ready)) return;
        if (Mode == EMode::Place && (Registering || Operation || (bQuick &&
            (Service()->Completed() != QuickSerial || Service()->Result() != EPlacement::Ready)))) return;
        const FVector2D Point = bPressed ? View->LastPoint : View->AimPoint();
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

    static bool SameAssemblyAnchor(const FGHBuildRequest& Shown, const FGHBuildRequest& Request)
    {
        // 数量与分区摘要随拖动变化，不参与按下时的基准比较。
        return Shown.ExpectedFloor.Equals(Request.ExpectedFloor,1.) &&
            Shown.Action == Request.Action && Shown.BlueprintId == Request.BlueprintId &&
            Shown.SiteRevision == Request.SiteRevision && Shown.Revision == Request.Revision &&
            Shown.TerrainRevision == Request.TerrainRevision && Shown.PlacementRevision == Request.PlacementRevision &&
            Shown.WallCatalogVersion == Request.WallCatalogVersion &&
            Shown.InventoryRevision == Request.InventoryRevision && Shown.Turns == Request.Turns &&
            Shown.bMirror == Request.bMirror && Shown.bFreeGround == Request.bFreeGround &&
            Shown.LiftSteps == Request.LiftSteps && Shown.TargetId == Request.TargetId &&
            Shown.ExpectedRotation == Request.ExpectedRotation && Shown.HostId == Request.HostId &&
            Shown.Slot == Request.Slot && Shown.Offset == Request.Offset && Shown.Level == Request.Level &&
            Shown.LinkId == Request.LinkId && Shown.SupportDigest == Request.SupportDigest && Shown.LocalCm == Request.LocalCm;
    }

    bool SBlueprintPanel::MatchesPreview(const FGHBuildRequest& Request) const
    {
        // 终点必须与最后一次已显示且可施工的报价相同。基准还须与起按时一致。
        return bCandidateReady && Candidate && SameAssemblyAnchor(*Candidate, Request) &&
            Candidate->PartitionDigest == Request.PartitionDigest && Candidate->EndOffset == Request.EndOffset &&
            (!Locked || SameAssemblyAnchor(*Locked, Request));
    }

    void SBlueprintPanel::UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FConstructionPlan Plan;
        FGHBuildRequest Request;
        const bool bFree = !RefitSerial && !Site.IsValid() && !PlacementPorts && !bGroundDesign && !View->SnapHeld();
        const auto Settings = Tuning(*Scene.GetWorld());
        Lift = FMath::Min(Lift, Settings.MaxLiftSteps);
        const bool bLocked = Locked && bPressed && !bPreparing && !Site.IsValid() && !RefitSerial;
        FVector EndAim = FVector::ZeroVector;
        if (bLocked)
        {
            if (FBuildGesture::Moved(View->PressPoint, View->LastPoint,
                Debug::Read(Scene.GetWorld(),EGHParam::BuildPixels), View->Preferences->Get(Options::EId::Scale)))
                EndAim = Direction;
            Eye = Locked->Eye;
            Direction = Locked->Aim;
        }
        auto Check = Service()->Preview(Eye, Direction, Turns, bMirror, bFree, Lift, Site, Plan, Request, EndAim);
        if (Locked && Check == EPlacement::Ready && !SameAssemblyAnchor(*Locked, Request))
            Check = EPlacement::Stale;
        if (RefitSerial && (SourceRevision != Scene.GetBuildRevision() ||
            TerrainRevision != Scene.GetTerrainRevision() ||
            (Check == EPlacement::Ready && Request.TargetId != Selected.Base))) Check = EPlacement::Stale;
        const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
        const bool bReady = Check == EPlacement::Ready;
        FString Problem;
        int32 Missing = 0, Injured = 0;
        // 遮挡等原因可能让规划中止，此时按冻结记录的缺件估算，不能用全图费用替代。
        FConstructionCost Cost = Plan.Cost;
        bool bPriced = true;
        const auto* Record = Service()->Sites().FindByPredicate([this](const auto& Value){ return Value.Id == Site; });
        const auto& Parts = Record && Record->Built.Num() > Plan.Built.Num() ? Record->Built : Plan.Built;
        TMap<int32,const FPiece*> Fixed;
        if (Record || RefitSerial)
            for (const auto& P : Scene.GetHomePieces())
                if (P.Fixed()) Fixed.Add(P.Id,&P);
        if (Plan.Deferred) Cost = {};
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& Part = Parts[I];
            const FPiece* Kept = Fixed.FindRef(Part.Id);
            const bool bInjured = Kept && (Kept->JointDamageA || Kept->JointDamageB || !Kept->BrokenSupports.IsEmpty() ||
                (Kept->Kind == EPart::Foundation && Kept->Contacts != FPiece{}.Contacts));
            if (!Kept)
            {
                ++Missing;
                if (!RefitSerial && (Plan.Deferred || !Plan.Cost.HasCharge()))
                {
                    if (Part.bStone && !Cost.AddWall(Scene.GetWallCatalog(), Part)) bPriced = false;
                    if (Part.Kind == EPart::Module && !Cost.AddModule(Part.Spec)) bPriced = false;
                }
            }
            if (bInjured) ++Injured;
            const bool bProblem = Plan.Problem == I + 1;
            if (bProblem) Problem = FString::Printf(TEXT("第 %d 层  #%d  槽 %d   ·   "), Part.Level + 1, I+1, Part.Slot);
            const bool bBlocked = bProblem || (!Plan.Problem && !Kept && !bReady);
            const bool bLater = Plan.Deferred > 0 && Part.Id < 0;
            const FLinearColor Tint = bLater ? FLinearColor(.12f,.55f,1.f) : bBlocked ? FLinearColor::Red : bInjured ? FLinearColor(FColor(255,140,24)) :
                Kept ? FLinearColor(.5f,.5f,.5f) : FLinearColor::Green;
            // 首区以外只显示近处的预告，避免为整幅大型蓝图逐帧建立渲染实例。
            if (!Plan.Deferred || (!Kept && (!bLater || I < 2*Construction::MaxPieces)))
                Preview.Add(Part, Tint);
        }
        if (RefitSerial)
        {
            for (int32 Index : Plan.Retired)
                if (Scene.GetHomePieces().IsValidIndex(Index))
                    Preview.Add(Scene.GetHomePieces()[Index],FLinearColor::Red);
        }
        else if (!Parts.IsEmpty()) Preview.MarkOrigin(Parts[0].Floor);
        Preview.Show(*View->Camera.Get());
        if (RefitSerial)
        {
            Hint = BuildText::English() ?
                FString::Printf(TEXT("On site   ·   Remove %d (red)   ·   Add %d (green)"),Plan.Retired.Num(),Plan.Added.Num()) :
                FString::Printf(TEXT("原位改造   ·   红色拆除 %d 件   ·   绿色新增 %d 件"),Plan.Retired.Num(),Plan.Added.Num());
        }
        else if (Record)
        {
            const double Range = FVector::Distance(View->Walker->GetActorLocation(), Request.ExpectedFloor);
            Hint = FString::Printf(TEXT("原址锁定  %.1f m   ·   绿 缺 %d   灰 留 %d   橙 伤 %d   红 冲突"),
                Range/100., Missing, Parts.Num()-Missing-Injured, Injured);
        }
        else
        {
            if (bGroundDesign)
                Hint = BuildText::Label(TEXT("贴地"),TEXT("Ground")).ToString() + FString::Printf(TEXT(" %d°"),Turns*15);
            else if (PlacementPorts || Request.TargetId)
                Hint = BuildText::Label(TEXT("吸附"),TEXT("Attached")).ToString() + FString::Printf(TEXT(" %d°"),(Turns%4)*90);
            else
                Hint = FString::Printf(TEXT("独立 %d°   ·   抬高 %d cm"), Turns*15, Lift*Settings.LiftStepCm);
            if (!bGroundDesign && !PlacementPorts) Hint += TEXT("   ·   ") + BuildText::Snap(*View->Preferences).ToString();
            Hint += BuildText::Label(TEXT("   ·   滚轮旋转"),TEXT("   ·   Wheel to rotate")).ToString();
            if (PlacementPorts > 1)
            {
                Hint += bBridgeSeat ? BuildText::Label(TEXT("   ·   瞄准近端边柱，远端柱需对齐"),
                    TEXT("   ·   Aim at the near post and align the far post")).ToString() :
                    BuildText::Label(TEXT("   ·   瞄准主支座，所有外接点都要对齐"),
                    TEXT("   ·   Aim at the primary support and match all attachments")).ToString();
            }
            if (!EndAim.IsZero() && Check == EPlacement::Ready)
            {
                const int32 Width = FMath::Abs(Request.EndOffset.X)+1, Depth = FMath::Abs(Request.EndOffset.Y)+1;
                Hint += FString::Printf(TEXT("   ·   %d × %d，共 %d 组"), Width, Depth, Width*Depth);
            }
        }
        if (Plan.Deferred)
            Hint += FString::Printf(TEXT("   ·   首批 %d 件，余 %d 件自动续建，右键暂停。下方为剩余总用料"),
                Plan.Added.Num(), Plan.Deferred);
        const FString Price = !bPriced || Parts.IsEmpty() ? BuildText::Label(
            TEXT("暂无材料报价"),TEXT("No material estimate")).ToString() : CostText(Cost, Bag ? &Bag->GetSnapshot() : nullptr);
        const FString Action = bReady ? BuildText::Label(TEXT("松开确认本次施工"),TEXT("Release to confirm")).ToString() :
            !EndAim.IsZero() && Check == EPlacement::Invalid ?
                TEXT("只有不含地基、全由拼装零件组成的组合可以拖动重复，请单击放置一组") :
                BuildText::Reason(Check).ToString();
        Hint += FString::Printf(TEXT("   ·   %s\n%s%s"), *Price, *Problem, *Action);

        // 点击时重新求解。场景与私有版本变化后先展示新结果，不能收取上次预览未显示的费用。
        const bool bConfirm = bClick && bReady && !Operation && !View->Placements.Pending();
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
            Remaining = Plan.Deferred;
            if (RefitSerial) bRefitSent = true;
            Submitted = *Candidate;
            SubmittedBy = View->Walker;
            bRetried = false;
            Candidate.Reset();
            Deadline = View->Placements.Deadline();
            Notice = TEXT("已提交，等待服务端回执");
            Hint.Reset();
            Preview.Clear();
        }
    }
}
