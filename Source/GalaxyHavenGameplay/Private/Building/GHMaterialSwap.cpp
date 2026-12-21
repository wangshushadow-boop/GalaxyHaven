#include "Building/GHMaterialSwap.h"
#include "Building/GHBuildingLoad.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    EPlacement PlanMaterialSwap(const TArray<FPiece>& Parts, int32 TargetId, uint8 Material,
        FLoadRules Rules, FPiece& Preview, FConstructionCost& Quote)
    {
        const auto* Old = Parts.FindByPredicate([&](const FPiece& P){ return P.Id == TargetId; });
        if (!Old || !Old->Fixed()) return EPlacement::Stale;
        if (Old->Kind != EPart::Module || !Old->Drill.Valid()) return EPlacement::Invalid;
        if (Old->Spec.Material == Material) return EPlacement::NoChange;
        auto Next = *Old;
        Next.Spec.Material = Material;
        FConstructionCost Cost;
        if (!Cost.AddModule(Next.Spec) || !Cost.HasCharge()) return EPlacement::Invalid;

        // 材料不改变接点关系，但自重与承载都可能改变。按相连地基完整复核，不让换料带垮旧件。
        TSet<int32> Roots{Old->FloorId};
        Load::ExpandFloors(Roots,Parts);
        TArray<FPiece> Staged;
        for (const auto& P : Parts)
            if (P.Fixed() && Roots.Contains(P.FloorId)) Staged.Add(P.Id == TargetId ? Next : P);
        if (!DetachedGroups(Staged,Old->FloorId,{},Rules).IsEmpty()) return EPlacement::Overload;
        Preview = MoveTemp(Next);
        Quote = Cost;
        return EPlacement::Ready;
    }
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewMaterialSwap(FVector Eye, FVector Aim, uint8 Material,
    GH::Building::FPiece& Preview, FGHBuildRequest& Request, GH::Building::FConstructionCost* Quote) const
{
    using namespace GH::Building;
    // 沿用静态件命中、射程和遮挡检查，禁止将残件或空洞充作目标。
    const auto Trace = PreviewDismantle(Eye,Aim,Preview,Request);
    if (Trace != EPlacement::Ready) return Trace;
    if (Request.Action != EGHBuildAction::Dismantle || Preview.Kind != EPart::Module)
    {
        Preview = {};
        Request = {};
        return EPlacement::Invalid;
    }
    Request.Action = EGHBuildAction::MaterialSwap;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Bag = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!State || !Bag) return EPlacement::Stale;
    FConstructionCost Cost;
    const auto Result = PlanMaterialSwap(State->GetHomePieces(),Request.TargetId,Material,
        LoadRules(*GetWorld()),Preview,Cost);
    if (Result != EPlacement::Ready) return Result;
    Request.Spec = Preview.Spec;
    auto Snapshot = Bag->GetSnapshot();
    Request.InventoryRevision = Snapshot.Revision;
    if (Quote) *Quote = Cost;
    return Snapshot.PlanMaterials(Cost.Changes) ? EPlacement::Ready : EPlacement::Shortage;
}
