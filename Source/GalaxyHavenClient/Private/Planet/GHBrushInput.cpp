#include "Planet/GHBrushInput.h"
#include "Planet/GHPlanetCatalog.h"
#include "Building/GHBuildingDebris.h"
#include "UI/Building/GHBuildText.h"
#include "Camera/GHCamera.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

using GH::Interaction::ESiteResult;

#define LOCTEXT_NAMESPACE "GHPlanet"

using namespace GH::Planet;

void FBrushInput::Press()
{
    bDrillHeld = true;
    DrillPress = DrillPress == MAX_uint32 ? 1 : DrillPress+1;
    SubmittedCut = {};
    NextDrill = 0.;
}

bool FBrushInput::CanSubmit(const AGHPlanetCharacter& Pawn) const
{
    if (!Ready() || !Pawn.TerrainTool() || Pawn.GetTraversal() != EGHTraversal::None) return false;
    const auto Mode = TerrainTool(Pawn.HeldItem());
    const auto& Target = *BrushHit;
    if (!Mode || uint8(*Mode) != Target.Tool) return false;
    if (*Mode == ETool::Dig && (!Due() || Target.MovingTarget.IsStale())) return false;
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    return State && Target.CoverageGeneration && Target.CoverageGeneration == State->Planet().LocalCoverage();
}

void FBrushInput::Submitted(const UWorld& World)
{
    const auto& Target = *BrushHit;
    if (bDrillHeld)
    {
        // 每次按下只伐一棵，树干消失后不继续钻向后方地面。
        NextDrill = Target.TreeId != INDEX_NONE ? TNumericLimits<double>::Max() : FPlatformTime::Seconds() +
            FMath::Max(.02, GH::Debug::Read(&World, EGHParam::TerrainInterval) / 1000.);
    }
    if (Target.DrillStroke) SubmittedCut = Target.Cut;
    LastClick = Target.ImpactPoint;
    ClickUntil = FPlatformTime::Seconds() + .18;
}

ESiteResult FBrushInput::Trace(const AGHPlanetCharacter& Pawn, FVector& Eye, FVector Aim,
    const FTerrainBrush& Settings, const FHomeTerrain& Terrain, FHitResult& Hit) const
{
    const auto* Stroke = bDrillHeld && SubmittedCut.Id && Settings.Tool == ETool::Dig ?
        &SubmittedCut : nullptr;
    const FVector Body = Pawn.GetActorLocation();
    const double CameraRange = FVector::Dist(Eye, Body);
    ESiteResult Result = ESiteResult::Miss;
    if (CameraRange <= FGHCamera::NearCameraCm)
    {
        Result = Pawn.TerrainTool()->TraceBrush(Settings,Eye,Aim,Hit,Stroke);
        if (Hit.bBlockingHit || Result == ESiteResult::Pending) return Result;
    }

    // 用实际镜头找到最前方的面。远景只回传该面之前的短射线，避免大坐标在网络量化后偏离。
    const double Length = CameraRange + 200. * Terrain.OuterRadius();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TerrainPointer), false, &Pawn);
    const bool bHit = Pawn.GetWorld()->LineTraceSingleByChannel(Hit,Eye,Eye+Aim*Length,ECC_Visibility,Query);
    if (!(Stroke && Stroke->Project(Eye,Aim,Length,Hit)) && !bHit) return Result;
    if (FVector::DistSquared(Hit.ImpactPoint, Body) > FMath::Square(Settings.RangeCm)) return ESiteResult::TooFar;
    Eye = Hit.ImpactPoint - Aim * FMath::Min(double(Hit.Distance), FTerrainBrush::ProbeCm);
    return Pawn.TerrainTool()->TraceBrush(Settings,Eye,Aim,Hit,Stroke);
}

