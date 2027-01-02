#include "Building/GHBuildAuthority.h"
#include "Algo/BinarySearch.h"
#include "Interaction/GHSite.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHConstructionComponent.h"
#include "Building/GHWinchComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

TOptional<EPlacement> FGHBuildAuthority::Submit(const FGHActorAuthority& Builder, const FGHBuildRequest& Request, int32& PieceId)
{
    auto* Player = Builder.Player();
    if (!Player || !Player->Construction() || !Player->HasAuthority() || Player->GetNetMode() != NM_DedicatedServer) return EPlacement::Invalid;
    auto* State = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (!Scene || !Scene->IsReady() || Request.Eye.ContainsNaN() || Request.Hit.ContainsNaN() ||
        Request.ExpectedFloor.ContainsNaN() || Request.Aim.ContainsNaN() || !Request.Aim.IsNormalized())
        return EPlacement::Invalid;
    const FGHBuildAuthority Operation(*Player, *State, Request, Builder);
    const auto Result = Operation.Decide(PieceId);
    // 落盘失败会断开角色。返回失败结果，让施工请求仍能发出回执。
    if (Result == EPlacement::Ready && !Operation.Edit.Save(*State)) return EPlacement::Invalid;
    return Result;
}

EPlacement FGHBuildAuthority::Decide(int32& PieceId) const
{
    const bool bBlueprint = Request.Action == EGHBuildAction::Blueprint;
    if (!Request.Grip.Valid() || (Request.Grip != FGHGrip{} && Request.Action != EGHBuildAction::Place && !bBlueprint))
        return EPlacement::Invalid;
    // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
    if (Request.Action != EGHBuildAction::Release)
    {
        const auto Access = CheckBuildAccess(Player, Request.Action);
        if (Access != EPlacement::Ready) return Access;
        if (!Player.Actions().Allows(EGHMotion::Tool)) return EPlacement::ActionLocked;
    }
    // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
    if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
        return UseWinch(PieceId);
    // 旧火可能先烧断支撑。沿用下面的版本检查，拒绝基于旧结构的修复或施工。
    State.Planet().Structures().AdvanceBurns();
    if (!Edit.Author.Player()) return EPlacement::Stale;
    if (Request.PlacementRevision != PlacementVersion(*Player.GetWorld())) return EPlacement::Stale;
    if (State.Planet().Structures().Revision() == MAX_int32) return EPlacement::Invalid;
    // 先检查射线和作用半径。各工具仍要复核真实命中，组合和跨距在提交前再检查全部构件。
    const double Radius = Request.Action == EGHBuildAction::Blast ? State.Planet().Structures().BlastRadius() :
        Request.Action == EGHBuildAction::Block ? GH::Debug::Read(Player.GetWorld(), EGHParam::ShellRadiusCm) : 0.;
    const FBox Bounds = (FBox(ForceInit) + Request.Eye + Request.Hit).ExpandBy(Radius + 2.);
    if (!State.Planet().IsCurrentSite(Request.TerrainRevision, Request.Revision, Bounds)) return EPlacement::Stale;
    if (bBlueprint)
    {
        auto* Blueprints = Player.GetController()->FindComponentByClass<UGHBlueprintComponent>();
        return Blueprints ? Place(PieceId, Blueprints) : EPlacement::Invalid;
    }

    switch (Request.Action)
    {
    case EGHBuildAction::Winch: return UseWinch(PieceId);
    case EGHBuildAction::Block: return EditBlock(PieceId);
    case EGHBuildAction::StrikeJoint: return StrikeJoint(PieceId);
    case EGHBuildAction::Blast: return Blast(PieceId);
    case EGHBuildAction::Dismantle:
    case EGHBuildAction::Clear:
    case EGHBuildAction::Shorten:
    case EGHBuildAction::Place: return Place(PieceId);
    default: return EPlacement::Invalid;
    }
}

