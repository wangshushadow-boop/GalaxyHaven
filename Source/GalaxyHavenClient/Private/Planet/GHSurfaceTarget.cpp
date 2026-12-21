#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/GameViewportClient.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHHotbar.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/SViewport.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

bool SGHPlanetView::HasTerrainTool() const
{
    return bWalking && !bBuilding && Walker.IsValid() && GH::Planet::TerrainTool(Walker->HeldItem()).IsSet();
}

bool SGHPlanetView::AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const
{
    // 用实际游戏视口换算物理像素，兼容编辑器嵌入窗口和桌面缩放。
    auto* Client = Player->GetWorld()->GetGameViewport();
    const auto View = Client ? Client->GetGameViewportWidget() : nullptr;
    if (!View) return false;
    const auto& Geo = View->GetCachedGeometry();
    if (!Geo.IsUnderLocation(Position)) return false;
    FVector2D Pixels;
    Client->GetViewportSize(Pixels);
    const FVector2D Pixel = FVector2D(Geo.AbsoluteToLocal(Position)) * Pixels / FVector2D(Geo.GetLocalSize());
    if (!Player->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return false;
    if ((!bBuilding && !BlueprintActive()) || !Walker.IsValid()) return true;

    // 截取原相机射线进入施工范围的部分。近场起点随准星移动，不能直接用相机前向代替。
    constexpr double Radius = GH::Building::ViewRadiusCm - 10.;
    const FVector ToBody = Walker->GetActorLocation() - Eye;
    if (ToBody.SizeSquared() <= FMath::Square(Radius)) return true;
    const double Along = ToBody.Dot(Aim);
    const double SpanSq = FMath::Square(Radius) - (ToBody - Along * Aim).SizeSquared();
    if (Along <= 0 || SpanSq <= 0) return false;
    const FVector Near = Eye + Aim * (Along - FMath::Sqrt(SpanSq));
    if (Walker->GetWorld()->LineTraceTestByChannel(Eye, Near, ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(BuildCamera),true,Walker.Get()))) return false;
    Eye = Near;
    return true;
}

void SGHPlanetView::AimBrush(FVector2D Position, bool bApply, FGHBuildRequest* Start)
{
    const bool bShot = IsShooting();
    const bool bTerrain = !bBuilding && !bShot;
    // 同一位置的钻切与填土沿用玩家看到的目标，包括当时的材料和建筑版本。
    if (bApply && bTerrain && BrushHit && BrushHit->Pointer.Equals(Position, .25)) return SubmitBrush();

    BrushHit.Reset();
    bCanBrush = false;
    BrushHint = FText::GetEmpty();
    if (!bApply || bTerrain)
    {
        PreviewTarget(Position, bShot, bApply ? nullptr : Start);
        if (bApply) SubmitBrush();
        return;
    }

    ON_SCOPE_EXIT { UpdateBrushMaterial(); };
    // 试射按点击当时的光标和相机重新取点。建造仍须复核已经显示的预览。
    if (bShot) PreviewTarget(Position, true);
    else if (ActionMode == EGHBuildAction::Place || ActionMode == EGHBuildAction::Reinforce)
    {
        const auto Shown = BuildPreview;
        PreviewTarget(Position, false);
        if (!BuildPreview) return;
        if (!Shown || !GH::Building::FPlacementSequence::SamePlacement(*Shown, *BuildPreview))
        {
            BrushHint = LOCTEXT("ConfirmPlacement","预览已更新，请再次确认");
            return;
        }
        BuildPreview = Shown;
    }
    if (Walker.IsValid() && BuildPreview.IsSet() && (Position - PreviewPoint).SizeSquared() <= 16)
    {
        const bool bPlace = ActionMode == EGHBuildAction::Place && !bShot;
        const int32 Operation = bPlace ? SubmitPlacement(*BuildPreview) : Walker->SubmitBuild(*BuildPreview);
        if (bShot) PendingShot = Operation;
        else if (Operation && bPlace) Placement.ReleaseSnap();
    }
    ClearBuildPreview();
}

