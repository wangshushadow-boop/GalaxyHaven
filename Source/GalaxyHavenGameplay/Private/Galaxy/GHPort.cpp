#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
#include "Economy/GHTradePlans.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Players/GHCharacterRecord.h"
#include "Quest/GHQuestCatalog.h"

bool FGHGalaxyHost::PrepareGateTarget(int32 Id, const FString& Planet)
{
    if (!GH::Quests::FreightStop(Planet) || !Homes.CanEnter(Id, Planet)) return false;
    auto* World = Open(Planet);
    if (!World) return false;
    // 空服按需安装地表，只准备常驻站点。已有场景须通过与降落相同的站点检查。
    const auto& Destination = World->GetGameState<AGHGalaxyGameState>()->Planet();
    return Destination.Error().IsEmpty() &&
        (Destination.Scene() ? AGHFieldStation::Ready(*World) : AGHFieldStation::Prepare(*World));
}

void UGHPlanetTravel::Port(EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity)
{
    if (GetNetMode() != NM_Client || IsBoarding()) return;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    const auto* Inventory = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    const auto* Homes = GetOwner()->FindComponentByClass<UGHHomeComponent>();
    if (!Game || !Session || !Inventory || !Homes) return;
    const auto& Bag = Inventory->GetSnapshot();
    const auto* Site = Homes->Find(Game->GetChart().Generation.PlanetId);
    bWaiting = true;
    ServerPort(Action, Target, Material, Quantity, Session->State().Revision, Bag.Revision, Bag.Layout.Version,
        Site ? Site->Revision : 0);
}

void UGHPlanetTravel::ServerPort_Implementation(EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, int32 Journal, int32 Bag, int32 Layout, int64 Deed)
{
    if (bLaunching) return;
    if (Action != EGHPortAction::BuildGate)
        return ResolvePort(Action, Target, Material, Quantity, Journal, Bag, Layout, Deed);

    // 建门可能新开世界。离开网络分发后再校验连接、位置和各项版本，不跨帧持有候选数据。
    bLaunching = true;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Target, Journal, Bag, Layout, Deed](float)
        {
            bLaunching = false;
            ResolvePort(EGHPortAction::BuildGate, Target, INDEX_NONE, 0, Journal, Bag, Layout, Deed);
            return false;
        }));
}

void UGHPlanetTravel::ResolvePort(EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, int32 Journal, int32 Bag, int32 Layout, int64 Deed)
{
    using namespace GH::Transit;
    using A = EGHPortAction;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC && GetWorld() ? FGHGalaxyHost::For(*GetWorld()) : nullptr;
    auto* Slot = Host ? Host->Players.Find(PC->PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get() != PC || Host->Worlds.FindRef(Slot->Current).Get() != GetWorld() ||
        GetNetMode() != NM_DedicatedServer || !AtPort(true) ||
        !GH::Home::Allowed(*PC, EGHHomeRight::Visit) || !FGHCharacterRecord::Write.IsBound())
        return ClientResult(INVTEXT("请在正式星港降落后办理。"));

    const auto& Live = PC->Session->State();
    const auto& Current = PC->Inventory->GetSnapshot();
    if (!Live.CanAdvance() || Journal != Live.Revision || Bag != Current.Revision || Layout != Current.Layout.Version)
        return ClientResult(INVTEXT("背包或余额已变化，请重试。"));

    auto Next = Live;
    auto& Ship = Next.Ship;
    int32 Price = 0;
    GH::Inventory::FAmounts Delta{};
    GH::Home::FDeed* Site = nullptr;
    GH::Home::FDeed Changed;
    switch (Action)
    {
    case A::BuyShip:
        if (Ship.bOwned || Slot->Current != Host->Entry) return ClientResult(INVTEXT("仅可在主星购买一艘飞船。"));
        Price = ShipPrice;
        Ship.bOwned = true;
        Ship.Fuel = InitialFuel;
        break;
    case A::Refuel:
        if (!Ship.bOwned || Quantity <= 0 || Quantity > Tank - Ship.Fuel) return ClientResult(INVTEXT("请检查油箱余量。"));
        Price = Quantity;
        Ship.Fuel += Quantity;
        break;
    case A::Load:
    case A::Unload:
        if (!Ship.bOwned || Material < 0 || Material >= GH::Inventory::MaterialCount() ||
            Quantity <= 0 || Quantity > (Action == A::Load ? Hold - Ship.Quantity : Ship.Quantity) ||
            (Ship.Quantity && Ship.Material != Material)) return ClientResult(INVTEXT("货舱容量不足或货物种类不符。"));
        Delta[Material] = Action == A::Load ? -Quantity : Quantity;
        Ship.Quantity -= Delta[Material];
        Ship.Material = Ship.Quantity ? Material : INDEX_NONE;
        break;
    case A::BuildGate:
    case A::RemoveGate:
        Site = Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Slot->Current; });
        if (!Site || Site->Revision != Deed || Deed >= MAX_int64 - 1 || !GH::Home::Save.IsBound() ||
            !GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Gate.IsEmpty() != (Action == A::BuildGate))
            return ClientResult(INVTEXT("请由产权人在当前家园星港管理虫洞。"));
        Changed = *Site;
        ++Changed.Revision;
        if (Action == A::BuildGate)
        {
            Price = GatePrice;
            Delta[GH::Inventory::Metal] = -GateMetal;
            Delta[GH::Inventory::Plank] = -GatePlank;
            Changed.Gate = Target;
        }
        else Changed.Gate.Reset();
        break;
    default: return ClientResult(INVTEXT("无效星港操作。"));
    }

    int64 Balance = Live.Wallet.Balance;
    if (GH::Economy::ApplyBalance(Balance, -Price) != EGHResult::Success) return ClientResult(INVTEXT("余额不足。"));
    auto Candidate = Current;
    if (Action == A::Load || Action == A::Unload || Action == A::BuildGate)
    {
        using E = GH::Inventory::EChange;
        if (Candidate.PlanMaterials(Delta) != E::Success || Live.PendingGrants().Check(Candidate) != E::Success)
            return ClientResult(INVTEXT("请检查材料、背包容量和工单预留。"));
    }
    if (Action == A::BuildGate && !Host->PrepareGateTarget(PC->PlayerSlot, Target))
        return ClientResult(INVTEXT("目标公共星港未就绪，未扣费。"));
    Next.SettleBalance(Balance, PC->Session->PlayedMs());
    if (Site)
    {
        // 先提交之前的地表改动。新产权与建造扣料在同一事务内写入，失败不发布。
        if (!PC->SaveCharacter()) return ClientResult(INVTEXT("家园保存失败。"));
        // 开星和保存期间可能跨过租约到期时刻，不能用旧产权覆盖封存。
        if (!GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Revision != Deed)
            return ClientResult(INVTEXT("家园产权已变化，未扣费。"));
        auto Record = Slot->Capture(*PC->Session, Candidate, PC->Inventory->Ammunition(), Next);
        if (!GH::Home::Save.Execute(Host->Seed, PC->PlayerSlot, Record, GH::Home::FCommit{Changed}))
            return ClientResult(INVTEXT("虫洞保存失败，未扣费。"));
        PC->MarkCharacterSaved(Record.Bag, Record.Journal);
        *Site = MoveTemp(Changed);
        Host->RefreshHomes();
    }
    else if (!PC->WriteCharacter(Candidate, Next, true)) return ClientResult(INVTEXT("星港保存失败，未扣费。"));
    PC->Session->PublishSettlement(Next);
    PC->Inventory->PublishSavedLayout(MoveTemp(Candidate));
    ClientResult(INVTEXT("星港操作已完成。"));
}
