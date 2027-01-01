#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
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
    Pending.Hold(FGHActorIntent::From(PC));
    if (!IsBoarding()) return;
    ReadyAt = 0.;
    Feedback = {};
    ServerPort(Pending.Actor, Action, Target, Material, Quantity, PC->AssetVersion(), Site ? Site->Revision : 0);
}

void UGHPlanetTravel::ServerPort_Implementation(const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, const FGHAssetVersion& Assets, int64 Deed)
{
    if (IsBoarding() || !Intent.Resolve(GetOwner())) return;
    if (Action != EGHPortAction::BuildGate)
        return ResolvePort(Intent, Action, Target, Material, Quantity, Assets, Deed);

    // 建门可能新开世界。离开网络分发后再校验连接、位置和各项版本，不跨帧持有候选数据。
    Pending.Hold(Intent);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Intent, Target, Assets, Deed](float)
        {
            if (Pending.Actor != Intent || !IsBoarding()) return false;
            Pending.Clear();
            ResolvePort(Intent, EGHPortAction::BuildGate, Target, INDEX_NONE, 0, Assets, Deed);
            return false;
        }));
}

void UGHPlanetTravel::ResolvePort(const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target, int32 Material,
    int32 Quantity, FGHAssetVersion Assets, int64 Deed)
{
    using namespace GH::Transit;
    using A = EGHPortAction;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC && GetWorld() ? FGHGalaxyHost::For(*GetWorld()) : nullptr;
    const auto* Slot = Host ? Host->ActiveSlot(*PC, GetWorld()->GetGameState<AGHGalaxyGameState>()) : nullptr;
    if (!Slot || GetNetMode() != NM_DedicatedServer || !AtPort(Intent, true) ||
        !GH::Home::Allowed(*PC, EGHHomeRight::Visit) || !FGHCharacterRecord::Write.IsBound())
        return ClientResult(Intent, INVTEXT("请在正式星港降落后办理。"));

    const auto& Live = PC->Session->State();
    if (!Live.CanAdvance() || Assets != PC->AssetVersion())
        return ClientResult(Intent, INVTEXT("背包或余额已变化，请重试。"));

    auto Next = Live;
    auto& Ship = Next.Ship;
    int32 Price = 0;
    GH::Inventory::FAmounts Delta{};
    GH::Home::FDeed* Site = nullptr;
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
        Site = Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Slot->Current; });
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
    default: return ClientResult(Intent, INVTEXT("无效星港操作。"));
    }

    auto Candidate = PC->Inventory->GetSnapshot();
    int64 Balance;
    const auto Result = Live.PlanSettlement(Candidate, -Price, Delta, Balance);
    if (Result == EGHResult::Funds) return ClientResult(Intent, INVTEXT("余额不足。"));
    if (Result != EGHResult::Success) return ClientResult(Intent, INVTEXT("请检查材料、背包容量和工单预留。"));
    if (Action == A::BuildGate && !Host->PrepareGateTarget(PC->AuthenticatedSlot(), Target))
        return ClientResult(Intent, INVTEXT("目标公共星港未就绪，未扣费。"));
    Next.SettleBalance(Balance, PC->Session->PlayedMs());
    if (Site)
    {
        // 开星可能触发同步回调，不能用换控前的快照覆盖新业务。
        if (!AtPort(Intent, true) || PC->AssetVersion() != Assets)
            return ClientResult(Intent, INVTEXT("角色或资产已变化，未扣费。"));
        // 先提交之前的地表改动。新产权与建造扣料在同一事务内写入，失败不发布。
        if (!PC->SaveCharacter()) return ClientResult(Intent, INVTEXT("家园保存失败。"));
        // 开星和保存期间可能跨过租约到期时刻，不能用旧产权覆盖封存。
        if (!GH::Home::Allowed(*PC, EGHHomeRight::Manage) || Site->Revision != Deed ||
            !Intent.Resolve(PC) || PC->AssetVersion() != Assets)
            return ClientResult(Intent, INVTEXT("家园产权已变化，未扣费。"));
        auto Record = Slot->Capture(*PC->Session, Candidate, PC->Inventory->Ammunition(), Next);
        if (!GH::Home::Save.Execute(Host->Seed, PC->AuthenticatedSlot(), Record, GH::Home::FCommit{Changed}))
            return ClientResult(Intent, INVTEXT("虫洞保存失败，未扣费。"));
        *Site = MoveTemp(Changed);
        PC->PublishSettlement(MoveTemp(Record));
        Host->RefreshHomes();
    }
    else
    {
        if (!PC->WriteCharacter(Candidate, Next, true)) return ClientResult(Intent, INVTEXT("星港保存失败，未扣费。"));
        PC->PublishSettlement(MoveTemp(Candidate), Next);
    }
    ClientResult(Intent, INVTEXT("星港操作已完成。"));
}
