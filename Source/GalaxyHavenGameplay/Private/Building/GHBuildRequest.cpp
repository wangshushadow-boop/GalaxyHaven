#include "Building/GHBuildRequest.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHConstructionComponent.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

FText GH::Building::PlacementMessage(EPlacement Result)
{
    switch (Result)
    {
    case EPlacement::Ready: return NSLOCTEXT("GHBuilding", "Built", "已建造");
    case EPlacement::NoChange: return NSLOCTEXT("GHBuilding", "NoChange", "没有需要修改的方材");
    case EPlacement::MillInUse: return NSLOCTEXT("GHBuilding", "MillInUse", "锯木厂工单尚未领取，暂时无法修改支撑");
    case EPlacement::Conflict: return NSLOCTEXT("GHBuilding", "Conflict", "现场已改变，请检查冲突构件");
    case EPlacement::Limit: return NSLOCTEXT("GHBuilding", "Limit", "组合或批量数量超过上限");
    case EPlacement::Miss: return NSLOCTEXT("GHBuilding", "Miss", "请瞄准地表或已有构件");
    case EPlacement::TooFar: return NSLOCTEXT("GHBuilding", "Range", "超出施工范围，请调整位置");
    case EPlacement::Blocked: return NSLOCTEXT("GHBuilding", "Blocked", "视线被挡住了");
    case EPlacement::NeedFloor: return NSLOCTEXT("GHBuilding", "Floor", "请选择有效接面");
    case EPlacement::NeedSupport: return NSLOCTEXT("GHBuilding", "Support", "缺少可承重的支点");
    case EPlacement::Buried: return NSLOCTEXT("GHBuilding", "Buried", "方材完全埋入地形，请调整位置");
    case EPlacement::Occupied: return NSLOCTEXT("GHBuilding", "Occupied", "位置已被玩家或物体占用");
    case EPlacement::Overload: return NSLOCTEXT("GHBuilding", "Overload", "超出承重上限，请增加支撑");
    case EPlacement::Shortage: return NSLOCTEXT("GHBuilding", "Shortage", "随身建材仓库存不足");
    case EPlacement::Undamaged: return NSLOCTEXT("GHBuilding", "Undamaged", "方材完好，无需修复");
    case EPlacement::Cooldown: return NSLOCTEXT("GHBuilding", "Cooldown", "请稍后再试射");
    case EPlacement::NeedPost: return NSLOCTEXT("GHBuilding", "NeedPost", "请瞄准固定方材的连接处");
    case EPlacement::BrokenJoint: return NSLOCTEXT("GHBuilding", "BrokenJoint", "该接头已断开，请切换接头");
    case EPlacement::Stale: return NSLOCTEXT("GHBuilding", "Stale", "现场已变化，请重新瞄准");
    case EPlacement::Pending: return NSLOCTEXT("GHBuilding", "Pending", "施工区域正在加载，请稍后再试");
    default: return NSLOCTEXT("GHBuilding", "Invalid", "无效的建造请求");
    }
}

namespace
{
    FText BuildFeedback(EGHBuildAction Action, GH::Building::EPlacement Result)
    {
        using namespace GH::Building;
        if (Result == EPlacement::NoChange && Action == EGHBuildAction::Blueprint)
            return INVTEXT("组合已完全重合，无需重复放置");
        if (Result == EPlacement::Blocked && (Action == EGHBuildAction::Place || Action == EGHBuildAction::Blueprint ||
            Action == EGHBuildAction::Shorten || Action == EGHBuildAction::Dismantle || Action == EGHBuildAction::Clear))
            return INVTEXT("当前动作无法施工，请先停止动作或下车");
        if (Result == EPlacement::Shortage && (Action == EGHBuildAction::Dismantle || Action == EGHBuildAction::Clear))
            return INVTEXT("原料背包空间不足");
        if (Result != EPlacement::Ready) return PlacementMessage(Result);
        switch (Action)
        {
        case EGHBuildAction::Blueprint: return NSLOCTEXT("GHBuilding", "BlueprintDone", "已放置组合");
        case EGHBuildAction::Block: return NSLOCTEXT("GHBuilding", "BlockDone", "编辑完成");
        case EGHBuildAction::Dismantle: return NSLOCTEXT("GHBuilding", "Removed", "已拆除");
        case EGHBuildAction::Clear: return NSLOCTEXT("GHBuilding", "Cleared", "已清理残件");
        case EGHBuildAction::StrikeJoint: return NSLOCTEXT("GHBuilding", "JointHit", "已命中接头");
        case EGHBuildAction::Shorten: return INVTEXT("已截短");
        case EGHBuildAction::Blast: return NSLOCTEXT("GHBuilding", "Blasted", "已爆破");
        case EGHBuildAction::Winch: return NSLOCTEXT("GHBuilding", "Hooked", "已固定挂点");
        case EGHBuildAction::Reel: return NSLOCTEXT("GHBuilding", "Reel", "已切换收绳状态");
        case EGHBuildAction::Release: return NSLOCTEXT("GHBuilding", "Release", "已解除绞盘");
        default: return PlacementMessage(Result);
        }
    }
}

