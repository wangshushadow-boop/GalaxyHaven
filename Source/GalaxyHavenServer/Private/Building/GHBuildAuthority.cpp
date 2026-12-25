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
        return Actual.TargetId == Expected.TargetId && Actual.Slot == Expected.Slot &&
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
    const bool bBlueprint = Request.IsBlueprintAction();
    const bool bSelection = Request.Action == EGHBuildAction::Place && Request.Recipe != EGHBuildRecipe::Single;
    if ((Request.Action != EGHBuildAction::Place && Request.Action != EGHBuildAction::MaterialSwap &&
        (Request.Spec != FGHPartSpec{} || Request.LinkId || Request.SupportDigest ||
        Request.LocalCm != FIntVector::ZeroValue)) ||
        (!bSelection && Request.Recipe != EGHBuildRecipe::Single) ||
        (!bSelection && Request.Action != EGHBuildAction::Blueprint && Request.EndOffset != FIntPoint::ZeroValue) ||
        (!bSelection && Request.Action != EGHBuildAction::Place && Request.PreferredLevel != GH::Building::AutoLevel) ||
        (Request.Action != EGHBuildAction::Reinforce && (Request.WallDefinitionId || (!bBlueprint && Request.WallCatalogVersion))) ||
        (!bBlueprint && (Request.PartitionDigest || Request.BlueprintId.IsValid() || Request.bMirror || Request.SiteRevision)) ||
        (Request.Action != EGHBuildAction::StrikeJoint && (Request.LowerId || Request.JointIndex)) ||
        (Request.Opening && Request.Action != EGHBuildAction::Cut) ||
        (!bBlueprint && !bSelection && Request.Action != EGHBuildAction::Place && (Request.bFreeGround || Request.LiftSteps ||
         Request.Rotation || Request.PreferredSlot != INDEX_NONE || Request.GuideId ||
         Request.ExpectedRotation || Request.HostId || Request.Level || Request.Offset != FIntPoint::ZeroValue)))
        return EPlacement::Invalid;
    // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
    if (Request.Action != EGHBuildAction::Release && !Player.Actions().Allows(EGHMotion::Tool))
        return EPlacement::Blocked;
    // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
    if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
        return Player.DecideWinch(Request, PieceId);
    // 通过上述分流后，仅受信任的拆除和清场不依赖放置参数版本。
    if (!Request.IsRemoval() && Request.PlacementRevision != PlacementVersion(*Player.GetWorld()))
        return EPlacement::Stale;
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
    case EGHBuildAction::MaterialSwap: return Build.SwapMaterial(PieceId);
    case EGHBuildAction::Reinforce:
    case EGHBuildAction::DoorFrame: return Player.DecideReplacement(Request, PieceId);
    case EGHBuildAction::StrikeJoint: return Build.StrikeJoint(PieceId);
    case EGHBuildAction::Blast: return Build.Blast(PieceId);
    case EGHBuildAction::Cut:
    case EGHBuildAction::Patch:
    case EGHBuildAction::Line:
    case EGHBuildAction::Fill:
    case EGHBuildAction::Erase: return Build.EditWall(PieceId);
    case EGHBuildAction::Dismantle:
    case EGHBuildAction::Clear: return Build.Dismantle(PieceId);
    case EGHBuildAction::Place: return Build.Place(*Scene, PieceId);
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
    if (Plan.Kind != EPart::Post)
    {
        if (!State.BreakJoint(Actual.TargetId, Actual.LowerId)) return EPlacement::Stale;
        PieceId = Actual.TargetId;
        return EPlacement::Ready;
    }

    // 只暂存命中地基的静态件。移交残件失败时不发布任何伤害或断边。
    TArray<FPiece> Pending;
    TArray<int32> LocalToWorld;
    int32 Upper = INDEX_NONE, Lower = INDEX_NONE;
    for (int32 I = 0; I < State.HomePieces.Num(); ++I)
    {
        const auto& Part = State.HomePieces[I];
        if (!Part.Fixed() || Part.FloorId != Plan.FloorId) continue;
        if (Part.Id == Actual.TargetId) Upper = Pending.Num();
        if (Part.Id == Actual.LowerId) Lower = Pending.Num();
        Pending.Add(Part);
        LocalToWorld.Add(I);
    }
    if (Upper == INDEX_NONE || Lower == INDEX_NONE) return EPlacement::Stale;
    const auto Damage = StrikePostJoint(Pending[Upper], Pending[Lower], uint8(Actual.JointIndex));
    if (Damage != EPlacement::Ready) return Damage;
    const int32 Index = LocalToWorld[Upper];
    if (!State.ResolveSupports(Pending, {Upper}, {}, nullptr, [] { return true; }, LocalToWorld))
        return EPlacement::Stale;
    const auto& Post = State.HomePieces[Index];
    PieceId = Post.Id;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven joint upper=%d lower=%d index=%d damage=%d,%d group=%d rev=%d"),
        PieceId, Actual.LowerId, Actual.JointIndex, Post.JointDamageA, Post.JointDamageB,
        Post.GroupId, State.GetBuildRevision());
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
    FWallEdit Edit;
    const auto Status = PlanBlast(State.HomePieces, Actual.Hit, State.GetBlastRadius(), Edit);
    if (Status != EPlacement::Ready) return Status;
    const int32 Changes = Edit.Changed.Num();
    if (!State.ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), {}, &Actual.Hit)) return EPlacement::Stale;
    PieceId = Actual.TargetId;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blast target=%d center=%s radius=%.1f changes=%d rev=%d"),
        PieceId, *Actual.Hit.ToString(), State.GetBlastRadius(), Changes, State.GetBuildRevision());
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::EditWall(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.GroupId || Request.Turns || Request.Kind != uint8(EPart::Wall) ||
        Request.EndAim.ContainsNaN() || !Request.EndAim.IsNormalized()) return EPlacement::Invalid;
    FWallEdit Edit;
    const auto Result = Player.PreviewWall(Request.Eye, Request.Aim, Request.EndAim, Request.Action,
        Plan, Actual, &Edit, Wall::EOpening(Request.Opening));
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request)) return EPlacement::Stale;
    if (!State.ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed))) return EPlacement::Stale;
    PieceId = Plan.OriginalId();
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven wall edited id=%d action=%d cells=%d rev=%d opening=%d"),
        PieceId, int32(Request.Action), int32(Algo::Count(Plan.Cells, uint8(1))), State.GetBuildRevision(), Request.Opening);
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Dismantle(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    const auto Result = Player.PreviewDismantle(Request.Eye, Request.Aim, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    // 运动中的残件允许命中点变化，但服务端射线必须仍命中预览时的同一组。
    if (Actual.Action != Request.Action || Actual.GroupId != Request.GroupId ||
        Actual.TargetId != Request.TargetId || Actual.Kind != Request.Kind ||
        Actual.Slot != Request.Slot || Request.Turns ||
        (!Actual.GroupId && !Actual.Hit.Equals(Request.Hit, 1.))) return EPlacement::Stale;
    if (!State.Dismantle(Plan))
    {
        const auto Reason = CheckDismantle(*Player.GetWorld(), Plan);
        return Reason == EPlacement::Ready ? EPlacement::Stale : Reason;
    }
    PieceId = Plan.Id;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven dismantle id=%d group=%d rev=%d"),
        PieceId, Request.GroupId, State.GetBuildRevision());
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Place(AGHHomeScene& Scene, int32& PieceId) const
{
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    const bool bSingle = Request.Recipe == EGHBuildRecipe::Single;
    EPlacement Result;
    if (bSingle)
    {
        auto& Part = Plan.Added.AddDefaulted_GetRef();
        Result = Player.PreviewBuild(Request.Eye, Request.Aim, EPart(Request.Kind), Request.Turns,
            Part, Actual, Request.bFreeGround, Request.LiftSteps, Request.Rotation, Request.PreferredSlot,
            Request.GuideId, nullptr, Request.PreferredLevel, Request.Spec);
        Part.GuideId = 0;
        Part.GuideAxis = INDEX_NONE;
    }
    else
        Result = Player.PlanBatch(Request.Eye, Request.Aim, Request.EndAim, Request.Recipe,
            EPart(Request.Kind), Request.Turns, Request.PreferredLevel, Plan, Actual, nullptr, Request.LiftSteps, Request.Spec);
    if (Result != EPlacement::Ready) return Result;
    if (!SameBuildHit(Actual, Request) || Actual.EndOffset != Request.EndOffset ||
        Actual.HostId != Request.HostId || Actual.LinkId != Request.LinkId || Actual.SupportDigest != Request.SupportDigest || Actual.LocalCm != Request.LocalCm ||
        Actual.Level != Request.Level || Actual.Offset != Request.Offset || Actual.InventoryRevision != Request.InventoryRevision ||
        Actual.ExpectedRotation != Request.ExpectedRotation || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor, 1.))
        return EPlacement::Stale;
    Actual.Hit = Request.Hit;
    Actual.ExpectedFloor = Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual, &Request, 0)) return EPlacement::Invalid;
    if (Plan.Added.IsEmpty()) return EPlacement::NoChange;

    if (bSingle && Plan.Added[0].Kind == EPart::Module && !Plan.Cost.AddModule(Plan.Added[0].Spec))
        return EPlacement::Invalid;
    const auto Pay = [&]()
    {
        if (!Plan.Cost.HasCharge()) return true;
        auto* Bag = Player.GetController()->FindComponentByClass<UGHInventoryComponent>();
        FText Error;
        return Bag && Bag->ApplyMaterials(Plan.Cost.Changes, Actual.InventoryRevision, Error);
    };
    const int32 First = Plan.Added[0].Id;
    const int32 Index = State.HomePieces.Num();
    auto* Library = Player.GetController()->FindComponentByClass<UGHBlueprintComponent>();
    TArray<FSiteUpdate> Updates;
    if (Library && (Plan.ReplacedDeck || !Plan.Remounted.IsEmpty()))
    {
        const auto Prepared = Library->PrepareRemount(Plan,Updates);
        if (Prepared != EPlacement::Ready) return Prepared;
    }
    if (!Scene.CommitConstruction(Plan.Added, Pay, Plan.Retired)) return EPlacement::Stale;
    if (Library) Library->PublishRemount(Updates);
    PieceId = First;
    if (bSingle)
    {
        const auto& Part = State.HomePieces[Index];
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building committed id=%d floor=%d kind=%d slot=%d rev=%d collision=%d"),
            PieceId, Part.FloorId, int32(Part.Kind), Part.Slot, State.GetBuildRevision(), Part.Body.IsValid());
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven construction mode=%d level=%d added=%d kept=%d retired=%d rev=%d"),
            int32(Request.Recipe), Request.Level, Plan.Added.Num(), Plan.Kept.Num(), Plan.Retired.Num(), State.GetBuildRevision());
    }
    return EPlacement::Ready;
}
