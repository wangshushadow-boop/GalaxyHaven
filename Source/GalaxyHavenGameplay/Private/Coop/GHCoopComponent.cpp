#include "Coop/GHCoopComponent.h"
#include "Coop/GHCoopRuntime.h"
#include "Economy/GHTradePlans.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"

namespace GH::Coop
{
    static FGHPlayerSlot* Identify(FGHGalaxyHost& Host, const AGHInventoryPlayerController& PC, FContext& C)
    {
        const auto* World = PC.GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        const int32 Id = PC.AuthenticatedSlot();
        auto* Slot = Host.Players.Find(Id);
        const auto& Names = Host.Homes.Names;
        if (!Game || !Game->Planet().Scene() || !Game->Planet().Scene()->IsReady() ||
            !Slot || Slot->Online.Get() != &PC || Slot->Flight.Id.IsValid() ||
            !Names.IsValidIndex(Id) || Slot->Current != Game->GetChart().Generation.PlanetId ||
            Host.Worlds.FindRef(Slot->Current).Get() != World || Game->GetChart().HasTestHome()) return nullptr;
        C.Me = Names[Id];
        if (Names.Num() == 2) C.Peer = Names[1 - Id];
        C.Planet = Slot->Current;
        C.bHub = Game->Planet().Role() == EGHPlanetRole::Hub;
        C.bFrontier = C.bHub && Game->GetChart().HasFrontier();
        C.bResource = Game->Planet().Role() == EGHPlanetRole::Resource;
        return C.bHub || C.bResource ? Slot : nullptr;
    }

    static FString Apply(EGHCoopTopic Topic, FGHCoopState& S, const FContext& C, FEffect& Effect)
    {
        switch (Topic)
        {
        case EGHCoopTopic::Expedition: return ApplyExpedition(S.Expedition, C, Effect);
        case EGHCoopTopic::Guild: return ApplyGuild(S.Guild, C, Effect);
        case EGHCoopTopic::Frontier: return ApplyFrontier(S.Frontier, C, Effect);
        default: return TEXT("未知协作请求。");
        }
    }

    static void Filter(EGHCoopTopic Topic, FGHCoopState& S, const FContext& C)
    {
        switch (Topic)
        {
        case EGHCoopTopic::Expedition: FilterExpedition(S.Expedition, C.Me); break;
        case EGHCoopTopic::Guild: FilterGuild(S.Guild, C.Me, C.Peer); break;
        case EGHCoopTopic::Frontier: FilterFrontier(S.Frontier, C.Me); break;
        }
    }

    static const AGHInventoryPlayerController* RescueController(const AActor* Player)
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Player);
        const auto* PC = Pawn ? Cast<AGHInventoryPlayerController>(Pawn->GetController()) : nullptr;
        return PC && PC->GetPawn() == Pawn && PC->GetNetMode() == NM_DedicatedServer ? PC : nullptr;
    }

    int64 ActiveEvent(const AActor& Player)
    {
        const auto* PC = RescueController(&Player);
        if (!PC) return 0;
        auto* Host = FGHGalaxyHost::For(*PC->GetWorld());
        FContext C;
        if (!Host || !Identify(*Host, *PC, C) || !C.bResource) return 0;
        const auto* Live = ReadCurrent(*Host, EGHCoopTopic::Expedition, C);
        return Live ? ActiveExpedition(Live->Expedition, C) : 0;
    }

    void CreditDefeat(const UWorld& World, TConstArrayView<FRescueHit> Hits)
    {
        // 同一次击败只取一次结算时间，所有合格席位一起提交。失败时保留待补写的席位。
        auto* Host = FGHGalaxyHost::For(World);
        FContext C;
        auto* Live = Host ? ReadCurrent(*Host, EGHCoopTopic::Expedition, C) : nullptr;
        if (!Live) return;
        for (const auto& Hit : Hits)
        {
            const auto* PC = RescueController(Hit.Player);
            if (PC && PC->GetWorld() == &World && Identify(*Host, *PC, C))
                Live->PendingRescue.Add(Live->Expedition, C, Hit.EventId);
        }
        if (!FlushRescue(*Host, *Live, C.Now))
            UE_LOG(LogTemp, Warning, TEXT("救援贡献等待补写 event=%lld"), Live->Expedition.EventId);
    }
}

UGHCoopComponent::UGHCoopComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHCoopComponent::Request(EGHCoopTopic Topic, uint8 Action, int32 Material, int32 Quantity)
{
    if (GetNetMode() != NM_Client || bWaiting || (Action && (bStale || Current != Topic))) return;
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC) return;
    FGHCoopIntent Intent;
    Intent.Topic = Topic;
    Intent.Action = Action;
    Intent.Material = Material;
    Intent.Quantity = Quantity;
    Intent.Revision = View.Revision;
    Intent.Journal = PC->Session->State().Revision;
    Intent.Inventory = PC->Inventory->GetSnapshot().Revision;
    Intent.Layout = PC->Inventory->GetSnapshot().Layout.Version;
    bWaiting = true;
    ServerRequest(Intent);
}

int64 UGHCoopComponent::Now() const
{
    return int64(ClockOffset + FPlatformTime::Seconds());
}

