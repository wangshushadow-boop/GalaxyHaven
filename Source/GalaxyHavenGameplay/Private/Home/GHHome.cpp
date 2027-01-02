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

    AGHPlanetCharacter* AuthorizedPlayer(const FGHActorAuthority& Author, EGHHomeRight Right)
    {
        auto* Pawn = Author.Player();
        return Pawn && Allowed(*Pawn, Right) ? Pawn : nullptr;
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

    // 已授权的角色按名字保留。即便重启换了同伴，撤权前也不能把旧授权转给新角色。
    static FString PeerFor(const FRegistry& Registry, const FDeed& Site, int32 Slot)
    {
        if (!Site.Guest.IsEmpty()) return Site.Guest;
        return Registry.Names.Num() == 2 ? Registry.Names[1 - Slot] : FString();
    }

    static FOffer Offer()
    {
        const auto& Tuning = *GetDefault<UGHOfferTuning>();
        return {Tuning.FirstRentGoal, Tuning.HomePrice, Tuning.RentDays};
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
    const auto Terms = GH::Home::Offer();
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
        View.Peer = View.bOwner ? GH::Home::PeerFor(Host->Homes, Site, PC->AuthenticatedSlot()) : FString();
        View.Manifest.Reset();
        if (Site.bSealed && View.bOwner && Slot->Current == Host->Entry)
            if (const auto* Hold = Slot->Holds.Find(Site.Id))
                View.Manifest = FGHPlanetAssets::Manifest(Hold->Inventory.Chest, Hold->Jobs.Production.Places,
                    Hold->Jobs.Production.Farm, Site.Until);
    }
}

bool UGHHomeComponent::IsWaiting() const
{
    return Deadline > FPlatformTime::Seconds() && IsRegistered() && Requester.Resolve(GetOwner());
}

FText UGHHomeComponent::Status() const
{
    if (!IsRegistered() || !Requester.Resolve(GetOwner())) return {};
    if (!Deadline) return Feedback;
    return Deadline > FPlatformTime::Seconds() ? INVTEXT("家园申请已发送。") :
        INVTEXT("家园申请确认超时，请先核对产权与余额。");
}

int32 UGHHomeComponent::BeginRequest(const FGHActorIntent& Actor)
{
    if (IsWaiting() || LastRequest == MAX_int32 || !Actor.Resolve(GetOwner())) return 0;
    Requester = Actor;
    // 超时只结束本地等待，不推断交易失败，也不自动重发扣款。
    Deadline = FPlatformTime::Seconds() + 30.;
    return ++LastRequest;
}

void UGHHomeComponent::Request(const FGHActorIntent& Actor, const FString& Id, EGHHomeAction Action,
    const FString& TemplateId)
{
    const auto* View = Find(Id);
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (!View || !Session || GetNetMode() != NM_Client) return;
    if (const int32 Serial = BeginRequest(Actor))
        ServerRequest(Actor, Serial, Id, Action, TemplateId, View->Revision, Session->State().Revision);
}

void UGHHomeComponent::ClientResult_Implementation(const FGHActorIntent& Actor, int32 Serial, const FText& Result)
{
    if (Serial != LastRequest || Actor != Requester || !IsWaiting()) return;
    Deadline = 0.;
    Feedback = Result;
}

void UGHHomeComponent::ServerRequest_Implementation(const FGHActorIntent& Actor, int32 Serial, const FString& Id,
    EGHHomeAction Action, const FString& TemplateId, int64 Revision, int32 Journal)
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || Serial <= 0) return;
    if (GetNetMode() != NM_DedicatedServer)
        return ClientResult(Actor, Serial, INVTEXT("当前无法办理家园申请。"));
    if (Serial < LastRequest) return ClientResult(Actor, Serial, INVTEXT("请在主星查看最新产权与余额后重试。"));
    if (Serial == LastRequest)
    {
        // 同一序号只执行一次。回执丢失后的重放沿用已完成结果，在途请求等原结算回执。
        if (!bHomePending) ClientResult(Actor, Serial, LastHomeReceipt);
        return;
    }
    LastRequest = Serial; // 同一连接的可靠请求只排队一次。
    bHomePending = true;
    LastHomeReceipt = {};
    const FGHActorAuthority Authority(Actor, *PC->Session);
    const auto Finish = [this, Actor, Serial](const FText& Result)
    {
        LastHomeReceipt = Result;
        bHomePending = false;
        if (IsRegistered()) ClientResult(Actor, Serial, Result);
    };
    if (!PC->ResolveOperator(Authority)) return Finish(INVTEXT("当前无法办理家园申请。"));
    // 离开网络分发再开星。会话绑定只取自收件时的专服，不能由客户端指定。
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Authority, Serial, Id, Action, TemplateId, Revision, Journal, Finish](float)
        {
            const auto Result = Resolve(Authority, Id, Action, TemplateId, Revision, Journal);
            if (IsValid(this)) Finish(Result);
            return false;
        }));
}