void SGHPlanetView::PreviewTarget(FVector2D Position, bool bShot, FGHBuildRequest* Start)
{
    using namespace GH::Planet;
    ON_SCOPE_EXIT { UpdateBrushMaterial(); };
    if (!Player.IsValid() || !Walker.IsValid() || (PointerState.IsDragging() && !StrokeStart && !HasTerrainTool())) return ClearBuildPreview();
    const bool bSoil = bBagOpen && PressedEntry && *PressedEntry == GH::Pack::EEntry::Soil;
    const auto Active = bSoil ? TOptional<ETool>(ETool::Fill) : TerrainTool(Walker->HeldItem());
    if (!bBuilding && !bShot && !Active) return ClearBuildPreview();
    // 从世界开始的拖选可跨过工具栏。悬停按钮时不在按钮后取新目标。
    if (!IsMouseLook() && !bPulling && !StrokeStart && !IsWorldPoint(Position)) return ClearBuildPreview();
    if (CurrentDistance > NearCameraCm && bShot)
    {
        BrushHint = LOCTEXT("ReturnToShot","拉近镜头后射击");
        return ClearBuildPreview();
    }
    FVector Eye, Aim;
    if (!AimRay(Position, Eye, Aim))
    {
        if (bBuilding) BrushHint = INVTEXT("请瞄准角色附近的可见位置  ·  Ctrl + 滚轮缩放");
        return ClearBuildPreview();
    }
    // 远景拖动的两条射线原点不同。按真实命中点折回按下时的视点，保持同一笔的起点。
    const auto& Anchor = StrokeStart;
    if (Anchor && CurrentDistance > NearCameraCm && !Eye.Equals(Anchor->Eye, 1.))
    {
        FHitResult End;
        const bool bHit = Walker->GetWorld()->LineTraceSingleByChannel(End, Eye, Eye + Aim * 3000., ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildDrag),true,Walker.Get()));
        const FVector Target = bHit ? End.ImpactPoint : Eye + Aim * (Anchor->Hit - Eye).Dot(Aim);
        Aim = (Target - Anchor->Eye).GetSafeNormal();
    }
    if (!bShot && !bBuilding)
    {
        AimTerrain(Eye,Aim,Position,Brushes[uint8(Active.GetValue())]);
        return;
    }
    if (bShot || ActionMode == EGHBuildAction::Block) return AimBlock(Eye, Aim, Position, Start);
    if (ActionMode == EGHBuildAction::MaterialSwap)
    {
        AimBuilding(Eye,Aim,Position);
        if (Start && BuildPreview) *Start = *BuildPreview;
        if (Anchor && BuildPreview && !GH::Building::FPlacementSequence::SamePlacement(*Anchor,*BuildPreview))
            ClearBuildPreview();
        return;
    }
    if (ActionMode == EGHBuildAction::Place)
    {
        using namespace GH::Building;
        const bool bDrag = Anchor && FBuildGesture::Moved(PressPoint, Position,
            GH::Debug::Read(Player->GetWorld(), EGHParam::BuildPixels), Preferences->Get(GH::Options::EId::Scale));
        if (Construction.HasRecipe() || (bDrag && FBuildGesture::Drag(Part) != EGHBuildRecipe::Single))
        {
            PreviewPoint = Position;
            return AimBatch(Eye, Anchor && !bDrag ? Anchor->Aim : Aim, Start);
        }
        if (bDrag)
        {
            BrushHint = INVTEXT("该构件没有可重复的连接，请单击放置");
            return ClearBuildPreview();
        }
        if (Anchor)
        {
            AimBuilding(Anchor->Eye, Anchor->Aim, PressPoint);
            if (BuildPreview && !FPlacementSequence::SamePlacement(*Anchor, *BuildPreview))
            {
                BrushHint = PlacementMessage(EPlacement::Stale);
                ClearBuildPreview();
            }
            return;
        }
        AimBuilding(Eye, Aim, Position);
        if (Start)
        {
            if (BuildPreview) *Start = *BuildPreview;
            else if (Part != EPart::Module && FBuildGesture::Drag(Part) != EGHBuildRecipe::Single)
            {
                // 已有地基也可作为拖动起点。先核对占用，不给单击提供替代请求。
                TArray<FPiece> Existing;
                FGHBuildRequest Origin;
                const auto Recipe = FBuildGesture::Drag(Part);
                const int32 Turns = Part == EPart::Foundation ? Placement.Turns :
                    SlotCount(Part) ? Placement.LastSlot : Placement.Rotation/6;
                if (Walker->PreviewBatch(Eye,Aim,Aim,Recipe,Part,Turns,AutoLevel,
                    Existing,Origin,nullptr,Part == EPart::Foundation ? Placement.LiftSteps : 0) == EPlacement::NoChange)
                    *Start = Origin;
            }
        }
        return;
    }
    if (IsWallTool())
    {
        PreviewPoint = Position;
        return AimWall(Eye, Aim, Start);
    }
    AimBuilding(Eye, Aim, Position);
}