void UGHCoopComponent::ClientChanged_Implementation(EGHCoopTopic Topic, int64 Revision)
{
    if (Topic == Current && Revision > View.Revision) bStale = true;
}

void UGHCoopComponent::ClientResult_Implementation(EGHCoopTopic Topic, const FGHCoopState& Snapshot,
    const FString& Name, const FString& Partner, int64 ServerTime, const FText& Message)
{
    Current = Topic;
    View = Snapshot;
    Me = Name;
    Peer = Partner;
    Feedback = Message;
    ClockOffset = double(ServerTime) - FPlatformTime::Seconds();
    bWaiting = bStale = false;
    ++Serial;
}

void UGHCoopComponent::ServerRequest_Implementation(const FGHCoopIntent& Intent)
{
    using namespace GH::Coop;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || GetNetMode() != NM_DedicatedServer) return;
    const auto Topic = Intent.Topic;
    FContext C;
    auto* Host = FGHGalaxyHost::For(*GetWorld());
    auto* Slot = Host ? Identify(*Host, *PC, C) : nullptr;
    auto* Pawn = PC->GetPawn<AGHPlanetCharacter>();
    const auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
    const auto* Station = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    auto& Session = *PC->Session;
    const auto& Log = Session.State();
    const auto& Bag = PC->Inventory->GetSnapshot();
    if (!Slot || !IsValid(Pawn) || Pawn->GetController() != PC || Pawn->Health() <= 0 ||
        !Session.IsBound() || PC->bWriteFailed || !Travel || Travel->IsBoarding() ||
        !IsValid(Station) || Station != Log.Camp.Get() || !Station->InReach(*Pawn))
        return ClientResult(Topic, {}, {}, {}, 0, INVTEXT("请在主星或资源星服务站重新连接。"));

    C.bShip = Log.Ship.bOwned;
    auto* Live = Synchronize(*Host, Topic, C);
    const int32 Id = PC->AuthenticatedSlot();
    if (!Live) return ClientResult(Topic, {}, {}, {}, 0, INVTEXT("协作进度暂时无法读取或保存，请稍后刷新。"));
    auto Reply = [&](const FText& Message)
    {
        auto Snapshot = *Live;
        Snapshot.Revision = Live->PublicRevision(Topic);
        Filter(Topic, Snapshot, C);
        if (Topic == EGHCoopTopic::Guild && Snapshot.Guild.Find(C.Me))
        {
            const int32 Page = !Intent.Action && Intent.Revision == Live->Revision ? Intent.Quantity : 0;
            if (!ReadGuildLedger.IsBound() || !ReadGuildLedger.Execute(Host->Seed, Id, Page, Snapshot.Guild))
                return ClientResult(Topic, Snapshot, C.Me, C.Peer, C.Now,
                    FText::Format(INVTEXT("{0} 公会账目读取失败，请刷新。"), Message));
        }
        ClientResult(Topic, Snapshot, C.Me, C.Peer, C.Now, Message);
    };

    if (!Intent.Action) return Reply(FText::GetEmpty());
    if (Intent.Action == uint8(EExpedition::Defeat) || Intent.Revision != Live->PublicRevision(Topic) ||
        Intent.Journal != Log.Revision || Intent.Inventory != Bag.Revision || Intent.Layout != Bag.Layout.Version ||
        Pawn->Ranged().DrawingBow() || !Pawn->Actions().Allows(EGHMotion::Interact))
        return Reply(INVTEXT("状态已变化或当前无法交互，请核对后重试。"));

    auto Next = *Live;
    C.Action = Intent.Action;
    C.Material = Intent.Material;
    C.Quantity = Intent.Quantity;
    FEffect Effect;
    if (const auto Error = Apply(Topic, Next, C, Effect); !Error.IsEmpty()) return Reply(FText::FromString(Error));

    TOptional<FGHCharacterRecord> Assets;
    if (Effect.ChangesAssets())
    {
        auto& Record = Assets.Emplace(Slot->Capture(Session, Bag, PC->Inventory->Ammunition(), Log));
        int64 Balance = Log.Wallet.Balance;
        if (!Log.CanAdvance() || GH::Economy::ApplyBalance(Balance, Effect.Coins) != EGHResult::Success)
            return Reply(INVTEXT("余额不足或超过上限。"));
        if (Effect.Materials != GH::Inventory::FAmounts{} &&
            Log.PendingGrants().PlanMaterials(Record.Bag, Effect.Materials) != GH::Inventory::EChange::Success)
            return Reply(INVTEXT("请检查材料、背包容量和交付预留。"));
        Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
    }
    if (!Commit(*Host, Topic, *Live, Next, Id, C, Effect, Assets ? &Assets.GetValue() : nullptr))
        return Reply(INVTEXT("保存失败，未结算，请重试。"));
    if (Assets)
    {
        PC->MarkCharacterSaved(Assets->Bag, Assets->Journal);
        Session.PublishSettlement(Assets->Journal);
        PC->Inventory->PublishSavedLayout(MoveTemp(Assets->Bag));
    }
    Reply(INVTEXT("操作已完成。"));
}
