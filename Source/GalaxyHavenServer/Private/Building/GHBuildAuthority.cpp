#include "Building/GHBuildAuthority.h"
#include "Algo/Count.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlockMaterial.h"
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
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Player.HasAuthority() || Player.GetNetMode() != NM_DedicatedServer ||
        !Controller || Controller->GetPawn() != &Player || !Scene || !Scene->IsReady() ||
        Request.Hit.ContainsNaN() || Request.ExpectedFloor.ContainsNaN() ||
        Request.Aim.ContainsNaN() || !Request.Aim.IsNormalized()) return EPlacement::Invalid;
    const bool bBlueprint = Request.Action == EGHBuildAction::Blueprint;
    if (!Request.ValidOffset()) return EPlacement::Invalid;
    // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
    if (Request.Action != EGHBuildAction::Release && !Player.Actions().Allows(EGHMotion::Tool))
        return EPlacement::Blocked;
    // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
    if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
        return Player.DecideWinch(Request, PieceId);
    if (Request.PlacementRevision != PlacementVersion(*Player.GetWorld())) return EPlacement::Stale;
    if (State->GetBuildRevision() == MAX_int32) return EPlacement::Invalid;
    if (Request.Revision != State->GetBuildRevision() || Request.TerrainRevision != State->GetTerrainRevision())
        return EPlacement::Stale;
    if (bBlueprint)
    {
        auto* Blueprints = Controller->FindComponentByClass<UGHBlueprintComponent>();
        return Blueprints ? Blueprints->Decide(Request, PieceId) : EPlacement::Invalid;
    }

    const FGHBuildAuthority Build(Player, *State, Request);
    switch (Request.Action)
    {
    case EGHBuildAction::Winch: return Player.DecideWinch(Request, PieceId);
    case EGHBuildAction::Block: return Player.DecideBlock(Request, PieceId);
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
        !Request.EndAim.IsZero()) return EPlacement::Invalid;
    const auto Result = Player.PreviewJoint(Request.Eye, Request.Aim, Request.JointIndex, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request) || Actual.LowerId != Request.LowerId ||
        Actual.Kind != Request.Kind || Actual.JointIndex != Request.JointIndex) return EPlacement::Stale;
    if (!State.BreakJoint(Actual.TargetId, Actual.LowerId, Actual.JointIndex)) return EPlacement::Stale;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Blast(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.GroupId || Request.Turns || !Request.EndAim.IsZero()) return EPlacement::Invalid;
    const auto Result = Player.PreviewBlast(Request.Eye, Request.Aim, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request) || Actual.Kind != Request.Kind) return EPlacement::Stale;
    FStructureEdit Edit;
    const auto Status = PlanBlast(State.HomePieces, Actual.Hit, State.GetBlastRadius(), Edit);
    if (Status != EPlacement::Ready) return Status;
    const int32 Changes = Edit.Changed.Num();
    if (!State.ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), {}, &Actual.Hit)) return EPlacement::Stale;
    PieceId = Actual.TargetId;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blast target=%d center=%s radius=%.1f changes=%d rev=%d"),
        PieceId, *Actual.Hit.ToString(), State.GetBlastRadius(), Changes, State.GetBuildRevision());
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Place(int32& PieceId) const
{
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    if (Request.InventoryRevision <= 0) return EPlacement::Invalid;
    const auto Result = Player.PreviewStock(Request,Plan,Actual);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.InventoryRevision != Request.InventoryRevision ||
        Actual.SupportDigest != Request.SupportDigest || Actual.TargetId != Request.TargetId ||
        Actual.GroupId != Request.GroupId || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.) ||
        (!Actual.GroupId && !SameBuildHit(Actual, Request))) return EPlacement::Stale;
    Actual.Hit = Request.Hit;
    Actual.ExpectedFloor = Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual, &Request, 0)) return EPlacement::Invalid;
    return Player.CommitPlacement(Actual,Plan,PieceId);
}
