#include "Players/GHPlayerAuthority.h"
#include "Engine/World.h"
#include "Galaxy/GHArrival.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

static FText PrepareArrival(FGHGalaxyHost& Host, FGHPlayerSlot& Slot, const FGHPlayerHandoff& Landing)
{
    auto& World = *Landing.PC.GetWorld();
    const auto& Plan = Landing.FlightPlan;
    const int32 Id = Landing.SlotId;
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game) return INVTEXT("登录连接已失效，请重新登录。");
    const auto& Planet = Game->GetChart().Generation.PlanetId;
    if (Host.Worlds.FindRef(Planet).Get() != &World || (Plan && !Slot.Offline))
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

bool FGHPlayerAuthority::CommitLanding(AGHInventoryPlayerController& PC)
{
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    auto* Live = Host ? Host->Players.Find(PC.AuthenticatedSlot()) : nullptr;
    if (PC.GetNetMode() != NM_DedicatedServer || !Live || Live->Online.Get() != &PC || PC.bWriteFailed || PC.Session->IsBound() ||
        PC.Inventory->GetSnapshot().Revision ||
        !PC.GetWorld()->GetAuthGameMode<AGHInventoryGameMode>())
    {
        PC.RejectLanding(INVTEXT("登录连接已失效，请重新登录。"));
        return false;
    }
    // 包含设施弱引用在内的修改都在候选副本上进行，直到存档确认才替换归属。
    auto Next = *Live;
    if (auto Error = PrepareArrival(*Host, Next, PC.Handoff); !Error.IsEmpty())
    {
        if (GH::Planet::Role(*PC.GetWorld()) == EGHPlanetRole::Home) PC.Handoff.ReturnToHub();
        else PC.RejectLanding(Error);
        return false;
    }
    if (!GH::Transit::CommitArrival(*Live, Next, *PC.Inventory, *PC.Session, [&PC, Host](const FGHPlayerSlot& Candidate)
    {
        if (!FGHCharacterRecord::Write.IsBound())
            return FGHCharacterRecord::FormalSave.IsBound() && !FGHCharacterRecord::FormalSave.Execute() &&
                !FGHCharacterRecord::Read.IsBound();
        return Persist(*Host, PC, Candidate, PC.Inventory->GetSnapshot(), PC.Session->State(), false);
    }))
    {
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        PC.RejectLanding(INVTEXT("无法保存登陆地点，已取消本次交接。"));
        return false;
    }
    PC.FindComponentByClass<UGHHomeComponent>()->Refresh();
    PC.Handoff.FlightPlan.Reset();
    if (FGHCharacterRecord::Write.IsBound())
        FWorldDelegates::OnWorldPostActorTick.AddUObject(&PC, &AGHInventoryPlayerController::AfterSimulation);
    return true;
}

bool FGHPlayerAuthority::Land(AGHInventoryPlayerController& PC, AGHHomeScene& Scene)
{
    const auto* Game = PC.GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    const auto* Slot = Host ? Host->Players.Find(PC.AuthenticatedSlot()) : nullptr;
    if (PC.GetNetMode() != NM_DedicatedServer || !PC.Session->IsBound() || PC.bWriteFailed ||
        !Game || Game->Planet().Scene() != &Scene || !Slot || Slot->Online.Get() != &PC ||
        Slot->Current != Game->GetChart().Generation.PlanetId)
    {
        PC.RejectLanding(INVTEXT("登录连接已失效，请重新登录。"));
        return false;
    }
    if (!GH::Home::Allowed(PC, EGHHomeRight::Visit))
    {
        PC.Handoff.ReturnToHub();
        return false;
    }
    return Scene.Land(PC) != nullptr;
}

bool FGHPlayerAuthority::Save(AGHInventoryPlayerController& PC, const FGHInventorySnapshot& Bag,
    const FGHJournal& Journal, bool bForce)
{
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    const auto* Slot = Host ? Host->Players.Find(PC.AuthenticatedSlot()) : nullptr;
    return Slot && Persist(*Host, PC, *Slot, Bag, Journal, bForce);
}

bool FGHPlayerAuthority::Persist(FGHGalaxyHost& Host, AGHInventoryPlayerController& PC, const FGHPlayerSlot& Slot,
    const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce)
{
    if (PC.GetNetMode() != NM_DedicatedServer || Slot.Online.Get(true) != &PC || Host.FailedHomes.Contains(Slot.Current)) return false;
    const auto* Game = PC.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game) return false;
    auto& Planet = Game->Planet();
    const bool bSaveWorld = Planet.NeedsSave(bForce);
    const auto& Ammo = PC.Inventory->Ammunition();
    if (!bForce && !bSaveWorld && PC.NextClockSave > FPlatformTime::Seconds() &&
        PC.SavedAssets == FGHAssetVersion(Journal, Bag) && PC.SavedAmmo == Ammo) return true;

    auto Record = Slot.Capture(*PC.Session, Bag, Ammo, Journal);
    if (bSaveWorld)
    {
        const auto* Site = Host.Homes.Find(Slot.Current);
        TArray<uint8> Bytes;
        if (!Site || !GH::Home::Save.IsBound() ||
            !GH::Home::CaptureWorld(*PC.GetWorld(), Bytes) ||
            !GH::Home::Save.Execute(Host.Seed, PC.AuthenticatedSlot(), Record, GH::Home::FCommit{*Site, &Bytes}))
        {
            // 现场已变更但事务失败。隔离整颗星，不能由另一个玩家把未扣料的世界写回。
            Host.SetHomeIsolation(Slot.Current, true);
            return false;
        }
        Planet.MarkSaved();
    }
    else if (!FGHCharacterRecord::Write.IsBound() || !FGHCharacterRecord::Write.Execute(Host.Seed, PC.AuthenticatedSlot(), MoveTemp(Record))) return false;

    PC.MarkCharacterSaved(Bag, Journal);
    return true;
}
