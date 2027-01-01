#include "Home/GHHome.h"
#include "Galaxy/GHServerTime.h"
#include "Home/GHHomeRules.h"
#include "Home/GHHomeWorld.h"
#include "Containers/Ticker.h"
#include "Data/GHBusinessDefaults.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Net/UnrealNetwork.h"
#include "Players/GHCharacterRecord.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Home
{
    FSeal Seal;
    FLoadRegistry LoadRegistry;
    FLoadWorld LoadWorld;
    FSave Save;

    void FRegistry::Advance(int64 Now)
    {
        if (Now <= 0 || LastCheck == Now) return;
        LastCheck = Now;
        for (auto& Site : Sites)
        {
            if (Site.bSealed || !Site.Expired(Now)) continue;
            // 先冻结权限，写入成功后再发布新版本，旧版本仍可完成撤离快照。
            Site.bSealPending = true;
            if (Site.Revision == MAX_int64) continue;
            auto Next = Site;
            Next.Seal();
            if (Seal.IsBound() && Seal.Execute(Next)) Site = MoveTemp(Next);
        }
    }

    // 查询按截止秒直接拒绝访问，封存写入由银河定时器和产权操作推进。
    bool FRegistry::CanEnter(int32 Slot, const FString& Id) const
    {
        const auto* Definition = GetDefault<UGHPlanetCatalog>()->Find(Id);
        if (!Definition || Definition->Role != EGHPlanetRole::Home) return Definition != nullptr;
        const auto* Site = Find(Id);
        return Names.IsValidIndex(Slot) && Site && Site->Allows(Names[Slot], EGHHomeRight::Visit, GH::Time::Now());
    }

    bool Allowed(const AActor& Actor, EGHHomeRight Right, TOptional<int64> At)
    {
        const auto* World = Actor.GetWorld();
        if (!World) return false;
        if (Planet::Role(*World) != EGHPlanetRole::Home) return true;
        const auto* Pawn = Cast<APawn>(&Actor);
        const auto* PC = Pawn ? Cast<AGHInventoryPlayerController>(Pawn->GetController()) :
            Cast<AGHInventoryPlayerController>(&Actor);
        const auto* State = World->GetGameState<AGHGalaxyGameState>();
        if (!State || !PC || (Pawn && PC->GetPawn() != Pawn)) return false;
        const auto& Id = State->GetChart().Generation.PlanetId;
        if (World->GetNetMode() == NM_Client)
        {
            const auto* Component = PC->FindComponentByClass<UGHHomeComponent>();
            const auto* Site = Component ? Component->Find(Id) : nullptr;
            return Site && Site->bCanVisit && Permits(Site->bOwner, Site->Access, Right);
        }
        const auto* Host = FGHGalaxyHost::For(*World);
        const int32 Slot = PC->AuthenticatedSlot();
        if (!Host || Host->FailedHomes.Contains(Id) || !Host->Homes.Names.IsValidIndex(Slot)) return false;
        const auto* Player = Host->Players.Find(Slot);
        const auto* Site = Host->Homes.Find(Id);
        return Site && Player && Player->Online.Get() == PC &&
            Site->Allows(Host->Homes.Names[Slot], Right, At ? *At : GH::Time::Now());
    }

}

UGHHomeComponent::UGHHomeComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHHomeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const
{
    Super::GetLifetimeReplicatedProps(Out);
    DOREPLIFETIME_CONDITION(UGHHomeComponent, Homes, COND_OwnerOnly);
}

const FGHHomeView* UGHHomeComponent::Find(const FString& Id) const
{
    return Homes.FindByPredicate([&](const auto& View){ return View.Id == Id; });
}

