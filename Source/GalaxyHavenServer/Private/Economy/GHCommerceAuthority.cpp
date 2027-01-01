#include "Economy/GHCommerceAuthority.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Galaxy/GHServerTime.h"
#include "Home/GHHome.h"
#include "Players/GHCharacterRecord.h"

void FGHCommerceAuthority::Submit(UGHCommerceComponent& Panel, const FGHActorIntent& Actor, const FGHCommerceRequest& Intent)
{
    using A = EGHCommerceAction;
    auto* PC = Cast<AGHInventoryPlayerController>(Panel.GetOwner());
    if (!PC) return;
    TArray<FGHMarketEntry> Rows;
    const auto* State = Panel.GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terms = State && State->Planet().Role() == EGHPlanetRole::Home ? FGHFarmTerms::Current() : FGHFarmTerms{};
    const auto Reply = [&](const FText& Message)
    {
        Panel.ClientResult(Actor, Rows, Terms, Message, GH::Time::Now());
    };
    auto* Host = FGHGalaxyHost::For(*Panel.GetWorld());
    const auto* Slot = Host ? Host->ActiveSlot(*PC, State) : nullptr;
    if (!Slot || !PC->AtService(Actor))
        return Reply(INVTEXT("请靠近公共服务站并重新打开面板。"));

    const bool bRefresh = Intent.Action == A::Refresh;
    if (!bRefresh && !PC->CanCommitService(Actor, Intent.Assets))
        return Reply(INVTEXT("角色或库存状态已变化，请刷新后重试。"));

    auto& Session = *PC->Session;
    auto& Inventory = *PC->Inventory;
    const auto Role = State->Planet().Role();
    if (Role == EGHPlanetRole::Home)
    {
        if (bRefresh) return Reply(GH::Home::Allowed(*PC, EGHHomeRight::Manage) ?
            FText::GetEmpty() : INVTEXT("仅主人可经营家园。"));
        if (Intent.Action != A::Farm || !FGHCharacterRecord::Write.IsBound())
            return Reply(INVTEXT("当前无法经营家园。"));
        if (Intent.FarmTerms != Terms) return Reply(INVTEXT("经营条件已更新，请核对后重试。"));
        const FString Error = Session.TendFarm(Inventory, Intent.FarmAction);
        if (!Error.IsEmpty()) return Reply(FText::FromString(Error));
        if (GH::Players::CommitCharacter(PC)) Reply(INVTEXT("家园经营已更新。"));
        return;
    }

    if ((Role != EGHPlanetRole::Hub && Role != EGHPlanetRole::Resource) || Intent.Action == A::Farm ||
        !GH::Commerce::Read.IsBound() || !GH::Commerce::Trade.IsBound())
        return Reply(INVTEXT("请到正式主星或资源星服务站交易。"));

    FText Message;
    bool bSettled = false;
    if (!bRefresh)
    {
        const auto& Live = Session.State();
        auto Record = Slot->Capture(Session, Inventory.GetSnapshot(), Inventory.Ammunition(), Live);
        const auto Error = GH::Commerce::Trade.Execute(Host->Seed, PC->AuthenticatedSlot(), Slot->Current, Intent, Record, Live);
        if (Error.IsEmpty())
        {
            bSettled = true;
            PC->PublishSettlement(MoveTemp(Record));
            if (Intent.Action == A::Ship) Message = INVTEXT("已付货款及运费，到站后请在本站市场签收。");
            else if (Intent.Action == A::Receive) Message = INVTEXT("已签收。");
            else Message = INVTEXT("交易已结算。");
        }
        else Message = FText::FromString(Error);
    }
    if (!GH::Commerce::Read.Execute(Host->Seed, PC->AuthenticatedSlot(), Slot->Current, Rows))
        Message = FText::Format(INVTEXT("{0} 市场列表读取失败，请刷新。"), Message);
    else if (bSettled)
    {
        const auto* Lot = Rows.FindByPredicate([&](const FGHMarketEntry& Row){ return Row.Id == Intent.Id; });
        if (Lot && Lot->Delivery.Pending)
            Message = FText::Format(INVTEXT("尚余 {0} 件，请腾出背包空间后在本站市场领取。"), Lot->Delivery.Pending);
    }
    Reply(Message);
}
