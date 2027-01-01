#include "Building/GHBuildAuthority.h"
#include "Building/GHBuildBaseline.h"
#include "Planet/GHPlanetCatalog.h"
#include "Algo/BinarySearch.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Interaction/GHSite.h"
#include "Home/GHHome.h"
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

TOptional<EPlacement> FGHBuildAuthority::Submit(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId)
{
    // 场景通知可能换控，落盘仍归原操作者。失败时会话已关闭，不发布成功回执。
    auto* Controller = Player.GetController();
    const auto* Game = Player.GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Result = Decide(Player, Request, PieceId);
    if (Result == EPlacement::Ready && Game && Game->Planet().Role() == EGHPlanetRole::Home &&
        IsValid(Controller) && !GH::Players::CommitCharacter(Controller)) return {};
    return Result;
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
    const FGHBuildAuthority Operation(Player, *State, Request);
    const bool bBlueprint = Request.Action == EGHBuildAction::Blueprint;
    if (!Request.Grip.Valid() || (Request.Grip != FGHGrip{} && Request.Action != EGHBuildAction::Place && !bBlueprint))
        return EPlacement::Invalid;
    // 始终允许松绳，其他施工动作要与战斗及骑乘互斥。
    const bool bBuild = Request.Action == EGHBuildAction::Place || bBlueprint;
    if (Request.Action != EGHBuildAction::Release && (!GH::Planet::CanBuild(*Player.GetWorld()) ||
        !GH::Home::Allowed(Player, bBuild ? EGHHomeRight::Build : EGHHomeRight::Dismantle) ||
        !Player.Actions().Allows(EGHMotion::Tool)))
        return EPlacement::Denied;
    // 收绳和解除只依赖本人当前的绞盘，避免其他玩家施工导致无法松绳。
    if (Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release)
        return Operation.UseWinch(PieceId);
    // 旧火可能先烧断支撑。沿用下面的版本检查，拒绝基于旧结构的修复或施工。
    State->Planet().Structures().AdvanceBurns();
    if (!Operation.Builder.Matches(Player)) return EPlacement::Stale;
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
        return Blueprints ? Operation.Place(PieceId, Blueprints) : EPlacement::Invalid;
    }

    switch (Request.Action)
    {
    case EGHBuildAction::Winch: return Operation.UseWinch(PieceId);
    case EGHBuildAction::Block: return Operation.EditBlock(PieceId);
    case EGHBuildAction::StrikeJoint: return Operation.StrikeJoint(PieceId);
    case EGHBuildAction::Blast: return Operation.Blast(PieceId);
    case EGHBuildAction::Dismantle:
    case EGHBuildAction::Clear:
    case EGHBuildAction::Shorten:
    case EGHBuildAction::Place: return Operation.Place(PieceId);
    default: return EPlacement::Invalid;
    }
}

