#include "Galaxy/GHPortAuthority.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHTransitRules.h"
#include "Home/GHHome.h"
#include "Players/GHCharacterRecord.h"

void FGHPortAuthority::Submit(UGHPlanetTravel& Travel, const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target,
    int32 Material, int32 Quantity, FGHAssetVersion Assets, int64 Deed)
{
    using namespace GH::Transit;
    using A = EGHPortAction;
    auto* PC = Cast<AGHInventoryPlayerController>(Travel.GetOwner());
    auto* Host = PC && Travel.GetWorld() ? FGHGalaxyHost::For(*Travel.GetWorld()) : nullptr;
    const auto* Slot = Host ? Host->ActiveSlot(*PC, Travel.GetWorld()->GetGameState<AGHGalaxyGameState>()) : nullptr;
    if (!Slot || Travel.GetNetMode() != NM_DedicatedServer || !Travel.AtPort(Intent, true) ||
        !GH::Home::Allowed(*PC, EGHHomeRight::Visit) || !FGHCharacterRecord::Write.IsBound())
        return Travel.ClientResult(Intent, INVTEXT("请在正式星港降落后办理。"));

    const auto& Live = PC->Session->State();
    if (!Live.CanAdvance() || Assets != PC->AssetVersion())
        return Travel.ClientResult(Intent, INVTEXT("背包或余额已变化，请重试。"));

    auto Next = Live;
    auto& Ship = Next.Ship;
    int32 Price = 0;
    GH::Inventory::FAmounts Delta{};
    GH::Home::FDeed* Site = nullptr;
    GH::Home::FDeed Changed;
    switch (Action)
    {
    case A::BuyShip:
        if (Ship.bOwned || Slot->Current != Host->Entry) return Travel.ClientResult(Intent, INVTEXT("仅可在主星购买一艘飞船。"));
        Price = ShipPrice;
        Ship.bOwned = true;
        Ship.Fuel = InitialFuel;
        break;
    case A::Refuel:
        if (!Ship.bOwned || Quantity <= 0 || Quantity > Tank - Ship.Fuel) return Travel.ClientResult(Intent, INVTEXT("请检查油箱余量。"));
        Price = Quantity;
        Ship.Fuel += Quantity;
        break;
    case A::Load:
    case A::Unload:
        if (!Ship.bOwned || Material < 0 || Material >= GH::Inventory::MaterialCount() ||
            Quantity <= 0 || Quantity > (Action == A::Load ? Hold - Ship.Quantity : Ship.Quantity) ||
            (Ship.Quantity && Ship.Material != Material)) return Travel.ClientResult(Intent, INVTEXT("货舱容量不足或货物种类不符。"));
        Delta[Material] = Action == A::Load ? -Quantity : Quantity;
        Ship.Quantity -= Delta[Material];
        Ship.Material = Ship.Quantity ? Material : INDEX_NONE;
        break;
    case A::BuildGate:
    case A::RemoveGate:
        Site = Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Slot->Current; });
        if (!Site || Site->Revision != Deed || Deed >= MAX_int64 - 1 || !GH::Home::Save.IsBound() ||
            !GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Gate.IsEmpty() != (Action == A::BuildGate))
            return Travel.ClientResult(Intent, INVTEXT("请由产权人在当前家园星港管理虫洞。"));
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
    default: return Travel.ClientResult(Intent, INVTEXT("无效星港操作。"));
    }

    auto Candidate = PC->Inventory->GetSnapshot();
    int64 Balance;
    const auto Result = Live.PlanSettlement(Candidate, -Price, Delta, Balance);
    if (Result == EGHResult::Funds) return Travel.ClientResult(Intent, INVTEXT("余额不足。"));
    if (Result != EGHResult::Success) return Travel.ClientResult(Intent, INVTEXT("请检查材料、背包容量和工单预留。"));
    if (Action == A::BuildGate && !Host->PrepareGateTarget(PC->AuthenticatedSlot(), Target))
        return Travel.ClientResult(Intent, INVTEXT("目标公共星港未就绪，未扣费。"));
    Next.SettleBalance(Balance, PC->Session->PlayedMs());
    if (Site)
    {
        if (!Travel.AtPort(Intent, true) || PC->AssetVersion() != Assets)
            return Travel.ClientResult(Intent, INVTEXT("角色或资产已变化，未扣费。"));
        if (!PC->SaveCharacter()) return Travel.ClientResult(Intent, INVTEXT("家园保存失败。"));
        if (!GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Revision != Deed ||
            !Intent.Resolve(PC) || PC->AssetVersion() != Assets)
            return Travel.ClientResult(Intent, INVTEXT("家园产权已变化，未扣费。"));
        auto Record = Slot->Capture(*PC->Session, Candidate, PC->Inventory->Ammunition(), Next);
        if (!GH::Home::Save.Execute(Host->Seed, PC->AuthenticatedSlot(), Record, GH::Home::FCommit{Changed}))
            return Travel.ClientResult(Intent, INVTEXT("虫洞保存失败，未扣费。"));
        *Site = MoveTemp(Changed);
        PC->PublishSettlement(MoveTemp(Record));
        Host->RefreshHomes();
    }
    else
    {
        if (!PC->WriteCharacter(Candidate, Next, true)) return Travel.ClientResult(Intent, INVTEXT("星港保存失败，未扣费。"));
        PC->PublishSettlement(MoveTemp(Candidate), Next);
    }
    Travel.ClientResult(Intent, INVTEXT("星港操作已完成。"));
}
