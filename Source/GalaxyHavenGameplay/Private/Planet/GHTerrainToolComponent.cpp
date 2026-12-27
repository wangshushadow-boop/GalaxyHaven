#include "Planet/GHTerrainToolComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"

namespace
{
    UGHInventoryComponent* InventoryOf(const AGHPlanetCharacter& Walker)
    {
        const auto* Controller = Walker.GetController();
        return Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    }
}

UGHTerrainToolComponent::UGHTerrainToolComponent()
{
    SetIsReplicatedByDefault(true);
}

AGHPlanetCharacter& UGHTerrainToolComponent::Character() const
{
    return *CastChecked<AGHPlanetCharacter>(GetOwner());
}

GH::Planet::EBrushResult UGHTerrainToolComponent::TraceBrush(GH::Planet::FTerrainBrush Brush,
    FVector Eye, FVector Aim, FHitResult& Hit) const
{
    using namespace GH::Planet;
    Brush.Tune(GetWorld());
    if (!Brush.IsValid()) return EBrushResult::Miss;
    const auto Result = Character().TraceSite(Eye, Aim, Hit, AGHPlanetCharacter::ESiteTrace::Terrain);
    if (Result != EBrushResult::Ready) return Result;
    if (Brush.Tool == ETool::Dig)
    {
        if (Cast<AGHFallenRock>(Hit.GetActor())) return EBrushResult::Ready;
        if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
            return Group->IsActiveGroup() ? EBrushResult::Ready : EBrushResult::Miss;
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            const auto& Parts = GetWorld()->GetGameState<AGHGalaxyGameState>()->Structures().Pieces();
            if (!Parts.IsValidIndex(Box->PieceIndex)) return EBrushResult::Miss;
            const auto& Part = Parts[Box->PieceIndex];
            return Part.Fixed() && Part.Owns(Box) && GH::Building::CheckDismantle(*GetWorld(),Part) ==
                GH::Building::EPlacement::Ready ? EBrushResult::Ready : EBrushResult::Blocked;
        }
    }
    if (!Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EBrushResult::Miss;

    // 填土时为胶囊和插值误差留出空间，防止角色被埋进新网格。
    if (Brush.Tool == ETool::Fill)
    {
        const FVector Target = Hit.ImpactPoint;
        // 检查现场所有玩家，包括发起者和正在经过施工区域的其他玩家。
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
            FCollisionShape::MakeSphere(Brush.RadiusCm() + GH::Debug::Read(GetWorld(), EGHParam::TerrainClearance)))) return EBrushResult::Overlap;
        // 填土不能覆盖已落地的岩块或建筑。
        FCollisionObjectQueryParams Objects(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, Objects,
            FCollisionShape::MakeSphere(Brush.RadiusCm()))) return EBrushResult::Overlap;
    }
    return EBrushResult::Ready;
}

void UGHTerrainToolComponent::ServerEditTerrain_Implementation(uint8 Tool, FVector_NetQuantize10 Eye,
    FVector_NetQuantizeNormal Aim, FVector_NetQuantize10 ExpectedHit, int32 InventoryRevision, uint8 RadiusSteps,
    int32 TuningRevision, int32 TargetPiece, AActor* MovingTarget, int32 BuildVersion)
{
    auto& Walker = Character();
    const auto Active = GH::Planet::TerrainTool(Walker.HeldItem());
    if (!Walker.Actions().Allows(EGHMotion::Tool))
    {
        ClientBrushResult(false, INVTEXT("请先停止当前动作或下车"));
        return;
    }
    if (!Active || uint8(*Active) != Tool)
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet", "WrongTool", "请先装备对应的地形工具"));
        return;
    }
    GH::Planet::FTerrainBrush Brush(*Active,RadiusSteps);
    Brush.Tune(GetWorld());
    if (Brush.Revision != TuningRevision)
    {
        ClientBrushResult(false, INVTEXT("施工参数已变更，请重新瞄准"));
        return;
    }
    if (!Brush.IsValid())
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet","InvalidRadius","工具半径超出范围"));
        return;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextEditTime) return;
    NextEditTime = Now + GH::Debug::Read(GetWorld(), EGHParam::TerrainInterval) / 1000.;
    if (TargetPiece || MovingTarget || BuildVersion)
    {
        FHitResult Hit;
        FText Feedback;
        // 先复核真实射线与命中偏差。由 DrillObject 核对对象、版本和设施保护，保留具体拒绝原因。
        const bool bApplied = Walker.HeldItem() == EGHHeldItem::Drill && !ExpectedHit.ContainsNaN() &&
            Walker.TraceSite(Eye,Aim,Hit,AGHPlanetCharacter::ESiteTrace::Terrain) == GH::Planet::EBrushResult::Ready &&
            FVector::DistSquared(ExpectedHit,Hit.ImpactPoint) <= FMath::Square(MovingTarget ? 60. : 2.) &&
            DrillObject(Hit,TargetPiece,MovingTarget,BuildVersion,Brush,Feedback);
        if (bApplied) Walker.Hands().StartUse(Hit.ImpactPoint);
        else if (Feedback.IsEmpty()) Feedback = INVTEXT("目标已变化，请重新瞄准");
        ClientBrushResult(bApplied,Feedback);
        return;
    }
    const auto* Inventory = InventoryOf(Walker);
    if (!Inventory || (Brush.Tool != GH::Planet::ETool::Fill && !Inventory->GetSnapshot().bFreeTerrain &&
        (InventoryRevision <= 0 || Inventory->GetSnapshot().Revision != InventoryRevision)))
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet", "StaleBag", "库存已变化，请重新瞄准施工"));
        return;
    }
    FText Message;
    const bool bSuccess = !EditTerrain(Brush, Eye, Aim, &ExpectedHit, &Message).IsEmpty();
    if (!bSuccess && Message.IsEmpty())
        Message = NSLOCTEXT("GHPlanet", "Rejected", "施工未生效，请检查目标与周围玩家后重试");
    if (bSuccess) Walker.Hands().StartUse(ExpectedHit);
    ClientBrushResult(bSuccess, Message);
}

