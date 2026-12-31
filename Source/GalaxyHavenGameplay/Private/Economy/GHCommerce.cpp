#include "Economy/GHCommerce.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"

GH::Commerce::FRead GH::Commerce::Read;
GH::Commerce::FTrade GH::Commerce::Trade;

UGHCommerceComponent::UGHCommerceComponent()
{
    SetIsReplicatedByDefault(true);
}

int64 UGHCommerceComponent::Now() const
{
    return ClockOffset ? int64(ClockOffset + FPlatformTime::Seconds()) : FDateTime::UtcNow().ToUnixTimestamp();
}

void UGHCommerceComponent::Request(FGHCommerceRequest Intent)
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || GetNetMode() != NM_Client || bWaiting) return;
    const auto& Bag = PC->Inventory->GetSnapshot();
    Intent.Inventory = Bag.Revision;
    Intent.Layout = Bag.Layout.Version;
    Intent.Journal = PC->Session->State().Revision;
    bWaiting = true;
    ServerRequest(Intent);
}

void UGHCommerceComponent::ClientResult_Implementation(const TArray<FGHMarketEntry>& Rows,
    const FGHFarmTerms& Terms, const FText& Message, int64 ServerTime)
{
    ClockOffset = double(ServerTime) - FPlatformTime::Seconds();
    Entries = Rows;
    FarmTerms = Terms;
    Feedback = Message;
    bWaiting = false;
    ++Revision;
}

void UGHCommerceComponent::ServerRequest_Implementation(const FGHCommerceRequest& Intent)
{
    using A = EGHCommerceAction;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || GetNetMode() != NM_DedicatedServer) return;
    TArray<FGHMarketEntry> Rows;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Terms = State && State->Planet().Role() == EGHPlanetRole::Home ? FGHFarmTerms::Current() : FGHFarmTerms{};
    const auto Reply = [&](const FText& Message)
    {
        ClientResult(Rows, Terms, Message, FDateTime::UtcNow().ToUnixTimestamp());
    };
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    const auto* Slot = Host ? Host->Players.Find(PC->PlayerSlot) : nullptr;
    auto* Pawn = PC->GetPawn<AGHPlanetCharacter>();
    const auto* Station = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    auto& Session = *PC->Session;
    const auto& Live = Session.State();
    if (!Slot || Slot->Online.Get() != PC || Slot->Flight.Id.IsValid() || PC->bWriteFailed || !Session.IsBound() || !State ||
        Slot->Current != State->GetChart().Generation.PlanetId || !State->Planet().Scene() ||
        !State->Planet().Scene()->IsReady() || !IsValid(Pawn) || Pawn->GetController() != PC ||
        Pawn->Health() <= 0 || !IsValid(Station) || Station != Live.Camp.Get() || !Station->InReach(*Pawn))
        return Reply(INVTEXT("请靠近公共服务站并重新打开面板。"));

    auto& Inventory = *PC->Inventory;
    const auto& Bag = Inventory.GetSnapshot();
    const bool bRefresh = Intent.Action == A::Refresh;
    if (!bRefresh && (Pawn->Ranged().DrawingBow() || !Pawn->Actions().Allows(EGHMotion::Interact) ||
        Intent.Journal != Live.Revision || Intent.Inventory != Bag.Revision || Intent.Layout != Bag.Layout.Version))
        return Reply(INVTEXT("角色或库存状态已变化，请刷新后重试。"));

    const auto Role = State->Planet().Role();
    if (Role == EGHPlanetRole::Home)
    {
        if (!GH::Home::Allowed(*PC, EGHHomeRight::Manage)) return Reply(INVTEXT("仅主人可经营家园。"));
        if (bRefresh) return Reply(FText::GetEmpty());
        if (Intent.Action != A::Farm || !FGHCharacterRecord::Write.IsBound())
            return Reply(INVTEXT("当前无法经营家园。"));
        if (Intent.FarmTerms != Terms) return Reply(INVTEXT("经营条件已更新，请核对后重试。"));
        const FString Error = Session.TendFarm(Inventory, Intent.FarmAction, FDateTime::UtcNow().ToUnixTimestamp());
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
        auto Record = Slot->Capture(Session, Bag, Inventory.Ammunition(), Live);
        const auto Error = GH::Commerce::Trade.Execute(Host->Seed, PC->PlayerSlot, Slot->Current, Intent, Record, Live);
        if (Error.IsEmpty())
        {
            bSettled = true;
            PC->MarkCharacterSaved(Record.Bag, Record.Journal);
            Session.PublishSettlement(Record.Journal);
            Inventory.PublishSavedLayout(MoveTemp(Record.Bag));
            if (Intent.Action == A::Ship) Message = INVTEXT("已付货款及运费，到站后请在本站市场签收。");
            else if (Intent.Action == A::Receive) Message = INVTEXT("已签收。");
            else Message = INVTEXT("交易已结算。");
        }
        else Message = FText::FromString(Error);
    }
    if (!GH::Commerce::Read.Execute(Host->Seed, PC->PlayerSlot, Slot->Current, Rows))
        Message = FText::Format(INVTEXT("{0} 市场列表读取失败，请刷新。"), Message);
    else if (bSettled)
    {
        const auto* Lot = Rows.FindByPredicate([&](const FGHMarketEntry& Row){ return Row.Id == Intent.Id; });
        if (Lot && Lot->Delivery.Pending)
            Message = FText::Format(INVTEXT("尚余 {0} 件，请腾出背包空间后在本站市场领取。"), Lot->Delivery.Pending);
    }
    Reply(Message);
}
