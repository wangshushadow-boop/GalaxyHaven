#include "Building/GHConstructionTarget.h"
#include "Building/GHBuildingView.h"
#include "Building/GHPlacementSequence.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "Camera/GHCamera.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

using namespace GH::Building;

void FConstructionTarget::Clear()
{
    Focus.ClearUnpinned();
    Tool.ClearPreview();
    Buildings.ClearPreview();
}

void FConstructionTarget::Aim(EGHBuildAction Action, FVector Eye, FVector Direction, FVector2D Position,
    bool bDrag, bool bShot, FGHBuildRequest* Start)
{
    if (Tool.Draft().Stroke) Direction = FBuildGesture::DragEndAim(Pawn, *Tool.Draft().Stroke, Eye, Direction);
    if (Action != EGHBuildAction::Place || bShot) Tool.ClearPreview();
    if (bShot || Action == EGHBuildAction::Block) AimBlock(Eye, Direction, bShot, Start);
    else if (Action == EGHBuildAction::Winch) AimWinch(Eye, Direction);
    else if (Action == EGHBuildAction::StrikeJoint) AimJoint(Eye, Direction);
    else if (Action == EGHBuildAction::Blast) AimBlast(Eye, Direction);
    else if (bDrag) PreviewStock(Tool.Batch(Direction));
    else if (Tool.Draft().Stroke)
    {
        AimPart(Action, Tool.Draft().Stroke->Eye, Tool.Draft().Stroke->Aim, nullptr);
        if (Tool.Shown() && !FPlacementSequence::SamePlacement(*Tool.Draft().Stroke, *Tool.Shown()))
        {
            BrushHint = BuildText::Reason(EPlacement::Stale);
            Clear();
        }
        return;
    }
    else AimPart(Action, Eye, Direction, Start);
    Tool.RememberPreview(Position);
}

void FConstructionTarget::AimWinch(FVector Eye, FVector Aim)
{
    FGHBuildRequest Request;
    const auto& Winch = Pawn.WinchTool().State();
    FVector A, B;
    const int32 Points = Pawn.WinchTool().GetPoints(A, B);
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
    const auto Result = Pawn.WinchTool().Preview(Eye, Aim, Request);
    if (Result != EPlacement::Ready && Result != EPlacement::Miss)
    {
        BrushHint = PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    BrushHint = Points ? LOCTEXT("WinchB","左键选择另一构件或残件上的 B 点  ·  X 取消")
                       : LOCTEXT("WinchA","瞄准建筑或残件，左键选择绞盘 A 点");
    if (Result != EPlacement::Ready) return Buildings.HidePreview();
    Tool.Show(Request);
    Buildings.ShowWinchPoint(*Camera.Actor(), Material, Request.Hit, Points ? &A : nullptr);
}

void FConstructionTarget::AimJoint(FVector Eye, FVector Aim)
{
    FPiece Plan;
    FGHBuildRequest Request;
    FVector Marker = FVector::ZeroVector;
    int32 Count = 0;
    const auto Result = Pawn.Construction().PreviewJoint(Eye,Aim,Tool.SelectedJoint(),Plan,Request,&Marker,&Count);
    Tool.UpdateJoints(Count);
    Buildings.Outlines.ReportPreview(Result == EPlacement::BrokenJoint,TEXT("Joint"),Result,{},Request);
    if (Result != EPlacement::Ready && Result != EPlacement::BrokenJoint)
    {
        BrushHint = Result == EPlacement::Miss ? BuildText::Label(TEXT("瞄准方材查看接头"),
            TEXT("Aim at stock to inspect joints")) : BuildText::Reason(Result);
        return Buildings.HidePreview();
    }
    const bool bReady = Result == EPlacement::Ready;
    // 已断接头仍可查看，切换前不能再次提交。
    if (bReady) Tool.Show(Request);
    BrushHint = FText::Format(BuildText::Label(TEXT("接头 {0}/{1}  ·  支撑件 #{2}  ·  {3}"),
        TEXT("Joint {0}/{1}  ·  Support #{2}  ·  {3}")),Request.JointIndex+1,Tool.Joints(),Request.LowerId,
        bReady ? FText::Format(BuildText::Label(TEXT("{0} 断开连接"),TEXT("{0} to disconnect")),
            Settings.Label(EKeys::LeftMouseButton)) : BuildText::Reason(Result));
    Buildings.ShowConnection(*Camera.Actor(), Material, Marker, bReady);
}

void FConstructionTarget::AimBlast(FVector Eye, FVector Aim)
{
    FPiece Plan;
    FGHBuildRequest Request;
    TArray<int32> Targets;
    const auto Result = Pawn.Construction().PreviewBlast(Eye, Aim, Plan, Request, &Targets);
    if (Result != EPlacement::Ready)
    {
        BrushHint = Result == EPlacement::NoChange ? LOCTEXT("NoBlast","范围内没有可爆破的构件") :
            Result == EPlacement::Miss ? LOCTEXT("AimBlast","瞄准静态建筑，查看球形爆破范围") : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->Structures().BlastRadius() <= 0.)
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    // 只列出直接命中的构件，连锁失支仍由专服裁决。
    const double Radius = State->Structures().BlastRadius();
    Tool.Show(Request);
    FString Affected;
    for (int32 I = 0; I < FMath::Min(3, Targets.Num()); ++I)
        Affected += FString::Printf(TEXT(" #%d"), Targets[I]);
    if (Targets.Num() > 3) Affected += TEXT(" …");
    BrushHint = FText::Format(LOCTEXT("BlastRange","左键引爆  ·  半径 {0} 厘米  ·  命中 {1} 件{2}  ·  可能坍塌"),
        Radius, Targets.Num(), FText::FromString(Affected));
    Buildings.ShowBlast(*Camera.Actor(), Material,
        FTransform(Plan.Pose().GetRotation(), Request.Hit, FVector(Radius)));
}

#undef LOCTEXT_NAMESPACE