void UGHTerrainToolComponent::ClientBrushResult_Implementation(bool bSuccess, const FText& Message)
{
    Character().ShowToolFeedback(bSuccess, Message,
        GH::Debug::Read(GetWorld(), EGHParam::TerrainFeedback) / 1000.);
}

TArray<FIntVector> UGHTerrainToolComponent::EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
    const FVector* ExpectedHit, FText* Feedback)
{
    const auto& Walker = Character();
    if (!Walker.HasAuthority() || !Walker.Actions().Allows(EGHMotion::Tool)) return {};
    Brush.Tune(GetWorld());
    FHitResult Hit;
    const auto Result = TraceBrush(Brush, Eye, Aim, Hit);
    if (Result != GH::Planet::EBrushResult::Ready || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected tool=%d result=%d"), int32(Brush.Tool), int32(Result));
        return {};
    }
    if (ExpectedHit || Walker.HeldItem() == EGHHeldItem::Drill) Brush.FitSurface(Hit,Aim);
    const auto Tool = Brush.Tool;
    // 服务端仍独立求交。只容许射线网络量化带来的小误差，避免斜坡上滑到别的面。
    if (ExpectedHit && (ExpectedHit->ContainsNaN() || FVector::DistSquared(*ExpectedHit, Hit.ImpactPoint) > FMath::Square(2.)))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected stale target"));
        return {};
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Home().Terrain()) return {};
    auto* Bag = InventoryOf(Walker);
    if (!Bag) return {};
    using namespace GH::Inventory;
    const auto& Stock = Bag->GetSnapshot();
    // 测试阶段所有服都直接回填泥土。填土不读材料余额，不改背包或库存版本。
    const bool bFreeFill = Tool == GH::Planet::ETool::Fill;
    const auto Plan = State->Home().Terrain()->PlanBrush(Brush, (Hit.ImpactPoint - GH::Planet::HomeCenter) / 100.0,
        Aim, MAX_int32);
    // 游戏线程内同步结算。库存拒绝时不改密度、承重、碰撞或同步队列。
    FText Error;
    auto Dirty = State->Home().CommitBrush(Plan, [&]
    {
        return bFreeFill || Brush.Harvest <= 0 || Bag->ApplyMaterials(Plan.Amounts, Stock.Revision, Error);
    });
    if (Dirty.IsEmpty())
    {
        if (Feedback && !Error.IsEmpty()) *Feedback = Error;
        return {};
    }
    if (Feedback && bFreeFill) *Feedback = NSLOCTEXT("GHPlanet","FreeFill","已填充 · 不消耗材料");
    else if (Feedback)
    {
        FString Summary;
        for (int32 I = 0; I < ResourceCount; ++I)
            if (Plan.Amounts[I]) Summary += FString::Printf(TEXT("%s %+d   "), GH::Inventory::MaterialName(I), Plan.Amounts[I]);
        *Feedback = FText::FromString(Summary.TrimEnd());
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain committed player=%s tool=%d samples=%d chunks=%d total=%d radius=%.1fm"),
        *Walker.GetName(), int32(Tool), Plan.Samples.Num(), Dirty.Num(), State->Home().Terrain()->GetChanges().Num(), Brush.RadiusM());
    return Dirty;
}

bool UGHTerrainToolComponent::DrillObject(const FHitResult& Hit, int32 TargetPiece, AActor* MovingTarget,
    int32 BuildVersion, const GH::Planet::FTerrainBrush& Brush, FText& Feedback)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    if (!GetOwner()->HasAuthority() || !Scene || !Scene->IsReady() || (MovingTarget && Hit.GetActor() != MovingTarget))
        return false;
    const FVector Point = Hit.ImpactPoint;
    if (TargetPiece == INDEX_NONE)
    {
        auto* Rock = Cast<AGHFallenRock>(MovingTarget);
        return Rock && State->Home().ChipRock(*Rock, Point, Brush.RadiusCm());
    }
    auto& Structures = State->Structures();
    if (TargetPiece <= 0 || Structures.Revision() != BuildVersion || BuildVersion == MAX_int32) return false;
    const double Radius = Brush.CuttingRadiusCm();
    if (MovingTarget)
    {
        auto* Group = Cast<AGHBuildingDebris>(MovingTarget);
        return Group && Structures.CutDebris(*Group, TargetPiece, Point, Radius);
    }

    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box) return false;
    const auto Status = Structures.Drill(*Box, TargetPiece, Point, Radius);
    if (Status == EPlacement::MillInUse) Feedback = INVTEXT("请先完成支撑上的生产工单");
    return Status == EPlacement::Ready;
}
