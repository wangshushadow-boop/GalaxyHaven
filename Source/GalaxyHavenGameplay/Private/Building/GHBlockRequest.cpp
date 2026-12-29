#include "Planet/GHPlanetCharacter.h"
#include "Building/GHBuildPreview.h"
#include "Interaction/GHSiteRay.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHModuleDamage.h"
#include "Building/GHPartShape.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHHomeScene.h"

namespace GH::Building
{
    struct FBlockPlan
    {
        int32 TargetIndex = INDEX_NONE;
        FPiece Repaired;
        FGHStockPayment Payment;
    };
}

GH::Building::EPlacement UGHConstructionComponent::PreviewBlock(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request) const
{
    return PlanBlocks(Eye,Aim,Tool,Preview,Request,nullptr);
}

GH::Building::EPlacement UGHConstructionComponent::PlanBlocks(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request, GH::Building::FBlockPlan* Out) const
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    Preview = {};
    Request = {};
    const auto& Pawn = Character();
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().Structures().IsReady() || !Pawn.GetController()) return EPlacement::Stale;
    if ((Tool != ETool::Repair && !IsShot(Tool)) || Eye.ContainsNaN() ||
        Aim.ContainsNaN() || !Aim.IsNormalized()) return EPlacement::Invalid;
    FHitResult Hit;
    const auto Shot = [&]()
    {
        const GH::Interaction::FSiteArea Area{Pawn.GetActorLocation(), 1200.};
        GH::Interaction::FSiteRay Probe(Pawn, Eye, Aim, Hit);
        if (FVector::DistSquared(Eye, Area.Center) > FMath::Square(Area.RadiusCm + 100.) || !Probe.Cast(3000.))
            return EPlacement::Miss;
        const auto Result = PlacementFromTrace(Probe.Check(Area));
        return Result == EPlacement::Ready ? PlacementFromTrace(Probe.CheckBody()) : Result;
    };
    const auto Ray = Tool == ETool::Repair ? TracePlacement(Eye, Aim, Hit) : Shot();
    if (Ray != EPlacement::Ready && (Pawn.HasAuthority() || Tool != ETool::Repair ||
        Ray != EPlacement::TooFar || !Hit.bBlockingHit)) return Ray;
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (Hit.bStartPenetrating || !Box || !State->Planet().Structures().Pieces().IsValidIndex(Box->PieceIndex))
        return EPlacement::Miss;
    const auto& P = State->Planet().Structures().Pieces()[Box->PieceIndex];
    if (!P.Fixed() || !P.Owns(Box) || P.Kind!=EPart::Module) return EPlacement::Stale;
    if (Ray == EPlacement::Ready)
    {
        auto* Scene = State->Planet().Scene();
        if (!Module::EnsurePart(Scene,P)) return EPlacement::Pending;
        if (Tool == ETool::Shell && !Scene->EnsureArea(FBox::BuildAABB(Hit.ImpactPoint,
            FVector(GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm))), Module::ContactToleranceCm))
            return EPlacement::Pending;
    }
    if (!Out || Tool != ETool::Repair) Preview = P;
    Request.Action = EGHBuildAction::Block;
    Request.Kind = uint8(EPart::Module);
    Request.BlockTool = uint8(Tool);
    Request.TargetId = P.Id;
    Request.Hit = Hit.ImpactPoint;
    Request.Eye = Eye;
    Request.Aim = Aim;
    CapturePlacementVersions(Request,*State,*GetWorld());
    if (Out) Out->TargetIndex = Box->PieceIndex;
    if (Ray != EPlacement::Ready || Tool != ETool::Repair) return Ray;
    FConstructionCost Cost;
    const auto Status = PlanModuleRepair(P,Out ? &Out->Repaired : nullptr,Cost,GetWorld());
    if (Status != EPlacement::Ready) return Status;
    const auto* Bag = Pawn.GetController()->FindComponentByClass<UGHInventoryComponent>();
    if (!Bag) return EPlacement::Stale;
    Request.InventoryRevision = Bag->GetSnapshot().Revision;
    return Construction::PaymentStatus(Bag->PrepareConstruction(Cost,Out ? &Out->Payment : nullptr));
}

GH::Building::EPlacement UGHConstructionComponent::DecideBlock(const FGHBuildRequest& Request, int32& PieceId)
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    const auto Tool = ETool(Request.BlockTool);
    const auto& Pawn = Character();
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const double Now = GetWorld()->GetTimeSeconds();
    if (!Pawn.HasAuthority() || !State || Request.GroupId || Request.Turns ||
        Request.Kind != uint8(EPart::Module)) return EPlacement::Invalid;
    if (IsShot(Tool) && Pawn.HeldItem() != EGHHeldItem::BlockGun) return EPlacement::Invalid;
    if (IsShot(Tool) && Now < NextBlockShot) return EPlacement::Cooldown;

    FPiece Preview;
    FGHBuildRequest Actual;
    FBlockPlan Plan;
    const auto Result = PlanBlocks(Request.Eye,Request.Aim,Tool,Preview,Actual,&Plan);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.TargetId != Request.TargetId || !Actual.Hit.Equals(Request.Hit,1.) ||
        Actual.InventoryRevision != Request.InventoryRevision) return EPlacement::Stale;

    // 几何、冲量和飞屑共用专服命中点。请求点只用于意图校验。
    const FVector ImpactPoint = Actual.Hit;
    Actual.Hit = Request.Hit;
    if (!Request.MatchesIntent(MoveTemp(Actual))) return EPlacement::Invalid;
    if (Tool == ETool::Repair)
    {
        auto* Bag = Pawn.GetController()->FindComponentByClass<UGHInventoryComponent>();
        const auto Pay = [&]()
        {
            return Bag && Bag->CommitConstruction(MoveTemp(Plan.Payment),Request.InventoryRevision);
        };
        const auto Status = State->Planet().Structures().CommitConstruction({.Updated = MakeArrayView(&Plan.Repaired, 1)}, Pay);
        if (Status != EPlacement::Ready) return Status;
    }
    else
    {
        const bool bShell = Tool == ETool::Shell;
        const double Radius = bShell ? GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm) : 0.;
        const int32 Power = int32(GH::Debug::Read(GetWorld(), bShell ? EGHParam::ShellDamage : EGHParam::ShotDamage));
        const auto Status = State->Planet().Structures().HitModules(Plan.TargetIndex,ImpactPoint,Power,Radius);
        if (Status != EPlacement::Ready) return Status;
        NextBlockShot = Now + GH::Debug::Read(GetWorld(), bShell ? EGHParam::ShellInterval : EGHParam::ShotInterval);
    }
    PieceId = Request.TargetId;
    return EPlacement::Ready;
}