GH::Planet::EBrushResult SGHPlanetView::TraceTerrain(FVector& Eye, FVector Aim,
    const FTerrainBrush& Settings, FHitResult& Hit) const
{
    using GH::Planet::EBrushResult;
    const FVector Body = Walker->GetActorLocation();
    const double CameraRange = FVector::Dist(Eye, Body);
    EBrushResult Result = EBrushResult::Miss;
    if (CameraRange <= NearCameraCm)
    {
        Result = Walker->TraceBrush(Settings, Eye, Aim, Hit);
        if (Hit.bBlockingHit) return Result;
    }

    // 用实际镜头找到最前方的面。远景只回传该面之前的短射线，避免大坐标在网络量化后偏离。
    const double Length = CameraRange + 200. * (Terrain->Radius() + GH::Planet::FHomeTerrain::MaxRelief);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TerrainPointer), false, Walker.Get());
    if (!Walker->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * Length, ECC_Visibility, Query)) return Result;
    if (FVector::DistSquared(Hit.ImpactPoint, Body) > FMath::Square(Settings.RangeCm)) return EBrushResult::TooFar;
    Eye = Hit.ImpactPoint - Aim * FMath::Min(double(Hit.Distance), FTerrainBrush::ProbeCm);
    return Walker->TraceBrush(Settings, Eye, Aim, Hit);
}

void SGHPlanetView::AimTerrain(FVector Eye, FVector Aim, FVector2D Position, FTerrainBrush Settings)
{
    using namespace GH::Planet;
    const ETool Tool = Settings.Tool;
    Settings.Tune(Walker->GetWorld());
    FHitResult Hit;
    const EBrushResult Result = TraceTerrain(Eye, Aim, Settings, Hit);
    if (Hit.bBlockingHit)
    {
        const bool bSurface = Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
        if (bSurface) Settings.FitSurface(Hit,Aim);
        const uint8 Resource = bSurface ? Terrain->SurfaceMaterial((Hit.ImpactPoint-HomeCenter)/100.,Hit.ImpactNormal)
                                        : uint8(GH::Inventory::ResourceCount);
        BrushHit = FBrushTarget{Eye,Aim,Hit.ImpactPoint,Position,Settings,bSurface,Resource,0};
    }
    bCanBrush = Result == EBrushResult::Ready;
    switch (Result)
    {
    case EBrushResult::Miss:
        BrushHint = Tool == ETool::Dig ? INVTEXT("请瞄准地形、落石或建筑") :
            Hit.bBlockingHit ? LOCTEXT("NotGround","请指向地表") : LOCTEXT("NoHit","未对准地面");
        return;
    case EBrushResult::TooFar: BrushHint = FText::Format(LOCTEXT("TooFar", "请靠近目标，施工距离为 {0} 米"), FText::AsNumber(Settings.RangeCm / 100.)); return;
    case EBrushResult::Overlap: BrushHint = LOCTEXT("Overlap", "填土会覆盖角色、岩块或建筑，请调整位置"); return;
    case EBrushResult::Blocked: BrushHint = LOCTEXT("Blocked", "前方有遮挡，请调整位置"); return;
    case EBrushResult::Ready: break;
    }
    if (!BrushHit) { bCanBrush = false; return; }
    if (!BrushHit->bTerrain)
    {
        if (auto* Rock = Cast<AGHFallenRock>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = INDEX_NONE;
            BrushHit->MovingTarget = Rock;
            BrushHint = INVTEXT("破碎岩块");
            return;
        }
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !State->IsBuildingReady()) { bCanBrush = false; return; }
        BrushHit->BuildVersion = State->GetBuildRevision();
        if (auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = Group->GetGroupId();
            BrushHit->MovingTarget = Group;
            BrushHint = INVTEXT("切削建筑残件");
        }
        else if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            Box && State->GetHomePieces().IsValidIndex(Box->PieceIndex))
        {
            BrushHit->TargetPiece = State->GetHomePieces()[Box->PieceIndex].Id;
            BrushHint = INVTEXT("局部拆除");
        }
        else bCanBrush = false;
        return;
    }
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    const bool bFree = Bag && Bag->GetSnapshot().bFreeTerrain;
    if (!Bag || !Bag->GetSnapshot().Revision || (Tool != ETool::Fill && !bFree && Bag->IsPending()))
    {
        bCanBrush = false;
        BrushHint = LOCTEXT("WaitInventory","正在同步材料");
        return;
    }
    BrushHit->InventoryRevision = Bag->GetSnapshot().Revision;
    using namespace GH::Inventory;
    if (Tool == ETool::Fill)
        BrushHint = LOCTEXT("FreeFill","填充  ·  不消耗材料");
    else
    {
        const auto Item = BrushHit->Material;
        FString Hint = Item < ResourceCount ? GH::Inventory::MaterialName(Item) : TEXT("");
        if (Settings.Tool == ETool::Tunnel) Hint += FString::Printf(TEXT("   ·   沿瞄准方向开凿 %g 米"),Settings.LengthM);
        if (bFree) Hint += TEXT("   ·   采集无上限");
        BrushHint = FText::FromString(Hint);
    }
}

#undef LOCTEXT_NAMESPACE