int32 UGHConstructionComponent::SubmitWinchControl(EGHBuildAction Action)
{
    if (Action != EGHBuildAction::Reel && Action != EGHBuildAction::Release) return 0;
    FGHBuildRequest Request;
    Request.Action = Action;
    Request.Aim = FVector::ForwardVector;
    Request.WinchSerial = Character().WinchTool().State().Serial;
    return SubmitBuild(Request);
}

int32 UGHConstructionComponent::SubmitBuild(const FGHBuildRequest& Request)
{
    auto& Pawn = Character();
    if (!Pawn.CanSendInput() || History.Last == MAX_int32) return 0;
    if (Request.Action == EGHBuildAction::Block && GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool)) &&
        Pawn.HeldItem() == EGHHeldItem::BlockGun) Pawn.Hands().StartUse(Request.Hit);
#if WITH_DEV_AUTOMATION_TESTS
    if (GH::Building::Baseline::Enabled())
    {
        // 用本机时钟量到首次回执，查询和重放不重复计时。
        BuildSent.Remove(History.Last + 1 - History.Capacity);
        BuildSent.Emplace(History.Last+1,TPair<double,EGHBuildPattern>(FPlatformTime::Seconds(),Request.Pattern));
    }
#endif
    ServerBuild(FGHActionEpoch(Pawn), Request, ++History.Last);
    return History.Last;
}

void UGHConstructionComponent::ServerQueryBuild_Implementation(const FGHActionEpoch& Epoch, int32 Operation)
{
    if (GetNetMode() != NM_DedicatedServer || Operation <= 0 || !Epoch.Matches(Character())) return;
    // 查询不创建回执、不消耗操作号，也不触发施工或动作。
    if (const auto* Receipt = History.Receipts.Find(Operation))
    {
        const auto& R = Receipt->Reply;
        ClientBuildResult(Epoch, Operation,R.PieceId,R.Revision,uint8(R.Result),true,R.Action,R.InventoryRevision);
        return;
    }
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    ClientBuildResult(Epoch, Operation,0,State ? State->Planet().Structures().Revision() : 0,
        uint8(GH::Building::EPlacement::Stale),true,EGHBuildAction::Place,0);
}

