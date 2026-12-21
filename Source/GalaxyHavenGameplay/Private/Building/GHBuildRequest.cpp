#include "Building/GHBuildRequest.h"
#include "Building/GHBlueprintComponent.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

AGHPlanetCharacter::FBuildDecision AGHPlanetCharacter::BuildAuthority;

FText GH::Building::PlacementMessage(EPlacement Result)
{
    switch (Result)
    {
    case EPlacement::Ready: return NSLOCTEXT("GHBuilding", "Built", "已建造");
    case EPlacement::NoChange: return NSLOCTEXT("GHBuilding", "NoChange", "原址构件完整，无需重建");
    case EPlacement::NeedOpening: return NSLOCTEXT("GHBuilding", "NeedOpening", "楼梯需要同层同向的开口板");
    case EPlacement::Clearance: return NSLOCTEXT("GHBuilding", "Clearance", "楼梯出入口或头顶空间被占用");
    case EPlacement::MillInUse: return NSLOCTEXT("GHBuilding", "MillInUse", "锯木厂工单尚未领取，暂时无法拆除地基");
    case EPlacement::Conflict: return NSLOCTEXT("GHBuilding", "Conflict", "现场已改变，请检查冲突构件");
    case EPlacement::Limit: return NSLOCTEXT("GHBuilding", "Limit", "蓝图或原址记录超过上限");
    case EPlacement::Miss: return NSLOCTEXT("GHBuilding", "Miss", "请瞄准地表或已有构件");
    case EPlacement::TooFar: return NSLOCTEXT("GHBuilding", "Range", "距离过远，请靠近");
    case EPlacement::Blocked: return NSLOCTEXT("GHBuilding", "Blocked", "视线被挡住了");
    case EPlacement::NeedFloor: return NSLOCTEXT("GHBuilding", "Floor", "请先放置地基");
    case EPlacement::NeedSupport: return NSLOCTEXT("GHBuilding", "Support", "缺少可承重的支点");
    case EPlacement::Uneven: return NSLOCTEXT("GHBuilding", "Uneven", "地面高差过大或支撑不足");
    case EPlacement::Occupied: return NSLOCTEXT("GHBuilding", "Occupied", "位置已被玩家或物体占用");
    case EPlacement::Overload: return NSLOCTEXT("GHBuilding", "Overload", "结构会失稳，请增加支撑");
    case EPlacement::Shortage: return NSLOCTEXT("GHBuilding", "Shortage", "背包中的建材不足");
    case EPlacement::Undamaged: return NSLOCTEXT("GHBuilding", "Undamaged", "积木完好，无需修复");
    case EPlacement::Cooldown: return NSLOCTEXT("GHBuilding", "Cooldown", "请稍后再试射");
    case EPlacement::NeedWholeWall: return NSLOCTEXT("GHBuilding", "NeedWholeWall", "请瞄准完整木墙，先补齐缺口或移除延伸部分");
    case EPlacement::NeedPost: return NSLOCTEXT("GHBuilding", "NeedPost", "请瞄准固定的立柱、跨缝板或拼装件");
    case EPlacement::BrokenJoint: return NSLOCTEXT("GHBuilding", "BrokenJoint", "该接头已断开，请切换接头");
    case EPlacement::Stale: return NSLOCTEXT("GHBuilding", "Stale", "现场已变化，请重新瞄准");
    default: return NSLOCTEXT("GHBuilding", "Invalid", "无效的建造请求");
    }
}

namespace
{
    FText BuildFeedback(EGHBuildAction Action, GH::Building::EPlacement Result)
    {
        using namespace GH::Building;
        if (Result != EPlacement::Ready) return PlacementMessage(Result);
        switch (Action)
        {
        case EGHBuildAction::Blueprint: return NSLOCTEXT("GHBuilding", "BlueprintDone", "已按蓝图建造");
        case EGHBuildAction::Rebuild: return NSLOCTEXT("GHBuilding", "RebuildDone", "已补齐原址缺件");
        case EGHBuildAction::Block: return NSLOCTEXT("GHBuilding", "BlockDone", "积木操作完成");
        case EGHBuildAction::Dismantle: return NSLOCTEXT("GHBuilding", "Removed", "已拆除");
        case EGHBuildAction::Clear: return NSLOCTEXT("GHBuilding", "Cleared", "已清理残件");
        case EGHBuildAction::StrikeJoint: return NSLOCTEXT("GHBuilding", "JointHit", "已命中接头");
        case EGHBuildAction::MaterialSwap: return INVTEXT("材料已更换");
        case EGHBuildAction::Reinforce:
        case EGHBuildAction::DoorFrame: return NSLOCTEXT("GHBuilding", "Replaced", "墙体改建完成");
        case EGHBuildAction::Blast: return NSLOCTEXT("GHBuilding", "Blasted", "已爆破");
        case EGHBuildAction::Winch: return NSLOCTEXT("GHBuilding", "Hooked", "已固定挂点");
        case EGHBuildAction::Reel: return NSLOCTEXT("GHBuilding", "Reel", "已切换收绳状态");
        case EGHBuildAction::Release: return NSLOCTEXT("GHBuilding", "Release", "已解除绞盘");
        case EGHBuildAction::Cut: return NSLOCTEXT("GHBuilding", "CutWall", "已切割墙体");
        case EGHBuildAction::Patch: return NSLOCTEXT("GHBuilding", "PatchWall", "已修补墙体");
        case EGHBuildAction::Line:
        case EGHBuildAction::Fill: return NSLOCTEXT("GHBuilding", "FillGrid", "已铺设墙格");
        case EGHBuildAction::Erase: return NSLOCTEXT("GHBuilding", "EraseGrid", "已擦除墙格");
        default: return PlacementMessage(Result);
        }
    }
}

