#include "Galaxy/GHPlanetTravel.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

bool FGHGalaxyHost::PrepareGateTarget(int32 Id, const FString& Planet)
{
    if (!GetDefault<UGHPlanetCatalog>()->IsFreightStop(Planet) || !CanEnter(Id, Planet)) return false;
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
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Homes = PC ? PC->FindComponentByClass<UGHHomeComponent>() : nullptr;
    if (!Game || !Homes) return;
    const auto* Site = Homes->Find(Game->GetChart().Generation.PlanetId);
    Requester = FGHActorIntent::From(PC);
    if (!Requester.Resolve(PC)) return;
    bWaiting = true;
    ReadyAt = 0.;
    Feedback = {};
    ServerPort(Requester, Action, Target, Material, Quantity, PC->AssetVersion(), Site ? Site->Revision : 0);
}

void UGHPlanetTravel::ServerPort_Implementation(const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, const FGHAssetVersion& Assets, int64 Deed)
{
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || IsBoarding() || !Intent.Resolve(PC)) return;
    const FGHActorAuthority Authority(Intent, *PC->Session);
    if (!Authority.BoundSession()) return ClientResult(Intent, INVTEXT("会话已变化，请重新办理。"));
    if (Action != EGHPortAction::BuildGate)
        return ResolvePort(Authority, Action, Target, Material, Quantity, Assets, Deed);

    Queue(Authority, 0, [this, Target, Assets, Deed](const FGHActorAuthority& Original)
    {
        ResolvePort(Original, EGHPortAction::BuildGate, Target, INDEX_NONE, 0, Assets, Deed);
    });
}

void UGHPlanetTravel::ResolvePort(const FGHActorAuthority& Authority, EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, FGHAssetVersion Assets, int64 Deed)
{
    const auto& Intent = Authority.Actor;
    using namespace GH::Transit;
    using A = EGHPortAction;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC && GetWorld() ? FGHGalaxyHost::For(*GetWorld()) : nullptr;
    const int32 Id = PC ? PC->AuthenticatedSlot() : INDEX_NONE;
    const auto ActiveSlot = [&]() -> const FGHPlayerSlot*
    {
        return Host && IsValid(PC) && PC->AuthenticatedSlot() == Id && AtPort(Authority, true)
            ? Host->ActiveSlot(*PC, GetWorld()->GetGameState<AGHGalaxyGameState>()) : nullptr;
    };
    const auto* Slot = ActiveSlot();
    if (!Slot || GetNetMode() != NM_DedicatedServer ||
        !GH::Home::Allowed(*PC, EGHHomeRight::Visit) || !FGHCharacterRecord::Write.IsBound())
        return ClientResult(Intent, INVTEXT("请在正式星港降落后办理。"));

    const auto& Live = PC->Session->State();
    if (!Live.CanAdvance() || Assets != PC->AssetVersion())
        return ClientResult(Intent, INVTEXT("背包或余额已变化，请重试。"));

    auto Next = Live;
    auto& Ship = Next.Ship;
    int32 Price = 0;
    GH::Inventory::FAmounts Delta{};
    const auto FindSite = [&]
    {
        return Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Slot->Current; });
    };
    GH::Home::FDeed Changed;
    switch (Action)
    {
    case A::BuyShip:
        if (Ship.bOwned || Slot->Current != Host->Entry) return ClientResult(Intent, INVTEXT("仅可在主星购买一艘飞船。"));
        Price = ShipPrice;
        Ship.bOwned = true;
        Ship.Fuel = InitialFuel;
        break;
    case A::Refuel:
        if (!Ship.bOwned || Quantity <= 0 || Quantity > Tank - Ship.Fuel) return ClientResult(Intent, INVTEXT("请检查油箱余量。"));
        Price = Quantity;
        Ship.Fuel += Quantity;
        break;
    case A::Load:
    case A::Unload:
        if (!Ship.bOwned || Material < 0 || Material >= GH::Inventory::MaterialCount() ||
            Quantity <= 0 || Quantity > (Action == A::Load ? Hold - Ship.Quantity : Ship.Quantity) ||
            (Ship.Quantity && Ship.Material != Material)) return ClientResult(Intent, INVTEXT("货舱容量不足或货物种类不符。"));
        Delta[Material] = Action == A::Load ? -Quantity : Quantity;
        Ship.Quantity -= Delta[Material];
        Ship.Material = Ship.Quantity ? Material : INDEX_NONE;
        break;
    case A::BuildGate:
    case A::RemoveGate:
    {
        const auto* Site = FindSite();
        if (!Site || Site->Revision != Deed || Deed >= MAX_int64 - 1 || !GH::Home::Save.IsBound() ||
            !GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Gate.IsEmpty() != (Action == A::BuildGate))
            return ClientResult(Intent, INVTEXT("请由产权人在当前家园星港管理虫洞。"));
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
    }
    default: return ClientResult(Intent, INVTEXT("无效星港操作。"));
    }

    auto Candidate = PC->Inventory->GetSnapshot();
    int64 Balance;
    const auto Result = Live.PlanSettlement(Candidate, -Price, Delta, Balance);
    if (Result == EGHResult::Funds) return ClientResult(Intent, INVTEXT("余额不足。"));
    if (Result != EGHResult::Success) return ClientResult(Intent, INVTEXT("请检查材料、背包容量和工单预留。"));
    Next.SettleBalance(Balance, PC->Session->PlayedMs());
    if (Action == A::BuildGate || Action == A::RemoveGate)
    {
        // 开星、保存都会运行回调，重新取槽位和产权，不能跨回调沿用容器中的指针。
        const auto Recheck = [&]() -> GH::Home::FDeed*
        {
            Slot = ActiveSlot();
            if (!Slot || Slot->Current != Changed.Id || PC->AssetVersion() != Assets ||
                !GH::Home::Allowed(*PC, EGHHomeRight::Manage)) return nullptr;
            auto* Site = FindSite();
            return Site && Site->Revision == Deed ? Site : nullptr;
        };
        if (Action == A::BuildGate && !Host->PrepareGateTarget(Id, Target))
            return ClientResult(Intent, INVTEXT("目标公共星港未就绪，未扣费。"));
        if (!Recheck() || !PC->SaveCharacter()) return ClientResult(Intent, INVTEXT("家园状态已变化或保存失败。"));
        auto* Site = Recheck();
        if (!Site) return ClientResult(Intent, INVTEXT("家园产权已变化，未扣费。"));
        auto Record = Slot->Capture(*PC->Session, Candidate, PC->Inventory->Ammunition(), Next);
        if (!GH::Home::Save.IsBound() || !GH::Home::Save.Execute(Host->Seed, Id, Record, GH::Home::FCommit{Changed}))
            return ClientResult(Intent, INVTEXT("虫洞保存失败，未扣费。"));
        *Site = MoveTemp(Changed);
        if (Authority.BoundSession()) PC->PublishSettlement(MoveTemp(Record));
        Host->RefreshHomes();
    }
    else
    {
        if (!Authority.Player() || PC->AssetVersion() != Assets || !PC->WriteCharacter(Candidate, Next, true))
            return ClientResult(Intent, INVTEXT("星港保存失败，未扣费。"));
        if (Authority.BoundSession()) PC->PublishSettlement(MoveTemp(Candidate), Next);
    }
    ClientResult(Intent, INVTEXT("星港操作已完成。"));
}
