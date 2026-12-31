#include "Galaxy/GHPlayerHandoff.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Engine/World.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

static FText PrepareArrival(FGHGalaxyHost& Host, FGHPlayerSlot& Slot, AGHInventoryPlayerController& Player,
    const TOptional<FGHFlightPlan>& Plan, const UGHPlanetLanding& Landing)
{
    auto& World = *Player.GetWorld();
    const int32 Id = Player.AuthenticatedSlot();
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game) return INVTEXT("登录连接已失效，请重新登录。");
    const auto& Planet = Game->GetChart().Generation.PlanetId;
    if (Plan && (!Slot.Offline || Host.Worlds.FindRef(Planet).Get() != &World))
        return INVTEXT("航班已失效，请重新登录。");
    if (Slot.Offline)
    {
        const auto Error = Slot.CheckArrival(World, Planet, Slot.Offline->Inventory.Snapshot,
            Slot.Offline->Session.Journal);
        if (!Error.IsEmpty()) return FText::FromString(Error);
    }
    if (!Slot.RestoreHome(World, Planet))
    {
        // 世界与角色记录不一致，禁止其他人把这一现场覆盖回原档。
        Host.SetHomeIsolation(Planet, true);
        return INVTEXT("家园设施恢复失败，已取消本次交接。");
    }
    // 恢复设施可能跨过租期。航单复核已包含两端准入，无票登录只查目的地。
    FGHGalaxyHost::FFare Fare;
    if (Plan)
    {
        Fare = Host.CheckFlight(Id, Slot.Current, Planet, *Plan,
            Slot.Offline->Inventory.Snapshot, Slot.Offline->Session.Journal);
        if (!Fare.Valid()) return INVTEXT("航线或访问权已变更，未扣费。");
    }
    else if (!Host.CanEnter(Id, Planet))
        return INVTEXT("进入权限已变更，请返回主星。");
    if (!Landing.CanCommit()) return INVTEXT("星球交接已超时，请从主星重新登录。");
    if (!Slot.Offline) Slot.Offline.Emplace();
    Fare.Apply(Slot.Offline->Session.Journal);
    Slot.Arrive(Planet, *Slot.Offline);
    return {};
}

bool FGHPlayerHandoff::CommitLanding()
{
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    auto* Live = Host ? Host->Players.Find(SlotId) : nullptr;
    if (!Live || Live->Online.Get() != &PC || PC.bWriteFailed || PC.Session->IsBound() ||
        PC.Inventory->GetSnapshot().Revision ||
        !PC.GetWorld()->GetAuthGameMode<AGHInventoryGameMode>())
    {
        PC.RejectLanding(INVTEXT("登录连接已失效，请重新登录。"));
        return false;
    }
    // 包含设施弱引用在内的修改都在候选副本上进行，直到存档确认才替换归属。
    auto Next = *Live;
    if (auto Error = PrepareArrival(*Host, Next, PC, FlightPlan, *PC.Landing); !Error.IsEmpty())
    {
        if (GH::Planet::Role(*PC.GetWorld()) == EGHPlanetRole::Home) ReturnToHub();
        else PC.RejectLanding(Error);
        return false;
    }
    if (!GH::Transit::CommitArrival(*Live, Next, *PC.Inventory, *PC.Session, [this](const FGHPlayerSlot& Candidate)
    {
        return !FGHCharacterRecord::Write.IsBound() ||
            PC.Persist(Candidate, PC.Inventory->GetSnapshot(), PC.Session->State(), false);
    }))
    {
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        PC.RejectLanding(INVTEXT("无法保存登陆地点，已取消本次交接。"));
        return false;
    }
    PC.FindComponentByClass<UGHHomeComponent>()->Refresh();
    FlightPlan.Reset();
    if (FGHCharacterRecord::Write.IsBound())
        FWorldDelegates::OnWorldPostActorTick.AddUObject(&PC, &AGHInventoryPlayerController::AfterSimulation);
    return true;
}

bool FGHPlayerHandoff::Leave()
{
    if (SlotId == INDEX_NONE || !PC.GetWorld() || !PC.GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) return true;
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    auto* Slot = Host ? Host->Players.Find(SlotId) : nullptr;
    if (!Slot || Slot->Online.Get(true) != &PC) return true;
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(&PC);
    const bool bSaved = PC.SaveCharacter(true);
    SlotId = INDEX_NONE;
    PC.Landing->Stop();
    // 准备中断时原星快照仍有效，只有提交过的会话才需写回。
    if (PC.Session->IsBound())
    {
        auto& Data = Slot->Offline.Emplace();
        PC.Session->ReleasePlayer(Data.Session);
        PC.Inventory->ReleasePlayer(Data.Inventory);
    }
    Slot->Online.Reset();
    // 写入失败的内存候选不能用于下次登录。重读上次完整提交，避免重复扣货或发奖。
    if (!bSaved)
    {
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        *Slot = {};
    }
    // 最后离开的可能是尚未绑定会话的乘客，其 Current 仍指向出发星。
    if (const auto* State = PC.GetWorld()->GetGameState<AGHGalaxyGameState>())
    {
        const auto& Planet = State->GetChart().Generation.PlanetId;
        if (Host->FailedHomes.Contains(Planet)) Host->Retire(Planet);
    }
    return bSaved;
}