void UGHConstructionComponent::ServerBuild_Implementation(const FGHActionEpoch& Epoch, const FGHBuildRequest& Request, int32 Operation)
{
    auto& Pawn = Character();
    if (GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Pawn)) return;
    // 可靠 RPC 在同一角色通道按序到达。先查回执再复核版本，窗口外的旧号也不能再次执行。
    FGHBuildReply Reply;
    Reply.Operation = Operation;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (const auto* Previous = History.Receipts.Find(Operation))
    {
        Reply = Previous->Reply;
        Reply.bReplay = true;
        // 不能拿旧回执确认另一处落点、朝向或接头。保留首笔结果供原请求重放。
        if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Previous->Request, &Request, 0))
        {
            Reply.Result = GH::Building::EPlacement::Invalid;
            Reply.PieceId = 0;
            Reply.Action = Request.Action;
        }
    }
    else if (Operation > 0 && Operation <= History.Last)
    {
        // 已处理但回执已过期。按查询落空回应，不重放动作，也不占用新的操作号。
        Reply.Result = GH::Building::EPlacement::Stale;
        Reply.Revision = State ? State->Planet().Structures().Revision() : 0;
        Reply.bReplay = true;
    }
    else if (History.Begin(Operation))
    {
        Reply.Action = Request.Action;
#if WITH_DEV_AUTOMATION_TESTS
        const auto* Inventory = GH::Building::Baseline::Enabled() ? UGHInventoryComponent::ForPlayer(Pawn) : nullptr;
        GH::Building::Baseline::FSample Sample;
        if (Inventory) Sample.BeforeStock = GH::Building::Baseline::InventoryDigest(Inventory->GetSnapshot());
        const int32 SceneCount = State ? State->Planet().Structures().Pieces().Num() : 0;
        const double Start = FPlatformTime::Seconds();
#endif
        const bool bRope = Request.Action == EGHBuildAction::Reel || Request.Action == EGHBuildAction::Release;
        if (!bRope && !GH::Interaction::CanEdit(Pawn.GetController(), Request.TerrainRevision,
            Request.Revision, Request.CoverageGeneration, Request.IsBlueprintAction() ?
            FBox(ForceInit) : FBox(Request.Hit, Request.Hit), 1.))
            Reply.Result = GH::Building::EPlacement::Stale;
        else if (BuildAuthority.IsBound())
        {
            const auto Result = BuildAuthority.Execute(Pawn, Request, Reply.PieceId);
            if (!Result || !Epoch.Matches(Pawn)) return;
            Reply.Result = *Result;
        }
#if WITH_DEV_AUTOMATION_TESTS
        const double Duration = FPlatformTime::Seconds()-Start;
        if (Inventory) Sample.AfterStock = GH::Building::Baseline::InventoryDigest(Inventory->GetSnapshot());
        Sample.Finish(TEXT("authority"),int32(Request.Action),int32(Request.Pattern),
            State ? State->Planet().Structures().Revision() : 0,int32(Reply.Result),SceneCount,Duration);
        if (State && FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
            UE_LOG(LogTemp, Display, TEXT("StockPerf authority rev=%d action=%d result=%d elapsed_ms=%.4f"),
                State->Planet().Structures().Revision(),int32(Request.Action),int32(Reply.Result),1000.*Duration);
#endif
        Reply.Revision = State ? State->Planet().Structures().Revision() : 0;
        if (Reply.Result == GH::Building::EPlacement::Ready && Reply.Action == EGHBuildAction::Block &&
            GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool))) Pawn.Hands().StartUse(Request.Hit);
        const bool bBatch = Request.IsBlueprintAction();
        if (bBatch || Request.IsRemoval() || Request.Action == EGHBuildAction::Shorten || Request.Spec.Shape != EGHShape::None ||
            Request.Action == EGHBuildAction::Block)
        {
            if (const auto* Bag = UGHInventoryComponent::ForPlayer(Pawn))
                Reply.InventoryRevision = Bag->GetSnapshot().Revision;
        }
        // 只有首次成功投放实体后播放。编辑、拒绝和重放都不产生放置动作。
        if (Reply.Result == GH::Building::EPlacement::Ready && (bBatch || Reply.Action == EGHBuildAction::Place))
            Pawn.Hands().ShowGesture(EGHWorkGesture::Place);
        History.Record(Request, Reply);
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building decision player=%s op=%d target=%d kind=%d expected=%d terrain=%d result=%d id=%d rev=%d replay=%d action=%d reason=\"%s\""),
        *GetOwner()->GetName(), Operation, Request.TargetId, Request.Kind, Request.Revision, Request.TerrainRevision,
        int32(Reply.Result), Reply.PieceId, Reply.Revision, Reply.bReplay, int32(Reply.Action),
        *BuildFeedback(Reply.Action,Reply.Result).ToString());
    ClientBuildResult(Epoch, Operation, Reply.PieceId, Reply.Revision, uint8(Reply.Result), Reply.bReplay, Reply.Action, Reply.InventoryRevision);
}

void UGHConstructionComponent::ClientBuildResult_Implementation(const FGHActionEpoch& Epoch, int32 Operation, int32 PieceId, int32 Revision,
    uint8 Result, bool bReplay, EGHBuildAction Action, int32 InventoryRevision)
{
    if (!Epoch.Matches(Character())) return;
    const auto Status = static_cast<GH::Building::EPlacement>(Result);
#if WITH_DEV_AUTOMATION_TESTS
    if (const auto* Sent = BuildSent.Find(Operation))
    {
        UE_LOG(LogTemp,Display,TEXT("StockPerf sample phase=reply action=%d pattern=%d rev=%d result=%d world=-1 elapsed_ms=%.6f"),
            int32(Action),int32(Sent->Value),Revision,int32(Result),1000.*(FPlatformTime::Seconds()-Sent->Key));
        BuildSent.Remove(Operation);
    }
#endif
    LastBuildReply = {Operation, PieceId, Revision, Status, bReplay, Action, InventoryRevision};
    const auto Feedback = BuildFeedback(Action, Status);
    if (!bReplay) Character().ShowToolFeedback(Status == GH::Building::EPlacement::Ready, Feedback, 2.5);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building reply op=%d result=%d id=%d rev=%d replay=%d action=%d reason=\"%s\""),
        Operation, Result, PieceId, Revision, bReplay, int32(Action), *Feedback.ToString());
}
