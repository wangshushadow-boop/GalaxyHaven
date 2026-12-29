#include "Building/GHBuildAuthority.h"
#include "Algo/Count.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlockMaterial.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Building/GHBlueprintComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

namespace
{
    bool SameBuildHit(const FGHBuildRequest& Actual, const FGHBuildRequest& Expected)
    {
        return Actual.TargetId == Expected.TargetId &&
            Actual.Hit.Equals(Expected.Hit, 1.);
    }
}

EPlacement FGHBuildAuthority::Decide(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId)
{
    const auto* Controller = Cast<APlayerController>(Player.GetController());
    auto* State = Player.GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (!Player.HasAuthority() || Player.GetNetMode() != NM_DedicatedServer ||
        !Controller || Controller->GetPawn() != &Player || !Scene || !Scene->IsReady() ||
        Request.Eye.ContainsNaN() || Request.Hit.ContainsNaN() || Request.ExpectedFloor.ContainsNaN() ||
        Request.Aim.ContainsNaN() || !Request.Aim.IsNormalized()) return EPlacement::Invalid;
    const bool bBlueprint = Request.Action == EGHBuildAction::Blueprint;
    if (!Request.Grip.Valid() || (Request.Grip != FGHGrip{} && Request.Action != EGHBuildAction::Place && !bBlueprint))
        return EPlacement::Invalid;
    // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
    if (Request.Action != EGHBuildAction::Release && !Player.Actions().Allows(EGHMotion::Tool))
        return EPlacement::Blocked;
    // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
    if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
        return Player.WinchTool().Decide(Request, PieceId);
    // 旧火可能先烧断支撑。沿用下面的版本检查，拒绝基于旧结构的修复或施工。
    State->Planet().Structures().AdvanceBurns();
    if (Request.PlacementRevision != PlacementVersion(*Player.GetWorld())) return EPlacement::Stale;
    if (State->Planet().Structures().Revision() == MAX_int32) return EPlacement::Invalid;
    // 先检查射线和作用半径。各工具仍要复核真实命中，组合和跨距在提交前再检查全部构件。
    const double Radius = Request.Action == EGHBuildAction::Blast ? State->Planet().Structures().BlastRadius() :
        Request.Action == EGHBuildAction::Block ? GH::Debug::Read(Player.GetWorld(), EGHParam::ShellRadiusCm) : 0.;
    const FBox Bounds = (FBox(ForceInit) + Request.Eye + Request.Hit).ExpandBy(Radius + 2.);
    if (!State->Planet().IsCurrentSite(Request.TerrainRevision, Request.Revision, Bounds)) return EPlacement::Stale;
    if (bBlueprint)
    {
        auto* Blueprints = Controller->FindComponentByClass<UGHBlueprintComponent>();
        return Blueprints ? Blueprints->Decide(Request, PieceId) : EPlacement::Invalid;
    }

    const FGHBuildAuthority Build(Player, *State, Request);
    switch (Request.Action)
    {
    case EGHBuildAction::Winch: return Player.WinchTool().Decide(Request, PieceId);
    case EGHBuildAction::Block: return Player.Construction().DecideBlock(Request, PieceId);
    case EGHBuildAction::StrikeJoint: return Build.StrikeJoint(PieceId);
    case EGHBuildAction::Blast: return Build.Blast(PieceId);
    case EGHBuildAction::Dismantle:
    case EGHBuildAction::Clear:
    case EGHBuildAction::Shorten:
    case EGHBuildAction::Place: return Build.Place(PieceId);
    default: return EPlacement::Invalid;
    }
}

EPlacement FGHBuildAuthority::StrikeJoint(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.JointIndex < 0 || Request.LowerId <= 0 || Request.GroupId || Request.Turns ||
        Request.Drag != FGHDragRay{}) return EPlacement::Invalid;
    const auto Result = Player.Construction().PreviewJoint(Request.Eye, Request.Aim, Request.JointIndex, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request) || Actual.LowerId != Request.LowerId ||
        Actual.Kind != Request.Kind || Actual.JointIndex != Request.JointIndex) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().BreakJoint(Actual.TargetId, Actual.LowerId, Actual.JointIndex);
    if (Status != EPlacement::Ready) return Status;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Blast(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.GroupId || Request.Turns || Request.Drag != FGHDragRay{}) return EPlacement::Invalid;
    const auto Result = Player.Construction().PreviewBlast(Request.Eye, Request.Aim, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request) || Actual.Kind != Request.Kind) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().Blast(Actual.Hit);
    if (Status != EPlacement::Ready) return Status;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Place(int32& PieceId) const
{
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    if (Request.InventoryRevision <= 0) return EPlacement::Invalid;
    FGHStockPayment Payment;
    const auto Result = Player.Construction().PreviewStock(Request,Plan,Actual,nullptr,&Payment);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.InventoryRevision != Request.InventoryRevision ||
        Actual.SupportDigest != Request.SupportDigest || Actual.TargetId != Request.TargetId ||
        Actual.GroupId != Request.GroupId || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.) ||
        (!Actual.GroupId && !SameBuildHit(Actual, Request))) return EPlacement::Stale;
    Actual.Hit = Request.Hit;
    Actual.ExpectedFloor = Request.ExpectedFloor;
    if (!Request.MatchesIntent(MoveTemp(Actual))) return EPlacement::Invalid;
    return Player.Construction().CommitPlacement(Request,Plan,MoveTemp(Payment),PieceId);
}
