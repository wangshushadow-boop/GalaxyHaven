#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Engine/World.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

FText FGHGalaxyHost::TakeArrival(AGHInventoryPlayerController& Player, const TOptional<FGHFlightPlan>& Plan,
    const UGHPlanetLanding& Landing, FGHOfflinePlayer& Out)
{
    auto& World = *Player.GetWorld();
    const int32 Id = Player.AuthenticatedSlot();
    auto* Slot = Players.Find(Id);
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game || !Slot || Slot->Online.Get() != &Player) return INVTEXT("登录连接已失效，请重新登录。");
    const auto& Planet = Game->GetChart().Generation.PlanetId;
    if (Plan && (!Slot->Offline || Worlds.FindRef(Planet).Get() != &World))
        return INVTEXT("航班已失效，请重新登录。");
    if (Slot->Offline)
    {
        const auto Error = Slot->CheckArrival(World, Planet, Slot->Offline->Inventory.Snapshot,
            Slot->Offline->Session.Journal);
        if (!Error.IsEmpty()) return FText::FromString(Error);
    }
    if (!Slot->RestoreHome(World, Planet))
    {
        // 世界与角色记录不一致，禁止其他人把这一现场覆盖回原档。
        SetHomeIsolation(Planet, true);
        return INVTEXT("家园设施恢复失败，已取消本次交接。");
    }
    // 恢复设施可能跨过租期。航单复核已包含两端准入，无票登录只查目的地。
    FFare Fare;
    if (Plan)
    {
        Fare = CheckFlight(Id, Slot->Current, Planet, *Plan,
            Slot->Offline->Inventory.Snapshot, Slot->Offline->Session.Journal);
        if (!Fare.Valid()) return INVTEXT("航线或访问权已变更，未扣费。");
    }
    else if (!CanEnter(Id, Planet))
        return INVTEXT("进入权限已变更，请返回主星。");
    if (!Landing.CanCommit()) return INVTEXT("星球交接已超时，请从主星重新登录。");
    // 此前始终保留原星快照。费用和落点只进入同一份待保存数据。
    if (Slot->Offline) Out = MoveTemp(*Slot->Offline);
    Slot->Offline.Reset();
    Fare.Apply(Out.Session.Journal);
    Slot->Arrive(Planet, Out);
    return {};
}

bool AGHInventoryPlayerController::CommitLanding()
{
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    FGHOfflinePlayer Data;
    const auto Error = Host && !Session->IsBound() && GetWorld()->GetAuthGameMode<AGHInventoryGameMode>() ?
        Host->TakeArrival(*this, FlightPlan, *Landing, Data) : INVTEXT("登录服务未就绪。");
    if (!Error.IsEmpty())
    {
        if (!Session->IsBound() && GH::Planet::Role(*GetWorld()) == EGHPlanetRole::Home) ReturnToHub();
        else RejectLanding(Error);
        return false;
    }
    Inventory->RestorePlayer(MoveTemp(Data.Inventory));
    Session->RestorePlayer(MoveTemp(Data.Session));
    FindComponentByClass<UGHHomeComponent>()->Refresh();
    if (!SaveCharacter())
    {
        RejectLanding(INVTEXT("无法保存登陆地点，已取消本次交接。"));
        return false;
    }
    FlightPlan.Reset();
    if (FGHCharacterRecord::Write.IsBound())
        FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &AGHInventoryPlayerController::AfterSimulation);
    return true;
}

bool AGHInventoryPlayerController::Leave()
{
    if (PlayerSlot == INDEX_NONE || !GetWorld() || !GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) return true;
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Host->Players.Find(PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get(true) != this) return true;
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    const bool bSaved = SaveCharacter(true);
    PlayerSlot = INDEX_NONE;
    Landing->Stop();
    // 准备中断时原星快照仍有效，只有提交过的会话才需写回。
    if (Session->IsBound())
    {
        auto& Data = Slot->Offline.Emplace();
        Session->ReleasePlayer(Data.Session);
        Inventory->ReleasePlayer(Data.Inventory);
    }
    Slot->Online.Reset();
    // 写入失败的内存候选不能用于下次登录。重读上次完整提交，避免重复扣货或发奖。
    if (!bSaved)
    {
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        *Slot = {};
    }
    // 最后离开的可能是尚未绑定会话的乘客，其 Current 仍指向出发星。
    if (const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>())
    {
        const auto& Planet = State->GetChart().Generation.PlanetId;
        if (Host->FailedHomes.Contains(Planet)) Host->Retire(Planet);
    }
    return bSaved;
}