EPlacement FGHBuildAuthority::EditBlock(int32& PieceId) const
{
    using namespace GH::Building::Block;
    const auto Tool = ETool(Request.BlockTool);
    if (Request.GroupId || Request.Turns || Request.Kind != uint8(EPart::Module)) return EPlacement::Invalid;
    auto& Build = Player.Construction();
    const auto* World = Player.GetWorld();
    const double Now = World->GetTimeSeconds();
    if (IsShot(Tool) && Player.HeldItem() != EGHHeldItem::BlockGun) return EPlacement::Invalid;
    if (IsShot(Tool) && Now < Build.NextBlockShot) return EPlacement::Cooldown;

    FPiece Repaired;
    FGHStockPayment Payment;
    FGHBuildRequest Actual;
    int32 TargetIndex = INDEX_NONE;
    const auto Result = Build.PreviewBlock(Request.Eye, Request.Aim, Tool, Repaired, Actual, &Payment, &TargetIndex, true);
    if (Result != EPlacement::Ready) return Result;
    // 几何、冲量和飞屑共用专服命中点。请求点只用于意图校验。
    const FVector ImpactPoint = Actual.Hit;
    const auto Intent = Request.CheckIntent(MoveTemp(Actual));
    if (Intent != EPlacement::Ready) return Intent;
    auto& Structures = State.Planet().Structures();
    if (Tool == ETool::Repair)
    {
        auto* Bag = UGHInventoryComponent::ForPlayer(Player);
        const auto Pay = [&] { return IsValid(Bag) && Bag->CommitConstruction(MoveTemp(Payment), Builder); };
        const auto Status = Structures.CommitConstruction({.Updated = MakeArrayView(&Repaired, 1)}, Pay);
        if (Status != EPlacement::Ready) return Status;
    }
    else
    {
        const bool bShell = Tool == ETool::Shell;
        const double Radius = bShell ? GH::Debug::Read(World, EGHParam::ShellRadiusCm) : 0.;
        const int32 Power = int32(GH::Debug::Read(World, bShell ? EGHParam::ShellDamage : EGHParam::ShotDamage));
        const auto Current = [this] { return Builder.Matches(Player); };
        const auto Status = Structures.HitModules(TargetIndex, ImpactPoint, Power, Radius, Current);
        if (Status != EPlacement::Ready) return Status;
        // 结构提交后的通知也可能换人，不能覆盖新操作者的冷却。
        if (Current()) Build.NextBlockShot = Now + GH::Debug::Read(World, bShell ? EGHParam::ShellInterval : EGHParam::ShotInterval);
    }
    PieceId = Request.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::UseWinch(int32& PieceId) const
{
    auto& Tool = Player.WinchTool();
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
    const auto Status = Tool.Preview(Request.Eye, Request.Aim, Actual, &Point, &Length, true);
    if (Status != EPlacement::Ready) return Status;
    if (!Builder.Matches(Player) || Actual.WinchSerial != Request.WinchSerial ||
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
    const auto Result = Player.Construction().PreviewJoint(Request.Eye, Request.Aim, Request.JointIndex, Plan, Actual,
        nullptr, nullptr, true);
    if (Result != EPlacement::Ready) return Result;
    if (!Request.SameHit(Actual) || Actual.LowerId != Request.LowerId ||
        Actual.Kind != Request.Kind || Actual.JointIndex != Request.JointIndex) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().BreakJoint(Actual.TargetId, Actual.LowerId, Actual.JointIndex,
        [this] { return Builder.Matches(Player); });
    if (Status != EPlacement::Ready) return Status;
    PieceId = Actual.TargetId;
    return EPlacement::Ready;
}

EPlacement FGHBuildAuthority::Blast(int32& PieceId) const
{
    FPiece Plan;
    FGHBuildRequest Actual;
    if (Request.GroupId || Request.Turns || Request.Drag != FGHDragRay{}) return EPlacement::Invalid;
    const auto Result = Player.Construction().PreviewBlast(Request.Eye, Request.Aim, Plan, Actual, nullptr, true);
    if (Result != EPlacement::Ready) return Result;
    if (!Request.SameHit(Actual) || Actual.Kind != Request.Kind) return EPlacement::Stale;
    const auto Status = State.Planet().Structures().Blast(Actual.Hit, [this] { return Builder.Matches(Player); });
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
            Request.Grip, Request.Twist, Request.Pattern, Request.Layers, Request.SnapTargets.X, &Payment, nullptr, true) :
        Player.Construction().PreviewStock(Request, Plan, Actual, nullptr, &Payment, nullptr, true);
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
    if (Builder.Resolve(Controller) != &Player || Player.GetWorld()->GetGameState<AGHGalaxyGameState>() != &State)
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
        return Plan.Cost.HasCharge() ? IsValid(Bag) && Bag->CommitConstruction(MoveTemp(Payment), Builder)
                                     : Builder.Matches(Player);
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

void FGHBuildAuthority::Handle(UGHConstructionComponent& Build, const FGHActionEpoch& Epoch,
    const FGHBuildRequest& Request, int32 Operation)
{
    auto& Pawn = Build.Character();
    // 可靠 RPC 在同一角色通道按序到达。先查回执再复核版本，窗口外的旧号也不能再次执行。
    FGHBuildReply Reply;
    Reply.Operation = Operation;
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (const auto* Previous = Build.History.Receipts.Find(Operation))
    {
        Reply = Previous->Reply;
        Reply.bReplay = true;
        // 不能拿旧回执确认另一处落点、朝向或接头。保留首笔结果供原请求重放。
        if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Previous->Request, &Request, 0))
        {
            Reply.Result = EPlacement::Invalid;
            Reply.PieceId = 0;
            Reply.Action = Request.Action;
        }
    }
    else if (Operation > 0 && Operation <= Build.History.Last)
    {
        // 已处理但回执已过期。按查询落空回应，不重放动作，也不占用新的操作号。
        Reply.Result = EPlacement::Stale;
        Reply.Revision = State ? State->Planet().Structures().Revision() : 0;
        Reply.bReplay = true;
    }
    else if (Build.History.Begin(Operation))
    {
        Reply.Action = Request.Action;
#if WITH_DEV_AUTOMATION_TESTS
        const auto* Inventory = Baseline::Enabled() ? UGHInventoryComponent::ForPlayer(Pawn) : nullptr;
        Baseline::FSample Sample;
        if (Inventory) Sample.BeforeStock = Baseline::InventoryDigest(Inventory->GetSnapshot());
        const int32 SceneCount = State ? State->Planet().Structures().Pieces().Num() : 0;
        const double Start = FPlatformTime::Seconds();
#endif
        const bool bRope = Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release;
        if (!bRope && !GH::Interaction::CanEdit(Pawn.GetController(), Request.TerrainRevision,
            Request.Revision, Request.CoverageGeneration, Request.IsBlueprintAction() ?
            FBox(ForceInit) : FBox(Request.Hit, Request.Hit), 1.))
            Reply.Result = EPlacement::Stale;
        else
        {
            const auto Result = Submit(Pawn, Request, Reply.PieceId);
            if (!Result || !Epoch.Matches(Pawn)) return;
            Reply.Result = *Result;
        }
#if WITH_DEV_AUTOMATION_TESTS
        const double Duration = FPlatformTime::Seconds()-Start;
        if (Inventory) Sample.AfterStock = Baseline::InventoryDigest(Inventory->GetSnapshot());
        Sample.Finish(TEXT("authority"),int32(Request.Action),int32(Request.Pattern),
            State ? State->Planet().Structures().Revision() : 0,int32(Reply.Result),SceneCount,Duration);
        if (State && FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
            UE_LOG(LogTemp, Display, TEXT("StockPerf authority rev=%d action=%d result=%d elapsed_ms=%.4f"),
                State->Planet().Structures().Revision(),int32(Request.Action),int32(Reply.Result),1000.*Duration);
#endif
        Reply.Revision = State ? State->Planet().Structures().Revision() : 0;
        if (Reply.Result == EPlacement::Ready && Reply.Action == EGHBuildAction::Block &&
            Block::IsShot(Block::ETool(Request.BlockTool))) Pawn.Hands().StartUse(Request.Hit);
        const bool bBatch = Request.IsBlueprintAction();
        if (bBatch || Request.IsRemoval() || Request.Action == EGHBuildAction::Shorten || Request.Spec.Shape != EGHShape::None ||
            Request.Action == EGHBuildAction::Block)
        {
            if (const auto* Bag = UGHInventoryComponent::ForPlayer(Pawn))
                Reply.InventoryRevision = Bag->GetSnapshot().Revision;
        }
        // 只有首次成功投放实体后播放。编辑、拒绝和重放都不产生放置动作。
        if (Reply.Result == EPlacement::Ready && (bBatch || Reply.Action == EGHBuildAction::Place))
            Pawn.Hands().ShowGesture(EGHWorkGesture::Place);
        Build.History.Record(Request, Reply);
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building decision player=%s op=%d target=%d kind=%d expected=%d terrain=%d result=%d id=%d rev=%d replay=%d action=%d"),
        *Pawn.GetName(), Operation, Request.TargetId, Request.Kind, Request.Revision, Request.TerrainRevision,
        int32(Reply.Result), Reply.PieceId, Reply.Revision, Reply.bReplay, int32(Reply.Action));
    Build.ClientBuildResult(Epoch, Operation, Reply.PieceId, Reply.Revision, uint8(Reply.Result), Reply.bReplay, Reply.Action, Reply.InventoryRevision);
}