EPlacement FGHBuildAuthority::EditBlock(int32& PieceId) const
{
    using namespace GH::Building::Block;
    const auto Tool = ETool(Request.BlockTool);
    if (Request.GroupId || Request.Turns || Request.Kind != uint8(EPart::Module)) return EPlacement::Invalid;
    auto& Build = *Player.Construction();
    const auto* World = Player.GetWorld();
    const double Now = World->GetTimeSeconds();
    if (IsShot(Tool) && Player.HeldItem() != EGHHeldItem::BlockGun) return EPlacement::Invalid;
    if (IsShot(Tool) && Now < Build.NextBlockShot) return EPlacement::Cooldown;

    FPiece Repaired;
    FGHStockPayment Payment;
    FGHBuildRequest Actual;
    int32 TargetIndex = INDEX_NONE;
    const auto Result = Build.PreviewBlock(Request.Eye, Request.Aim, Tool, Repaired, Actual, &Payment, &TargetIndex);
    if (Result != EPlacement::Ready) return Result;
    // 几何、冲量和飞屑共用专服命中点。请求点只用于意图校验。
    const FVector ImpactPoint = Actual.Hit;
    const auto Intent = Request.CheckIntent(MoveTemp(Actual));
    if (Intent != EPlacement::Ready) return Intent;
    auto& Structures = State.Planet().Structures();
    if (Tool == ETool::Repair)
    {
        auto* Bag = UGHInventoryComponent::ForPlayer(Player);
        const auto Pay = [&] { return IsValid(Bag) && Bag->CommitConstruction(MoveTemp(Payment), Edit); };
        const auto Status = Structures.CommitConstruction({.Updated = MakeArrayView(&Repaired, 1)}, Pay);
        if (Status != EPlacement::Ready) return Status;
    }
    else
    {
        const bool bShell = Tool == ETool::Shell;
        const double Radius = bShell ? GH::Debug::Read(World, EGHParam::ShellRadiusCm) : 0.;
        const int32 Power = int32(GH::Debug::Read(World, bShell ? EGHParam::ShellDamage : EGHParam::ShotDamage));
        const auto Status = Structures.HitModules(TargetIndex, ImpactPoint, Power, Radius, Edit);
        if (Status != EPlacement::Ready) return Status;
        // 结构提交后的通知也可能换人，不能覆盖新操作者的冷却。
        if (Edit.Author.Player()) Build.NextBlockShot = Now + GH::Debug::Read(World, bShell ? EGHParam::ShellInterval : EGHParam::ShotInterval);
    }
    PieceId = Request.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::UseWinch(int32& PieceId) const
{
    if (!Player.WinchTool()) return EPlacement::Invalid;
    auto& Tool = *Player.WinchTool();
    const auto& Winch = Tool.State();
    if (Request.WinchSerial != Winch.Serial) return EPlacement::Stale;
    if (Request.Action == EGHBuildAction::Release)
    {
        if (!Winch.A.Id) return EPlacement::Invalid;
        Tool.Release(TEXT("manual"));
        return EPlacement::Ready;
    }
    if (Winch.Serial >= MAX_int32 - 1) return EPlacement::Invalid;
    if (Request.Action == EGHBuildAction::Reel)
    {
        if (!Winch.B.Id) return EPlacement::Invalid;
        Tool.ToggleReel();
        return EPlacement::Ready;
    }
    FGHBuildRequest Actual;
    FGHWinchPoint Point;
    double Length = 0.;
    const auto Status = Tool.Preview(Request.Eye, Request.Aim, Actual, &Point, &Length);
    if (Status != EPlacement::Ready) return Status;
    if (!Edit() || Actual.WinchSerial != Request.WinchSerial ||
        Actual.GroupId != Request.GroupId || Actual.Kind != Request.Kind ||
        !Request.SameHit(Actual, Actual.GroupId ? 15. : 1.)) return EPlacement::Stale;
    Tool.Attach(State, Point, Length);
    PieceId = Point.Id;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::StrikeJoint(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.JointIndex < 0 || Request.LowerId <= 0 || Request.GroupId || Request.Turns ||
        Request.Drag != FGHDragRay{}) return EPlacement::Invalid;
    const auto Result = Player.Construction()->PreviewJoint(Request.Eye, Request.Aim, Request.JointIndex, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!Request.SameHit(Actual) || Actual.LowerId != Request.LowerId ||
        Actual.Kind != Request.Kind || Actual.JointIndex != Request.JointIndex) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().BreakJoint(Actual.TargetId, Actual.LowerId, Actual.JointIndex, Edit);
    if (Status != EPlacement::Ready) return Status;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Blast(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.GroupId || Request.Turns || Request.Drag != FGHDragRay{}) return EPlacement::Invalid;
    const auto Result = Player.Construction()->PreviewBlast(Request.Eye, Request.Aim, Plan, Actual);
    if (Result != EPlacement::Ready) return Result;
    if (!Request.SameHit(Actual) || Actual.Kind != Request.Kind) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().Blast(Actual.Hit, Edit);
    if (Status != EPlacement::Ready) return Status;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Place(int32& PieceId, const UGHBlueprintComponent* Blueprint) const
{
    auto* Bag = UGHInventoryComponent::ForPlayer(Player);
    if (Request.InventoryRevision <= 0) return EPlacement::Invalid;
    if (Blueprint && (!Bag || Blueprint->Size || Request.BlueprintId != Blueprint->Key ||
        Bag->GetSnapshot().Revision != Request.InventoryRevision)) return EPlacement::Stale;
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    FGHStockPayment Payment;
    const auto Result = Blueprint ?
        Blueprint->Preview(Request.Eye, Request.Aim, Request.Turns, Request.bMirror, Plan, Actual, Request.Drag,
            Request.Grip, Request.Twist, Request.Pattern, Request.Layers, Request.SnapTargets.X, &Payment) :
        Player.Construction()->PreviewStock(Request, Plan, Actual, nullptr, &Payment);
    if (Result != EPlacement::Ready) return Result;
    if (!Blueprint && (Actual.SupportDigest != Request.SupportDigest || Actual.GroupId != Request.GroupId))
        return EPlacement::Stale;
    const auto Intent = Request.CheckIntent(MoveTemp(Actual));
    if (Intent != EPlacement::Ready) return Intent;
    // 改建预演已核对返料空间。普通组合按实际接受的整批结算。
    if (Blueprint && Blueprint->Refit.Ids.IsEmpty() && Plan.Cost.HasCharge())
    {
        if (!IsValid(Bag)) return EPlacement::Stale;
        const auto CostStatus = Construction::PaymentStatus(Bag->PrepareConstruction(Plan.Cost, &Payment));
        if (CostStatus != EPlacement::Ready) return CostStatus;
    }
    return CommitPlacement(Plan, MoveTemp(Payment), PieceId);
}

EPlacement FGHBuildAuthority::CommitPlacement(FConstructionPlan& Plan, FGHStockPayment&& Payment, int32& PieceId) const
{
    auto* Controller = Player.GetController();
    if (!Edit.Author.Player() || Player.GetWorld()->GetGameState<AGHGalaxyGameState>() != &State)
        return EPlacement::Stale;
    // 用实际占位申请缺失块，远景相机和客户端自报坐标不能扩大订阅范围。
    const auto& Pieces = State.Planet().Structures().Pieces();
    FBox Area(ForceInit);
    for (const auto& Part : Plan.Added) Area += Part.WorldBounds();
    for (const auto& Part : Plan.Updated) Area += Part.WorldBounds();
    for (const auto& Part : Plan.Kept) Area += Part.WorldBounds();
    for (const auto& Part : Plan.Skipped) Area += Part.WorldBounds();
    for (const int32 I : Plan.Retired)
    {
        if (!Pieces.IsValidIndex(I)) return EPlacement::Stale;
        Area += Pieces[I].WorldBounds();
    }
    if (Area.IsValid && !GH::Interaction::RequireTarget(Controller, Area.ExpandBy(2.))) return EPlacement::Pending;
    if (!Request.Drag.Aim.IsZero())
    {
        Area += Request.Eye;
        Area += Request.Drag.Eye;
    }
    if (Area.IsValid) Area = Area.ExpandBy(2.);
    if (!State.Planet().IsCurrentSite(Request.TerrainRevision, Request.Revision, Area)) return EPlacement::Stale;
    auto* Bag = UGHInventoryComponent::ForPlayer(Player);
    if (!Bag || Bag->GetSnapshot().Revision != Request.InventoryRevision) return EPlacement::Stale;
    const auto Pay = [&]()
    {
        return Plan.Cost.HasCharge() ? IsValid(Bag) && Bag->CommitConstruction(MoveTemp(Payment), Edit)
                                     : Edit();
    };
    if (Request.IsRemoval())
    {
        const int32 Slot = Algo::BinarySearchBy(Pieces,Request.TargetId,&FPiece::Id);
        if (Slot == INDEX_NONE) return EPlacement::Stale;
        const auto Status = State.Planet().Structures().Dismantle(Pieces[Slot], Pay);
        if (Status != EPlacement::Ready) return Status;
        PieceId = Request.TargetId;
        return EPlacement::Ready;
    }
    if (Request.Action == EGHBuildAction::Place && (Plan.Added.IsEmpty() || !Plan.Cost.HasCharge()))
        return EPlacement::Invalid;
    const bool bTrim = Request.Action == EGHBuildAction::Shorten;
    if (bTrim && (Plan.Updated.Num() != 1 || Plan.Updated[0].Id != Request.TargetId)) return EPlacement::Invalid;
    const int32 First = bTrim || Plan.Added.IsEmpty() ? Request.TargetId : Plan.Added[0].Id;
    const int32 Index = State.Planet().Structures().Pieces().Num();
    const int32 Added = Plan.Added.Num();
    const auto Status = State.Planet().Structures().CommitConstruction(
        {MoveTemp(Plan.Added), Plan.Updated, Plan.Kept, Plan.Retired, bTrim ? First : 0}, Pay);
    if (Status != EPlacement::Ready) return Status;
    PieceId = First;
    if (Request.Action == EGHBuildAction::Place && Request.Pattern == EGHBuildPattern::One)
    {
        const auto& Part = State.Planet().Structures().Pieces()[Index];
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building committed id=%d floor=%d kind=%d rev=%d collision=%d"),
            PieceId, Part.FloorId, int32(Part.Kind), State.Planet().Structures().Revision(), Part.Body.IsValid());
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven construction pattern=%d added=%d kept=%d retired=%d rev=%d"),
            int32(Request.Pattern), Added, Plan.Kept.Num(), Plan.Retired.Num(), State.Planet().Structures().Revision());
    }
    return EPlacement::Ready;
}