void UGHHomeComponent::Refresh()
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Host = FGHGalaxyHost::For(*GetWorld());
    if (!PC || !PC->Session->IsBound() || !Host || !Host->Homes.Names.IsValidIndex(PC->AuthenticatedSlot())) return;
    const auto& Me = Host->Homes.Names[PC->AuthenticatedSlot()];
    const auto* Slot = Host->Players.Find(PC->AuthenticatedSlot());
    if (!Slot || Slot->Online.Get() != PC) return;
    const int64 Now = GH::Time::Now();
    const auto Terms = GH::Home::CurrentOffer();
    Homes.SetNum(Host->Homes.Sites.Num());
    for (int32 I = 0; I < Homes.Num(); ++I)
    {
        auto& View = Homes[I];
        const auto& Site = Host->Homes.Sites[I];
        const bool bExpired = Site.Expired(Now);
        const bool bCanVisit = !Host->FailedHomes.Contains(Site.Id) && Site.Allows(Me, EGHHomeRight::Visit, Now);
        if (View.Id == Site.Id && View.Revision == Site.Revision && View.bExpired == bExpired &&
            View.bCanVisit == bCanVisit) continue;
        View.Id = Site.Id;
        View.TemplateId = Site.TemplateId;
        View.Revision = Site.Revision;
        View.Until = Site.Until;
        View.Rent = Terms.Rent;
        View.Price = Terms.Price;
        View.Days = Terms.Days;
        View.bOwner = Site.Owner == Me;
        View.bFree = Site.Owner.IsEmpty();
        View.bExpired = bExpired;
        View.bFrozen = Site.bFrozen;
        View.bSealPending = bExpired && !Site.bSealed;
        View.bCanVisit = bCanVisit;
        View.Gate = View.bCanVisit ? Site.Gate : FString();
        View.Access = View.bOwner || Site.Guest == Me ? Site.Access : EGHHomeAccess::None;
        View.Peer = View.bOwner ? GH::Home::PeerName(Host->Homes, Site, PC->AuthenticatedSlot()) : FString();
        View.Manifest.Reset();
        if (Site.bSealed && View.bOwner && Slot->Current == Host->Entry)
            if (const auto* Hold = Slot->Holds.Find(Site.Id))
                View.Manifest = FGHPlanetAssets::Manifest(Hold->Inventory.Chest, Hold->Jobs.Production.Places,
                    Hold->Jobs.Production.Farm, Site.Until);
    }
}

void UGHHomeComponent::Request(const FGHActorIntent& Actor, const FString& Id, EGHHomeAction Action,
    const FString& TemplateId)
{
    const auto* View = Find(Id);
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (!View || !Session || GetNetMode() != NM_Client || !Pending.Begin(Actor, GetOwner())) return;
    Feedback = INVTEXT("家园申请已发送。");
    ServerRequest(Actor, Id, Action, TemplateId, View->Revision, Session->State().Revision);
}

void UGHHomeComponent::ClientResult_Implementation(const FGHActorIntent& Actor, const FText& Result)
{
    if (!Pending.Accepts(Actor, GetOwner())) return;
    Feedback = Result;
    Pending.Finish();
}

UGHHomeComponent::FAuthority UGHHomeComponent::Authority;

void UGHHomeComponent::ServerRequest_Implementation(const FGHActorIntent& Actor, const FString& Id,
    EGHHomeAction Action, const FString& TemplateId, int64 Revision, int32 Journal)
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (GetNetMode() != NM_DedicatedServer || !PC) return;
    if (!PC->ResolveOperator(Actor)) return ClientResult(Actor, INVTEXT("当前无法办理家园申请。"));
    if (!Authority.IsBound()) return ClientResult(Actor, INVTEXT("家园服务未就绪。"));
    // 离开网络分发再开星。会话绑定只取自收件时的专服，不能由客户端指定。
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Actor, Binding = PC->Session->BindingId(), Id, Action, TemplateId, Revision, Journal](float)
        {
            Authority.Execute(*this, Actor, Binding, Id, Action, TemplateId, Revision, Journal);
            return false;
        }));
}

void FGHGalaxyHost::RefreshHomes()
{
    for (const auto& Pair : Players)
        if (auto* Online = Pair.Value.Online.Get())
        {
            Online->FindComponentByClass<UGHHomeComponent>()->Refresh();
            Online->ForceNetUpdate();
        }
}
