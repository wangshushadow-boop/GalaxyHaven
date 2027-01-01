#include "Planet/GHTerrainAuthority.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHPartShape.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "GameFramework/Controller.h"
#include "Home/GHHome.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

using GH::Interaction::ESiteResult;

FGHTerrainReply FGHTerrainAuthority::Decide(UGHTerrainToolComponent& Tool,
    const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request)
{
    auto& Walker = Tool.Character();
    if (Walker.GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Walker)) return {};
    auto& LastCut = Tool.LastCut;
    if (!GH::Home::Allowed(Walker, Request.TargetPiece > 0 ? EGHHomeRight::Dismantle : EGHHomeRight::Build))
        return {false, INVTEXT("需要家园协作权限。")};

    const auto Active = GH::Planet::TerrainTool(Walker.HeldItem());
    if (!Walker.Actions().Allows(EGHMotion::Tool))
        return {false, INVTEXT("请先停止当前动作或下车")};
    if (!Active || uint8(*Active) != Request.Tool)
        return {false, NSLOCTEXT("GHPlanet", "WrongTool", "请先装备对应的地形工具")};
    GH::Planet::FTerrainBrush Brush(*Active, Request.RadiusSteps);
    Brush.Tune(Walker.GetWorld());
    if (Request.TuningRevision < 0 || Brush.Revision != Request.TuningRevision)
        return {false, INVTEXT("施工参数已变更，请重新瞄准")};
    if (!Brush.IsValid())
        return {false, NSLOCTEXT("GHPlanet","InvalidRadius","工具半径超出范围")};
    auto* State = Walker.GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (!Scene || !Scene->IsReady() || !State->Planet().Structures().IsReady())
        return {false, INVTEXT("施工区域正在加载，请稍后再试")};
    if (Request.Eye.ContainsNaN() || !Request.Aim.IsNormalized() || Request.ImpactPoint.ContainsNaN())
        return {false, INVTEXT("瞄准位置无效，请重新瞄准")};
    const double Now = Walker.GetWorld()->GetTimeSeconds();
    if (Now < Tool.NextEditTime) return {false, INVTEXT("地形工具冷却中，请稍后再试")};
    auto* Controller = Walker.GetController();
    const auto Applied = [&](FVector Point)
    {
        // 地基变更可能触发换控，提交后的存档仍归原操作者。
        if (State->Planet().Role() == EGHPlanetRole::Home && IsValid(Controller) &&
            !GH::Players::CommitCharacter(Controller)) return false;
        if (!Epoch.Matches(Walker)) return false;
        Tool.NextEditTime = Now + GH::Debug::Read(Walker.GetWorld(), EGHParam::TerrainInterval) / 1000.;
        Walker.Hands().StartUse(Point);
        return true;
    };
    // 由角色和当前工具限定作用区。区外修改不影响射线，区内仍须重新瞄准。
    auto& Structures = State->Planet().Structures();
    Structures.AdvanceBurns();
    if (!Epoch.Matches(Walker)) return {};
    const double Extra = Brush.Tool == GH::Planet::ETool::Tunnel ? Brush.LengthM * 100. :
        GH::Debug::Read(Walker.GetWorld(), EGHParam::TerrainClearance);
    const double Margin = Request.TargetPiece > 0 ?
        Brush.CuttingRadiusCm() + GH::Building::Module::PitchCm + GH::Building::Geometry::DrillStepCm :
        Brush.RadiusCm() + Extra;
    const FBox Area = FBox::BuildAABB(Walker.GetActorLocation(), FVector(Brush.RangeCm + Margin)) +
        Request.Eye;
    if (!GH::Interaction::CanEdit(Controller, Request.TerrainRevision, Request.BuildRevision, Request.CoverageGeneration, Area) ||
        !State->Planet().IsCurrentSite(Request.TerrainRevision, Request.BuildRevision, Area) ||
        Structures.Revision() == MAX_int32)
        return {false, INVTEXT("施工现场已改变，请重新瞄准")};
    if (Request.TreeId != INDEX_NONE || Request.TargetPiece || Request.MovingTarget.IsValid())
    {
        FHitResult Hit;
        FText Feedback;
        // 先复核真实射线与命中偏差。由 DrillObject 核对对象和设施保护，保留具体拒绝原因。
        auto* MovingTarget = Request.MovingTarget.Get();
        const auto* Stroke = Request.DrillStroke && Request.DrillStroke == LastCut.Id &&
            Request.TargetPiece == LastCut.TargetId && !Request.MovingTarget.IsStale() &&
            Request.MovingTarget == LastCut.Moving && Request.TreeId == INDEX_NONE ? &LastCut : nullptr;
        const auto Result = Tool.TraceBrush(Brush, Request.Eye, Request.Aim, Hit, Stroke);
        if (Result == ESiteResult::Protected) Feedback = INVTEXT("保护区禁止采集或破坏");
        if (Result == ESiteResult::Pending)
            Feedback = INVTEXT("施工区域正在加载，请稍后再试");
        const bool bApplied = Walker.HeldItem() == EGHHeldItem::Drill && Result == ESiteResult::Ready &&
            (Hit.GetComponent() || Stroke) &&
            FVector::DistSquared(Request.ImpactPoint,Hit.ImpactPoint) <= FMath::Square(MovingTarget ? 60. : 2.) &&
            Epoch.Matches(Walker) && DrillObject(Tool, Epoch, Hit, Request, Brush, Feedback);
        if (bApplied && !Applied(Hit.ImpactPoint)) return {false, INVTEXT("施工结算未保存")};
        if (!bApplied && Feedback.IsEmpty()) Feedback = INVTEXT("目标已变化，请重新瞄准");
        return {bApplied, Feedback};
    }
    const auto* Inventory = UGHInventoryComponent::ForPlayer(Walker);
    if (!Inventory || ((Brush.bPaidFill || Brush.Tool != GH::Planet::ETool::Fill) && !Inventory->GetSnapshot().bFreeTerrain &&
        (Request.InventoryRevision <= 0 || Inventory->GetSnapshot().Revision != Request.InventoryRevision)))
        return {false, NSLOCTEXT("GHPlanet", "StaleBag", "库存已变化，请重新瞄准施工")};
    FText Message;
    if (!Epoch.Matches(Walker)) return {};
    const bool bSuccess = EditTerrain(Tool, Brush, Request.Eye, Request.Aim, &Request.ImpactPoint, Message);
    if (!bSuccess && Message.IsEmpty())
        Message = NSLOCTEXT("GHPlanet", "Rejected", "施工未生效，请检查目标与周围玩家后重试");
    if (bSuccess && !Applied(Request.ImpactPoint)) return {false, INVTEXT("施工结算未保存")};
    return {bSuccess, Message};
}

