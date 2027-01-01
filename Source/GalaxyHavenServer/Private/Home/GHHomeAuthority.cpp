#include "Home/GHHomeAuthority.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHServerTime.h"
#include "Home/GHHomeRules.h"
#include "Home/GHHomeStore.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHCharacterRecord.h"

void FGHHomeAuthority::Submit(UGHHomeComponent& Home, const FGHActorIntent& Actor, uint32 Binding, const FString& Id,
    EGHHomeAction Action, const FString& TemplateId, int64 Revision, int32 Journal)
{
    using namespace GH::Home;
    auto* PC = Cast<AGHInventoryPlayerController>(Home.GetOwner());
    const auto Reply = [&](const FText& Message)
    {
        if (IsValid(PC)) Home.ClientResult(Actor, Message);
    };
    auto* Host = PC && Home.GetWorld() ? FGHGalaxyHost::For(*Home.GetWorld()) : nullptr;
    if (!Host || !Save.IsBound() || GH::Planet::Role(*Home.GetWorld()) != EGHPlanetRole::Hub)
        return Reply(INVTEXT("当前无法办理家园申请。"));
    const int32 Index = PC->AuthenticatedSlot();
    const auto ActiveSlot = [&]() -> const FGHPlayerSlot*
    {
        if (!IsValid(PC) || PC->Session->BindingId() != Binding || !PC->ResolveOperator(Actor) ||
            PC->AuthenticatedSlot() != Index) return nullptr;
        const auto* Slot = Host->ActiveSlot(*PC, Home.GetWorld()->GetGameState<AGHGalaxyGameState>());
        return Slot && Slot->Current == Host->Entry ? Slot : nullptr;
    };
    const auto FindSite = [&]
    {
        return Host->Homes.Sites.FindByPredicate([&](const auto& Row){ return Row.Id == Id; });
    };
    const int64 Now = GH::Time::Now();
    Host->Homes.Advance(Now);
    const auto* Slot = ActiveSlot();
    if (!Slot) return Reply(INVTEXT("当前无法办理家园申请。"));
    auto* Site = FindSite();
    const auto* Definition = GetDefault<UGHPlanetCatalog>()->Find(Id);
    const auto& State = PC->Session->State();
    if (!Site || !Definition || Revision != Site->Revision || Journal != State.Revision || !State.CanAdvance())
    {
        Home.Refresh();
        return Reply(INVTEXT("请在主星查看最新产权与余额后重试。"));
    }

    const auto Name = Host->Homes.Names[Index];
    const FString Peer = PeerName(Host->Homes, *Site, Index);
    auto Next = *Site;
    auto Wallet = State.Wallet;
    if (!Plan(Next, Wallet.Balance, CurrentOffer(), Name, Peer, Action, TemplateId, *Definition, Now))
        return Reply(INVTEXT("请检查余额、地貌、授权对象及租约状态。"));
    const bool bRecover = Action == EGHHomeAction::Recover;
    if (bRecover && !Host->Vacant(Id)) return Reply(INVTEXT("正在送离访客，请稍后取回。"));

    const bool bPaid = Wallet.Balance != State.Wallet.Balance;
    const bool bNew = Site->Owner.IsEmpty();
    TArray<uint8> Initial;
    UWorld* World = nullptr;
    if (bPaid)
    {
        World = Host->Open(Id, bNew ? Next.TemplateId : FString());
        if (!World) return Reply(INVTEXT("家园无法打开，未扣费。"));
        const bool bReady = !bNew || CaptureWorld(*World, Initial);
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
            if (!Slot) return Reply(INVTEXT("家园或角色状态已变化，未扣费。"));
            Home.Refresh();
            return Reply(INVTEXT("家园或角色状态已变化，未扣费。"));
        }
    }
    auto Record = Slot->Capture(*PC->Session, PC->Inventory->GetSnapshot(), PC->Inventory->Ammunition(), State);
    if (bPaid) Record.Journal.SettleBalance(Wallet.Balance, Record.Journal.Wallet.PlayedMs);
    if (bRecover)
    {
        const auto* View = Home.Find(Id);
        const auto* Assets = Record.Assets.Find(Id);
        const FString Items = Assets ? FGHPlanetAssets::Manifest(Assets->Chest, Assets->Places,
            Assets->Farm, Site->Until) : FString();
        if (!View || !View->bExpired || View->Revision != Revision || Items != View->Manifest)
        {
            Home.Homes.Reset();
            Home.Refresh();
            return Reply(INVTEXT("请重新核对家园清单后再回收。"));
        }
        if (!Record.RecoverHome(Id, Site->Until, Now)) return Reply(INVTEXT("物资未转回，家园仍封存。"));
    }
    if (!Save.Execute(Host->Seed, Index, Record, FCommit{Next, bNew ? &Initial : nullptr, bNew}))
    {
        if (bNew) Host->Retire(Id);
        return Reply(INVTEXT("产权与角色保存失败，未扣费。"));
    }
    PC->MarkCharacterSaved(Record.Bag, Record.Journal);
    if (bNew) World->GetGameState<AGHGalaxyGameState>()->Planet().MarkSaved();
    *Site = MoveTemp(Next);
    if (bPaid) PC->Session->PublishSettlement(Record.Journal);
    if (bRecover)
    {
        Host->Players.FindChecked(Index).FinishRecovery(Id, *PC->Session, MoveTemp(Record));
        Host->Retire(Id);
    }
    Host->RefreshHomes();
    Reply(FText::Format(bRecover ? INVTEXT("{0} 已回收，请在主星服务站领取物资和工单。") :
        INVTEXT("{0} 家园权益已更新。"), FText::FromString(Id)));
}
