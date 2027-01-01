#include "Building/GHBuildRequest.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHConstructionComponent.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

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
    if (!BuildHandle.IsBound())
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        ClientBuildResult(Epoch, Operation, 0, State ? State->Planet().Structures().Revision() : 0,
            uint8(GH::Building::EPlacement::Invalid), false, Request.Action, 0);
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Inventory = GH::Building::Baseline::Enabled() ? UGHInventoryComponent::ForPlayer(Pawn) : nullptr;
    GH::Building::Baseline::FSample Sample;
    if (Inventory) Sample.BeforeStock = GH::Building::Baseline::InventoryDigest(Inventory->GetSnapshot());
    const int32 SceneCount = State ? State->Planet().Structures().Pieces().Num() : 0;
    const double Start = FPlatformTime::Seconds();
#endif
    const auto Reply = BuildHandle.Execute(*this, Epoch, Request, Operation);
#if WITH_DEV_AUTOMATION_TESTS
    const double Duration = FPlatformTime::Seconds()-Start;
    if (Inventory) Sample.AfterStock = GH::Building::Baseline::InventoryDigest(Inventory->GetSnapshot());
    Sample.Finish(TEXT("authority"),int32(Request.Action),int32(Request.Pattern),
        State ? State->Planet().Structures().Revision() : 0,Reply ? int32(Reply->Result) : -1,SceneCount,Duration);
    if (State && FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
        UE_LOG(LogTemp, Display, TEXT("StockPerf authority rev=%d action=%d result=%d elapsed_ms=%.4f"),
            State->Planet().Structures().Revision(),int32(Request.Action),Reply ? int32(Reply->Result) : -1,1000.*Duration);
#endif
    if (Reply)
        ClientBuildResult(Epoch, Operation, Reply->PieceId, Reply->Revision, uint8(Reply->Result), Reply->bReplay,
            Reply->Action, Reply->InventoryRevision);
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
    if (!bReplay) Character().ShowToolFeedback(Status == GH::Building::EPlacement::Ready, FText::GetEmpty(), 2.5);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building reply op=%d result=%d id=%d rev=%d replay=%d action=%d"),
        Operation, Result, PieceId, Revision, bReplay, int32(Action));
}