bool FGHTerrainAuthority::EditTerrain(UGHTerrainToolComponent& Component, GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
    const FVector* ExpectedHit, FText& Feedback)
{
    const auto& Walker = Component.Character();
    if (Walker.GetNetMode() != NM_DedicatedServer || !Walker.HasAuthority() || !Walker.Actions().Allows(EGHMotion::Tool)) return false;
    const FGHActionEpoch Epoch(Walker);
    Brush.Tune(Walker.GetWorld());
    FHitResult Hit;
    const auto Result = Component.TraceBrush(Brush, Eye, Aim, Hit);
    if (Result != ESiteResult::Ready || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
    {
        if (Result == ESiteResult::Protected) Feedback = INVTEXT("保护区禁止地形编辑");
        if (Result == ESiteResult::Pending)
            Feedback = INVTEXT("施工区域正在加载，请稍后再试");
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected tool=%d result=%d"), int32(Brush.Tool), int32(Result));
        return false;
    }
    if (ExpectedHit || Walker.HeldItem() == EGHHeldItem::Drill) Brush.FitSurface(Hit,Aim);
    const auto Tool = Brush.Tool;
    // 服务端仍独立求交。只容许射线网络量化带来的小误差，避免斜坡上滑到别的面。
    if (ExpectedHit && (ExpectedHit->ContainsNaN() || FVector::DistSquared(*ExpectedHit, Hit.ImpactPoint) > FMath::Square(2.)))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected stale target"));
        return false;
    }
    auto* State = Walker.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().Terrain()) return false;
    auto* Bag = UGHInventoryComponent::ForPlayer(Walker);
    if (!Bag) return false;
    using namespace GH::Inventory;
    const int32 InventoryRevision = Bag->GetSnapshot().Revision;
    // 正式家园回填先用泥土，再用石材。原料不足整笔拒绝，挖回时按实际回填材料结算。
    const bool bFill = Tool == GH::Planet::ETool::Fill;
    const bool bFreeFill = bFill && !Brush.bPaidFill;
    const auto Plan = State->Planet().Terrain()->PlanBrush(Brush, State->Planet().Frame().ToLocal(Hit.ImpactPoint),
        Aim, bFill && Brush.bPaidFill ? Bag->GetSnapshot().Quantity(Soil) : MAX_int32);
    // 游戏线程内同步结算。库存拒绝时不改密度、承重、碰撞或同步队列。
    FText Error;
    auto Dirty = State->Planet().CommitBrush(Plan, [&]
    {
        if (!Epoch.Matches(Walker) || !IsValid(Bag)) return false;
        return bFreeFill || Bag->ApplyMaterials(Plan.Amounts, InventoryRevision, Error, bFill ? EGrant::Materials : EGrant::Gather);
    }, &Error);
    if (Dirty.IsEmpty())
    {
        if (!Error.IsEmpty()) Feedback = Error;
        return false;
    }
    if (bFreeFill) Feedback = NSLOCTEXT("GHPlanet","FreeFill","已填充 · 不消耗材料");
    else
    {
        FString Summary;
        for (int32 I = 0; I < ResourceCount; ++I)
            if (Plan.Amounts[I]) Summary += FString::Printf(TEXT("%s %+d   "), GH::Inventory::MaterialName(I), Plan.Amounts[I]);
        Feedback = FText::FromString(Summary.TrimEnd());
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain committed player=%s tool=%d samples=%d chunks=%d total=%d radius=%.1fm"),
        *Walker.GetName(), int32(Tool), Plan.Samples.Num(), Dirty.Num(), State->Planet().Terrain()->GetChanges().Num(), Brush.RadiusM());
    return true;
}