FText UGHHomeComponent::Resolve(const FGHActorAuthority& Authority, const FString& Id,
    EGHHomeAction Action, const FString& TemplateId, int64 Revision, int32 Journal)
{
    using namespace GH::Home;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC && GetWorld() ? FGHGalaxyHost::For(*GetWorld()) : nullptr;
    if (!Host || !Save.IsBound() || GH::Planet::Role(*GetWorld()) != EGHPlanetRole::Hub)
        return INVTEXT("家园服务暂不可用，请在主星重试。");
    const int32 Index = PC->AuthenticatedSlot();
    const auto ActiveSlot = [&]() -> const FGHPlayerSlot*
    {
        if (!IsValid(PC) || PC->AuthenticatedSlot() != Index || !PC->ResolveOperator(Authority)) return nullptr;
        const auto* Slot = Host->ActiveSlot(*PC, GetWorld()->GetGameState<AGHGalaxyGameState>());
        return Slot && Slot->Current == Host->Entry ? Slot : nullptr;
    };
    const auto FindSite = [&]
    {
        return Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Id; });
    };
    const int64 Now = GH::Time::Now();
    Host->Homes.Advance(Now);
    const auto* Slot = ActiveSlot();
    if (!Slot) return INVTEXT("角色状态已变化，请重新查看家园。");
    auto* Site = FindSite();
    const auto* Definition = GetDefault<UGHPlanetCatalog>()->Find(Id);
    const auto& State = PC->Session->State();
    if (!Site || !Definition || Revision != Site->Revision || Journal != State.Revision || !State.CanAdvance())
    {
        Refresh();
        return INVTEXT("请在主星查看最新产权与余额后重试。");
    }

    const auto Name = Host->Homes.Names[Index];
    const FString Peer = PeerFor(Host->Homes, *Site, Index);
    auto Next = *Site;
    auto Wallet = State.Wallet;
    if (!Plan(Next, Wallet.Balance, Offer(), Name, Peer, Action, TemplateId, *Definition, Now))
        return INVTEXT("请检查余额、地貌、授权对象及租约状态。");
    const bool bRecover = Action == EGHHomeAction::Recover;
    if (bRecover && !Host->Vacant(Id)) return INVTEXT("正在送离访客，请稍后取回。");

    const bool bPaid = Wallet.Balance != State.Wallet.Balance;
    const bool bNew = Site->Owner.IsEmpty();
    // 沿用真实专服地图和落点校验。首租、直购要原子写入初始世界，续租和买断复核现有世界。
    TArray<uint8> Initial;
    UWorld* World = nullptr;
    if (bPaid)
    {
        World = Host->Open(Id, bNew ? Next.TemplateId : FString());
        if (!World) return INVTEXT("家园无法打开，未扣费。");
        const bool bReady = !bNew || CaptureWorld(*World, Initial);
        // 开星可能触发换控、换绑或封存，不能沿用开星前的指针、授权或报价。
        const int64 At = GH::Time::Now();
        Host->Homes.Advance(At);
        Slot = ActiveSlot();
        Site = FindSite();
        const bool bSameWorld = Host->Worlds.FindRef(Id).Get() == World;
        if (!bReady || !bSameWorld || Host->FailedHomes.Contains(Id) || !Slot || !Site ||
            Site->Revision != Revision || State.Revision != Journal || Host->Homes.Names[Index] != Name ||
            (!bNew && !Site->Allows(Name, EGHHomeRight::Manage, At)))
        {
            if (bNew && bSameWorld) Host->Retire(Id);
            if (Slot) Refresh();
            return INVTEXT("家园或角色状态已变化，未扣费。");
        }
    }
    auto Record = Slot->Capture(*PC->Session, PC->Inventory->GetSnapshot(), PC->Inventory->Ammunition(), State);
    if (bPaid) Record.Journal.SettleBalance(Wallet.Balance, Record.Journal.Wallet.PlayedMs);
    if (bRecover)
    {
        const auto* View = Find(Id);
        const auto* Assets = Record.Assets.Find(Id);
        const FString Items = Assets ? FGHPlanetAssets::Manifest(Assets->Chest, Assets->Places,
            Assets->Farm, Site->Until) : FString();
        if (!View || !View->bExpired || View->Revision != Revision || Items != View->Manifest)
        {
            Homes.Reset();
            Refresh();
            return INVTEXT("请重新核对家园清单后再回收。");
        }
        if (!Record.RecoverHome(Id, Site->Until, Now)) return INVTEXT("物资未转回，家园仍封存。");
    }
    if (!Save.IsBound() || !Save.Execute(Host->Seed, Index, Record, FCommit{Next, bNew ? &Initial : nullptr, bNew}))
    {
        if (bNew) Host->Retire(Id);
        return INVTEXT("产权与角色保存失败，未扣费。");
    }
    // 产权事务也写入了角色，按同一份已提交快照更新保存版本。
    if (bNew) World->GetGameState<AGHGalaxyGameState>()->Planet().MarkSaved();
    *Site = MoveTemp(Next);
    if (auto* Original = Authority.BoundSession())
    {
        PC->MarkCharacterSaved(Record.Bag, Record.Journal);
        if (bPaid) Original->PublishSettlement(Record.Journal);
        if (bRecover) Host->Players.FindChecked(Index).FinishRecovery(Id, *Original, MoveTemp(Record));
    }
    if (bRecover) Host->Retire(Id);
    Host->RefreshHomes();
    return FText::Format(bRecover ? INVTEXT("{0} 已回收，请在主星服务站领取物资和工单。") :
        INVTEXT("{0} 家园权益已更新。"), FText::FromString(Id));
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
