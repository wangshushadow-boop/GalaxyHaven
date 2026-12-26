#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHModuleDamage.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Building
{
    struct FBlockPlan
    {
        FConstructionCost Repair;
        TArray<int32> ModuleHits;
    };
}

bool AGHPlanetCharacter::InspectBlock(const FGHBuildRequest& Request, int32& HP, int32& Maximum)
{
    HP = Maximum = 0;
    if (HasAuthority() || !IsLocallyControlled() || Request.Action != EGHBuildAction::Block) return false;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->GetBuildRevision() != Request.Revision) return false;
    const auto* Hit = State->GetHomePieces().FindByPredicate([&](const auto& P){ return P.Id == Request.TargetId; });
    if (!Hit || !Hit->Fixed() || Hit->Kind != GH::Building::EPart::Module) return false;
    Maximum = GH::Building::Block::MaxHP(Hit->Spec.Material,GetWorld());
    HP = Maximum-Hit->ModuleDamage;
    return HP > 0;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewBlock(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request) const
{
    GH::Building::FBlockPlan Plan;
    return PlanBlocks(Eye,Aim,Tool,Preview,Request,Plan);
}

GH::Building::EPlacement AGHPlanetCharacter::PlanBlocks(FVector Eye, FVector Aim, GH::Building::Block::ETool Tool,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request, GH::Building::FBlockPlan& Out) const
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    Preview = {};
    Request = {};
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->IsBuildingReady() || !GetController()) return EPlacement::Stale;
    if ((Tool != ETool::Repair && !IsShot(Tool)) || Eye.ContainsNaN() ||
        Aim.ContainsNaN() || !Aim.IsNormalized()) return EPlacement::Invalid;
    FHitResult Hit;
    const auto Mode = Tool == ETool::Repair ? ESiteTrace::Construction : ESiteTrace::Shot;
    const auto Ray = PlacementFromTrace(TraceSite(Eye,Aim,Hit,Mode));
    if (Ray != EPlacement::Ready && (HasAuthority() || Tool != ETool::Repair ||
        Ray != EPlacement::TooFar || !Hit.bBlockingHit)) return Ray;
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (Hit.bStartPenetrating || !Box || !State->HomePieces.IsValidIndex(Box->PieceIndex))
        return EPlacement::Miss;
    const auto& P = State->HomePieces[Box->PieceIndex];
    if (!P.Fixed() || !P.Owns(Box) || P.Kind!=EPart::Module) return EPlacement::Stale;
    Preview = P;
    Request.Action = EGHBuildAction::Block;
    Request.Kind = uint8(EPart::Module);
    Request.BlockTool = uint8(Tool);
    Request.TargetId = P.Id;
    Request.Hit = Hit.ImpactPoint;
    Request.Eye = Eye;
    Request.Aim = Aim;
    CapturePlacementVersions(Request,*State,*GetWorld());
    if (Ray != EPlacement::Ready) return Ray;
    Out.ModuleHits.Add(Box->PieceIndex);
    if (Tool == ETool::Repair)
    {
        FPiece Repaired;
        FConstructionCost Cost;
        const auto Status = PlanModuleRepair(P,Repaired,Cost,GetWorld());
        if (Status != EPlacement::Ready) return Status;
        const auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag) return EPlacement::Stale;
        auto Inventory = Bag->GetSnapshot();
        Request.InventoryRevision = Inventory.Revision;
        Out.Repair = Cost;
        return Inventory.PlanConstruction(Out.Repair) ? EPlacement::Ready : EPlacement::Shortage;
    }
    if (Tool == ETool::Shell)
    {
        const double Radius = GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm);
        for (int32 I = 0; I < State->HomePieces.Num(); ++I)
        {
            const auto& Candidate = State->HomePieces[I];
            if (I != Box->PieceIndex && ModuleInShell(Candidate,P,Hit.ImpactPoint,Radius))
                Out.ModuleHits.Add(I);
        }
    }
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::DecideBlock(const FGHBuildRequest& Request, int32& PieceId)
{
    using namespace GH::Building;
    using namespace GH::Building::Block;
    const auto Tool = ETool(Request.BlockTool);
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const double Now = GetWorld()->GetTimeSeconds();
    if (!HasAuthority() || !State || Request.GroupId || Request.Turns ||
        Request.Kind != uint8(EPart::Module)) return EPlacement::Invalid;
    if (IsShot(Tool) && HeldItem() != EGHHeldItem::BlockGun) return EPlacement::Invalid;
    if (IsShot(Tool) && Now < NextBlockShot) return EPlacement::Cooldown;

    FPiece Preview;
    FGHBuildRequest Actual;
    FBlockPlan Plan;
    const auto Result = PlanBlocks(Request.Eye,Request.Aim,Tool,Preview,Actual,Plan);
    if (Result != EPlacement::Ready) return Result;
    if (Actual.TargetId != Request.TargetId || !Actual.Hit.Equals(Request.Hit,1.) ||
        Actual.InventoryRevision != Request.InventoryRevision) return EPlacement::Stale;

    Actual.Hit = Request.Hit;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual,&Request,0)) return EPlacement::Invalid;
    if (!Plan.ModuleHits.IsEmpty())
    {
        auto* Scene = State->GetHomeScene();
        if (!Scene) return EPlacement::Stale;
        if (Tool == ETool::Repair)
        {
            auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
            const auto Pay = [&]()
            {
                FText Error;
                return Bag && Bag->ApplyConstruction(Plan.Repair,Actual.InventoryRevision,Error);
            };
            Preview.ModuleDamage = 0;
            TArray<FPiece> Empty;
            if (!Scene->CommitConstruction(Empty,Pay,{},{},MakeArrayView(&Preview,1))) return EPlacement::Stale;
        }
        else
        {
            const bool bShell = Tool == ETool::Shell;
            const int32 Power = int32(GH::Debug::Read(GetWorld(),bShell ? EGHParam::ShellDamage : EGHParam::ShotDamage));
            TArray<int32> Changed;
            TArray<FPiece> Hits;
            int32 Removed = 0;
            for (int32 I : Plan.ModuleHits)
            {
                const auto& Old = State->HomePieces[I];
                FPiece Hit;
                const auto Status = PlanModuleHit(Old,Power,Hit,GetWorld());
                if (Status != EPlacement::Ready) return Status;
                if (Hit.ModuleDamage == Old.ModuleDamage && !Hit.bRemoved) continue;
                Removed += int32(Hit.bRemoved);
                Changed.Add(I);
                Hits.Add(MoveTemp(Hit));
            }
            // 有被击穿的成员时须整批预演脱落。仅改耐久不触碰静态碰撞。
            if (Removed)
            {
                auto Pending = State->HomePieces;
                for (int32 I = 0; I < Changed.Num(); ++I) Pending[Changed[I]] = MoveTemp(Hits[I]);
                if (!State->ResolveSupports(Pending,MoveTemp(Changed),{},bShell ? &Actual.Hit : nullptr))
                    return EPlacement::Stale;
            }
            else if (!Changed.IsEmpty())
            {
                TArray<FPiece> Empty;
                if (!Scene->CommitConstruction(Empty,[] { return true; },{},{},Hits)) return EPlacement::Stale;
            }
            NextBlockShot = Now + GH::Debug::Read(GetWorld(),bShell ? EGHParam::ShellInterval : EGHParam::ShotInterval);
            if (bShell)
                UE_LOG(LogTemp,Display,TEXT("GalaxyHaven shell target=%d radius=%.2f damage=%d hits=%d removed=%d rev=%d"),
                    Actual.TargetId,GH::Debug::Read(GetWorld(),EGHParam::ShellRadiusCm),Power,
                    Plan.ModuleHits.Num(),Removed,State->GetBuildRevision());
        }
        PieceId = Actual.TargetId;
        return EPlacement::Ready;
    }

    return EPlacement::Invalid;
}