bool FGHTerrainAuthority::DrillObject(UGHTerrainToolComponent& Tool, const FGHActionEpoch& Epoch, const FHitResult& Hit, const FGHTerrainRequest& Request,
    const GH::Planet::FTerrainBrush& Brush, FText& Feedback)
{
    using namespace GH::Building;
    auto& Walker = Tool.Character();
    auto* State = Walker.GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    const auto Current = [&] { return Epoch.Matches(Walker); };
    const int32 TargetPiece = Request.TargetPiece;
    auto* MovingTarget = Request.MovingTarget.Get();
    if (!Walker.HasAuthority() || !Scene || !Scene->IsReady() || (MovingTarget && Hit.GetActor() != MovingTarget))
        return false;
    if (Request.TreeId != INDEX_NONE)
    {
        // 一次只能伐掉射线实际命中的那棵树。木材入包失败时保留树木与地形修订。
        if (TargetPiece || MovingTarget || Scene->TreeId(Hit.GetComponent()) != Request.TreeId) return false;
        auto* Bag = UGHInventoryComponent::ForPlayer(Walker);
        if (!Bag) return false;
        GH::Inventory::FAmounts Reward{};
        Reward[GH::Inventory::Wood] = State->Planet().Terrain()->TreeWood();
        if (!State->Planet().ChopTree(Request.TreeId, [&]
            { return Current() && Bag->ApplyMaterials(Reward, Request.InventoryRevision, Feedback, GH::Inventory::EGrant::Gather); })) return false;
        Feedback = FText::Format(INVTEXT("木材 +{0}"), FText::AsNumber(Reward[GH::Inventory::Wood]));
        return true;
    }
    const FVector Point = Hit.ImpactPoint;
    if (TargetPiece == INDEX_NONE)
    {
        auto* Rock = Cast<AGHFallenRock>(MovingTarget);
        return Rock && State->Planet().ChipRock(*Rock, Point, Brush.RadiusCm(), Current);
    }
    auto& Structures = State->Planet().Structures();
    if (TargetPiece <= 0 || !GH::Planet::CanBuild(*Walker.GetWorld())) return false;
    auto Cut = Tool.LastCut;
    if (!Cut.Advance(Request.DrillStroke,Hit,Brush.CuttingRadiusCm())) return false;
    // 笔画只连接服务端已确认且仍在当前施工范围内的落点。
    if (FVector::DistSquared(Walker.GetActorLocation(),Cut.Frame().TransformPosition(Cut.Start)) >
        FMath::Square(Brush.RangeCm)) Cut.Start = Cut.End;
    EPlacement Status;
    if (MovingTarget)
    {
        auto* Group = Cast<AGHBuildingDebris>(MovingTarget);
        if (!Group) return false;
        Status = Structures.CutDebris(*Group, TargetPiece, Cut, Current);
    }
    else
    {
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Hit.GetComponent() && !Box) return false;
        Status = Structures.Drill(Box, TargetPiece, Cut, Current);
    }
    if (Status != EPlacement::Ready)
        switch (Status)
        {
        case EPlacement::MillInUse: Feedback = INVTEXT("请先完成支撑上的生产工单"); break;
        case EPlacement::NoChange: Feedback = INVTEXT("没有需要修改的方材"); break;
        case EPlacement::Stale: Feedback = INVTEXT("现场已变化，请重新瞄准"); break;
        case EPlacement::Pending: Feedback = INVTEXT("施工区域正在加载，请稍后再试"); break;
        default: Feedback = INVTEXT("目标已变化，请重新瞄准"); break;
        }
    else if (Current())
    {
        Cut.TargetId = TargetPiece;
        Tool.LastCut = Cut;
    }
    return Status == EPlacement::Ready;
}

void FGHTerrainAuthority::Handle(UGHTerrainToolComponent& Tool, const FGHActionEpoch& Epoch,
    const FGHTerrainRequest& Request, int32 Operation)
{
    auto& Walker = Tool.Character();
    if (const auto Previous = Tool.BeginEdit(Request, Operation))
        return Tool.ClientBrushResult(Epoch, *Previous);
    auto Reply = Decide(Tool, Epoch, Request);
    // 施工、结算或重生可能切换控制期，旧操作不能污染新会话的回执。
    if (!Epoch.Matches(Walker)) return;
    Reply.Operation = Operation;
    Tool.History.Record(Request, Reply);
    Tool.ClientBrushResult(Epoch, Reply);
}