GH::Building::EPlacement AGHPlanetCharacter::Build(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
    GH::Building::FPiece& Plan, bool bCommit)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    const auto Result = PreviewBuild(Eye, Aim, Part, Turns, Plan, Request);
    if (!bCommit || Result != EPlacement::Ready) return Result;
    if (!HasAuthority()) return SubmitBuild(Request) ? EPlacement::Ready : EPlacement::Invalid;
    int32 Id = 0;
    return BuildAuthority.IsBound() ? BuildAuthority.Execute(*this, Request, Id) : EPlacement::Invalid;
}

int32 AGHPlanetCharacter::SubmitBuild(const FGHBuildRequest& Request)
{
    if (!IsLocallyControlled() || HasAuthority() || NextBuildOperation == MAX_int32) return 0;
    if (Request.Action == EGHBuildAction::Block && GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool)) &&
        HeldItem() == EGHHeldItem::BlockGun) Equipment->StartUse(Request.Hit);
    ServerBuild(Request, ++NextBuildOperation);
    return NextBuildOperation;
}

void AGHPlanetCharacter::ServerBuild_Implementation(const FGHBuildRequest& Request, int32 Operation)
{
    // 可靠 RPC 在同一角色通道按序到达。先查回执再复核版本，窗口外的旧号也不能再次执行。
    FGHBuildReply Reply;
    Reply.Operation = Operation;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (const auto* Previous = BuildReceipts.Find(Operation))
    {
        Reply = Previous->Reply;
        Reply.bReplay = true;
        // 不能拿旧回执确认另一个槽位、朝向或接头。保留首笔结果供原请求重放。
        if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Previous->Request, &Request, 0))
        {
            Reply.Result = GH::Building::EPlacement::Invalid;
            Reply.PieceId = 0;
            Reply.SiteId.Invalidate();
            Reply.Action = Request.Action;
        }
    }
    else if (Operation > 0 && LastProcessedBuild < MAX_int32 && Operation == LastProcessedBuild + 1)
    {
        LastProcessedBuild = Operation;
        Reply.Action = Request.Action;
        // 旧拆除请求仅供内部选取和管理工具使用，玩家不能绕开钻机整件删除。
        if (Request.IsRemoval())
            Reply.Result = GH::Building::EPlacement::Invalid;
        else if (BuildAuthority.IsBound()) Reply.Result = BuildAuthority.Execute(*this, Request, Reply.PieceId);
        Reply.Revision = State ? State->GetBuildRevision() : 0;
        if (Reply.Result == GH::Building::EPlacement::Ready && Reply.Action == EGHBuildAction::Block &&
            GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool))) Equipment->StartUse(Request.Hit);
        const bool bBatch = Request.IsBlueprintAction();
        if ((bBatch || Request.Action == EGHBuildAction::MaterialSwap || Request.Spec.Shape != EGHShape::None) && GetController())
        {
            if (const auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>())
                Reply.InventoryRevision = Bag->GetSnapshot().Revision;
            if (bBatch && Reply.Result == GH::Building::EPlacement::Ready)
                Reply.SiteId = GetController()->FindComponentByClass<UGHBlueprintComponent>()->LastSite;
        }
        // 仅在首次成功提交实体构件或新积木后播放，重放和拒绝不产生动作。
        if (Reply.Result == GH::Building::EPlacement::Ready &&
            (bBatch || Reply.Action == EGHBuildAction::Place ||
             (Reply.Action == EGHBuildAction::Block && Request.BlockTool <= uint8(GH::Building::Block::ETool::Fill))))
            Equipment->ShowGesture(EGHWorkGesture::Place);
        BuildReceipts.Add(Operation, FBuildReceipt{Reply, Request});
        BuildReceipts.Remove(Operation - 64);
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building decision player=%s op=%d target=%d kind=%d slot=%d expected=%d terrain=%d result=%d id=%d rev=%d replay=%d"),
        *GetName(), Operation, Request.TargetId, Request.Kind, Request.Slot, Request.Revision, Request.TerrainRevision,
        int32(Reply.Result), Reply.PieceId, Reply.Revision, Reply.bReplay);
    ClientBuildResult(Operation, Reply.PieceId, Reply.Revision, uint8(Reply.Result), Reply.bReplay, Reply.Action, Reply.InventoryRevision, Reply.SiteId);
}

void AGHPlanetCharacter::ClientBuildResult_Implementation(int32 Operation, int32 PieceId, int32 Revision,
    uint8 Result, bool bReplay, EGHBuildAction Action, int32 InventoryRevision, FGuid SiteId)
{
    const auto Status = static_cast<GH::Building::EPlacement>(Result);
    LastBuildReply = {Operation, PieceId, Revision, Status, bReplay, Action, InventoryRevision, SiteId};
    if (!bReplay)
    {
        bRejected = Status != GH::Building::EPlacement::Ready;
        BrushFeedback = BuildFeedback(Action, Status);
        FeedbackUntil = GetWorld()->GetTimeSeconds() + 2.5;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building reply op=%d result=%d id=%d rev=%d replay=%d"),
        Operation, Result, PieceId, Revision, bReplay);
}