void FBrushInput::Preview(AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim,
    FVector2D Position, ETool Tool, FText& BrushHint)
{
    if (!Pawn.TerrainTool()) return;
    auto Settings = Brushes[uint8(Tool)];
    Settings.Tune(Pawn.GetWorld());
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().LocalCoverage() || !State->Planet().Structures().IsReady() || Settings.Revision < 0)
    {
        BrushHint = INVTEXT("正在同步施工现场");
        return;
    }
    if (Protected(*Pawn.GetWorld(), Pawn.GetActorLocation()))
    {
        bCanBrush = false;
        BrushHint = INVTEXT("保护区禁止采集或地形编辑");
        return;
    }
    FHitResult Hit;
    const auto Terrain = State->Planet().Terrain();
    const ESiteResult Result = Trace(Pawn, Eye, Aim, Settings, *Terrain, Hit);
    // 开孔后射线可能穿过墙面。保持本笔所属的建筑，移回相邻构件仍可继续。
    if (bDrillHeld && SubmittedCut.Id && Hit.GetComponent() && !Cast<UGHBuildingBox>(Hit.GetComponent()) &&
        !Cast<AGHBuildingDebris>(Hit.GetActor())) return;
    if (Hit.bBlockingHit)
    {
        // 保留实际工具和原始档位，贴壁切换只影响预览，专服会独立复算。
        const FGHTerrainRequest Request(*State, Settings, Eye, Aim, Hit.ImpactPoint);
        const bool bSurface = Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
        if (bSurface) Settings.FitSurface(Hit,Aim);
        const uint8 Resource = bSurface ? Terrain->SurfaceMaterial(State->Planet().Frame().ToLocal(Hit.ImpactPoint), Hit.ImpactNormal)
                                        : uint8(GH::Inventory::ResourceCount);
        BrushHit = FBrushTarget{Request, Position, Settings, bSurface, Resource};
    }
    bCanBrush = Result == ESiteResult::Ready;
    switch (Result)
    {
    case ESiteResult::Miss:
        BrushHint = Tool == ETool::Dig ? INVTEXT("请瞄准地形、树干、落石或建筑") :
            Hit.bBlockingHit ? LOCTEXT("NotGround","请指向地表") : LOCTEXT("NoHit","未对准地面");
        return;
    case ESiteResult::TooFar: BrushHint = FText::Format(LOCTEXT("TooFar", "请靠近目标，施工距离为 {0} 米"), FText::AsNumber(Settings.RangeCm / 100.)); return;
    case ESiteResult::Overlap: BrushHint = LOCTEXT("Overlap", "填土会覆盖角色、树干、岩块或建筑，请调整位置"); return;
    case ESiteResult::Blocked: BrushHint = LOCTEXT("Blocked", "前方有遮挡，请调整位置"); return;
    case ESiteResult::Pending: BrushHint = LOCTEXT("Pending", "施工区域正在加载，请稍后再试"); return;
    case ESiteResult::Protected: BrushHint = INVTEXT("保护区禁止采集或地形编辑"); return;
    case ESiteResult::Ready: break;
    }
    if (!BrushHit) { bCanBrush = false; return; }
    if (auto* Scene = State->Planet().Scene(); Scene && !BrushHit->bTerrain && Hit.GetComponent())
        BrushHit->TreeId = Scene->TreeId(Hit.GetComponent());
    const bool bTree = BrushHit->TreeId != INDEX_NONE;
    if (!BrushHit->bTerrain && !bTree)
    {
        if (auto* Rock = Cast<AGHFallenRock>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = INDEX_NONE;
            BrushHit->MovingTarget = Rock;
            BrushHint = INVTEXT("破碎岩块");
            return;
        }
        if (!Hit.GetComponent() && bDrillHeld && SubmittedCut.Id)
        {
            BrushHit->TargetPiece = SubmittedCut.TargetId;
            BrushHit->MovingTarget = SubmittedCut.Moving;
        }
        else if (auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = Group->GetGroupId();
            BrushHit->MovingTarget = Group;
        }
        else if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            Box && State->Planet().Structures().Pieces().IsValidIndex(Box->PieceIndex))
        {
            const auto& Part = State->Planet().Structures().Pieces()[Box->PieceIndex];
            if (!Part.Fixed() || !Part.Owns(Box)) { bCanBrush = false; return; }
            BrushHit->TargetPiece = Part.Id;
        }
        else { bCanBrush = false; return; }
        // 每帧只试算。连续开孔从上一笔实际提交的端点开始，避免漏掉帧间位移。
        if (bDrillHeld)
        {
            BrushHit->DrillStroke = DrillPress;
            BrushHit->Cut = SubmittedCut;
        }
        bCanBrush = BrushHit->Cut.Advance(BrushHit->DrillStroke,Hit,Settings.CuttingRadiusCm());
        BrushHit->Cut.TargetId = BrushHit->TargetPiece;
        if (!bCanBrush)
        {
            BrushHint = INVTEXT("松开左键重新定位");
            return;
        }
        using GH::Building::EPlacement;
        const auto Status = State->Planet().Structures().CheckOpening(BrushHit->Cut,
            BrushHit->MovingTarget.IsValid() ? BrushHit->TargetPiece : 0);
        if (Status != EPlacement::Ready)
        {
            bCanBrush = false;
            BrushHit->bIdleCut = bDrillHeld && Status == EPlacement::NoChange;
            BrushHint = BrushHit->bIdleCut ? INVTEXT("拖动继续开孔") :
                Status == EPlacement::MillInUse ? INVTEXT("请先完成支撑上的生产工单") :
                GH::Building::BuildText::Reason(Status);
            return;
        }
        BrushHint = INVTEXT("开孔");
        return;
    }
    const auto* Bag = Pawn.GetController() ? Pawn.GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const bool bFree = !bTree && Bag && Bag->GetSnapshot().bFreeTerrain;
    const bool bFreeFill = Tool == ETool::Fill && !Settings.bPaidFill;
    if (!Bag || !Bag->GetSnapshot().Revision || (!bFreeFill && !bFree && Bag->IsPending()))
    {
        bCanBrush = false;
        BrushHint = LOCTEXT("WaitInventory","正在同步材料");
        return;
    }
    BrushHit->InventoryRevision = Bag->GetSnapshot().Revision;
    using namespace GH::Inventory;
    if (bTree)
    {
        const auto& Stock = Bag->GetSnapshot();
        const int32 WoodCount = Terrain->TreeWood();
        bCanBrush = Stock.CanReceiveMaterial(Wood,WoodCount);
        BrushHint = bCanBrush ? FText::Format(LOCTEXT("ChopTree", "伐木  ·  木材 +{0}"), FText::AsNumber(WoodCount))
                             : LOCTEXT("WoodFull", "木材存放空间不足");
    }
    else if (Tool == ETool::Fill)
        BrushHint = bFreeFill ? LOCTEXT("FreeFill","填充  ·  不消耗材料") :
            LOCTEXT("PaidFill","填充  ·  每格消耗 1 份泥土，泥土不足时使用石材");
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
