#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "GameFramework/PlayerController.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

void SGHPlanetView::ClearBuildPreview()
{
    if (!BlueprintActive() && BuildPin == EBuildPin::None) Construction.Focus.Reset();
    BuildPreview.Reset();
    Placement.PreviewTwist.Reset();
    Construction.Outlines.Clear();
    Buildings.HidePreview();
}

void SGHPlanetView::AimBuilding(FVector Eye, FVector Aim, FVector2D Position, FGHBuildRequest* Start)
{
    // 已断接头和被占用的接点仍可查看。只有本次命中可提交时才记录请求和点击位置。
    if (ActionMode != EGHBuildAction::Place) BuildPreview.Reset();
    switch (ActionMode)
    {
    case EGHBuildAction::Winch: AimWinch(Eye, Aim); break;
    case EGHBuildAction::StrikeJoint: AimJoint(Eye, Aim); break;
    case EGHBuildAction::Blast: AimBlast(Eye, Aim); break;
    default: AimPart(Eye, Aim, Start); break;
    }
    if (BuildPreview) PreviewPoint = Position;
}

void SGHPlanetView::AimWinch(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    const auto& Winch = Walker->GetWinch();
    FVector A, B;
    const int32 Points = Walker->GetWinchPoints(A, B);
    if (Points != int32(Winch.A.Id != 0) + int32(Winch.B.Id != 0))
    {
        BrushHint = LOCTEXT("AwaitWinch","等待绞盘锚点同步");
        return Buildings.HidePreview();
    }
    if (Points == 2)
    {
        BrushHint = FText::Format(Winch.bReeling
            ? LOCTEXT("Reeling","收绳中  ·  间距 {0} 厘米  ·  R 暂停  ·  X 解除")
            : LOCTEXT("ReelPaused","已暂停  ·  间距 {0} 厘米  ·  R 收绳  ·  X 解除"),
            FMath::RoundToInt(FVector::Distance(A,B)));
        return Buildings.HidePreview();
    }
    const auto Result = Walker->PreviewWinch(Eye, Aim, Request);
    if (Result != EPlacement::Ready && Result != EPlacement::Miss)
    {
        BrushHint = PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    BrushHint = Points ? LOCTEXT("WinchB","左键选择另一构件或残件上的 B 点  ·  X 取消")
                       : LOCTEXT("WinchA","瞄准建筑或残件，左键选择绞盘 A 点");
    if (Result != EPlacement::Ready) return Buildings.HidePreview();
    BuildPreview = Request;
    Buildings.ShowWinchPoint(*Camera.Get(), TerrainMaterial.Get(), Request.Hit, Points ? &A : nullptr);
}

void SGHPlanetView::AimJoint(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    FVector Marker = FVector::ZeroVector;
    auto Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request, &Marker);
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    // 同一支撑件可有多个独立接面。已断面也要保持原序号，不能令选择跳到相邻接头。
    JointCount = State && State->IsBuildingReady() && Plan.Id > 0 ?
        FMath::Max(1,GH::Building::JointCount(State->GetHomePieces(),Plan)) : 1;
    if (JointIndex < 0 || JointIndex >= JointCount)
    {
        JointIndex = 0;
        Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request, &Marker);
    }
    Construction.Outlines.ReportPreview(Result == EPlacement::BrokenJoint,TEXT("Joint"),Result,{},Request);
    if (Result != EPlacement::Ready && Result != EPlacement::BrokenJoint)
    {
        BrushHint = Result == EPlacement::Miss ? BuildText::Label(TEXT("瞄准方材查看接头"),
            TEXT("Aim at stock to inspect joints")) : BuildText::Reason(Result);
        return Buildings.HidePreview();
    }
    const bool bReady = Result == EPlacement::Ready;
    // 已断接头仍可查看，切换前不能再次提交。
    if (bReady) BuildPreview = Request;
    BrushHint = FText::Format(BuildText::Label(TEXT("接头 {0}/{1}  ·  支撑件 #{2}  ·  {3}"),
        TEXT("Joint {0}/{1}  ·  Support #{2}  ·  {3}")),Request.JointIndex+1,JointCount,Request.LowerId,
        bReady ? FText::Format(BuildText::Label(TEXT("{0} 断开连接"),TEXT("{0} to disconnect")),
            Preferences->Label(EKeys::LeftMouseButton)) : BuildText::Reason(Result));
    Buildings.ShowConnection(*Camera.Get(), TerrainMaterial.Get(), Marker, bReady);
}

void SGHPlanetView::AimBlast(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    TArray<int32> Targets;
    const auto Result = Walker->PreviewBlast(Eye, Aim, Plan, Request, &Targets);
    if (Result != EPlacement::Ready)
    {
        BrushHint = Result == EPlacement::NoChange ? LOCTEXT("NoBlast","范围内没有可爆破的构件") :
            Result == EPlacement::Miss ? LOCTEXT("AimBlast","瞄准静态建筑，查看球形爆破范围") : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->GetBlastRadius() <= 0.)
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    // 只列出直接命中的构件，连锁失支仍由专服裁决。
    const double Radius = State->GetBlastRadius();
    BuildPreview = Request;
    FString Affected;
    for (int32 I = 0; I < FMath::Min(3, Targets.Num()); ++I)
        Affected += FString::Printf(TEXT(" #%d"), Targets[I]);
    if (Targets.Num() > 3) Affected += TEXT(" …");
    BrushHint = FText::Format(LOCTEXT("BlastRange","左键引爆  ·  半径 {0} 厘米  ·  命中 {1} 件{2}  ·  可能坍塌"),
        Radius, Targets.Num(), FText::FromString(Affected));
    Buildings.ShowBlast(*Camera.Get(), TerrainMaterial.Get(),
        FTransform(Plan.Pose().GetRotation(), Request.Hit, FVector(Radius)));
}

#undef LOCTEXT_NAMESPACE
