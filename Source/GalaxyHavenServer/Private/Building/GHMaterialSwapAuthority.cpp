#include "Building/GHBuildAuthority.h"
#include "Building/GHBlueprintComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

EPlacement FGHBuildAuthority::SwapMaterial(int32& PieceId) const
{
    auto* Bag = Player.GetController()->FindComponentByClass<UGHInventoryComponent>();
    if (!Bag || Request.InventoryRevision != Bag->GetSnapshot().Revision) return EPlacement::Stale;
    FGHBuildRequest Expected;
    FPiece Preview;
    FConstructionCost Cost;
    const auto Result = Player.PreviewMaterialSwap(Request.Eye,Request.Aim,Request.Spec.Material,Preview,Expected,&Cost);
    if (Result != EPlacement::Ready) return Result;
    if (Request.TargetId != Expected.TargetId || !Request.Hit.Equals(Expected.Hit,1.)) return EPlacement::Stale;
    Expected.Hit = Request.Hit;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Request,&Expected,0)) return EPlacement::Invalid;
    const int32 Index = State.HomePieces.IndexOfByPredicate([&](const FPiece& P){ return P.Id == Preview.Id; });
    if (Index == INDEX_NONE) return EPlacement::Stale;
    auto* Library = Player.GetController()->FindComponentByClass<UGHBlueprintComponent>();
    TArray<FSiteUpdate> Updates;
    if (Library)
    {
        FConstructionPlan Change;
        Change.Added.Add(Preview);
        Change.Remounted.Add(Preview.Id,Preview.Id);
        const auto Prepared = Library->PrepareRemount(Change,Updates);
        if (Prepared != EPlacement::Ready) return Prepared;
    }
    FText Error;
    if (!Bag->ApplyMaterials(Cost.Changes, Expected.InventoryRevision, Error)) return EPlacement::Stale;
    // 只修改材质。专服碰撞无需重建，客户端按 Spec 变化刷新模型。
    State.HomePieces[Index].Spec.Material = Preview.Spec.Material;
    State.PublishPieces({Index});
    if (Library) Library->PublishRemount(Updates);
    PieceId = Preview.Id;
    return EPlacement::Ready;
}
