#include "Coop/GHCoopAuthority.h"
#include "Coop/GHCoopRuntime.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Players/GHCharacterRecord.h"

void FGHCoopAuthority::Submit(UGHCoopComponent& Panel, const FGHActorIntent& Actor, const FGHCoopIntent& Intent)
{
    using namespace GH::Coop;
    auto* PC = Cast<AGHInventoryPlayerController>(Panel.GetOwner());
    if (!PC) return;
    const auto Topic = Intent.Topic;
    FContext C;
    auto* Host = FGHGalaxyHost::For(*Panel.GetWorld());
    const auto* Slot = Host ? Identify(*Host, *PC, C) : nullptr;
    if (!Slot || !PC->AtService(Actor))
        return Panel.ClientResult(Actor, Topic, {}, {}, {}, 0, INVTEXT("请在主星或资源星服务站重新连接。"));

    const auto& Log = PC->Session->State();
    C.bShip = Log.Ship.bOwned;
    auto* Live = Synchronize(*Host, Topic, C);
    const int32 Id = PC->AuthenticatedSlot();
    if (!Live) return Panel.ClientResult(Actor, Topic, {}, {}, {}, 0, INVTEXT("协作进度暂时无法读取或保存，请稍后刷新。"));
    auto Reply = [&](const FText& Message)
    {
        auto Snapshot = SnapshotFor(Topic, *Live, C);
        if (Topic == EGHCoopTopic::Guild && Snapshot.Guild.Find(C.Me))
        {
            const int32 Page = !Intent.Action && Intent.Revision == Live->Revision ? Intent.Quantity : 0;
            if (!ReadGuildLedger.IsBound() || !ReadGuildLedger.Execute(Host->Seed, Id, Page, Snapshot.Guild))
                return Panel.ClientResult(Actor, Topic, Snapshot, C.Me, C.Peer, C.Now,
                    FText::Format(INVTEXT("{0} 公会账目读取失败，请刷新。"), Message));
        }
        Panel.ClientResult(Actor, Topic, Snapshot, C.Me, C.Peer, C.Now, Message);
    };

    if (!Intent.Action) return Reply(FText::GetEmpty());
    if (Intent.Action == uint8(EExpedition::Defeat) || Intent.Revision != Live->PublicRevision(Topic) ||
        !PC->CanCommitService(Actor, Intent.Assets))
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
        const auto& Inventory = *PC->Inventory;
        auto& Record = Assets.Emplace(Slot->Capture(*PC->Session, Inventory.GetSnapshot(), Inventory.Ammunition(), Log));
        int64 Balance = 0;
        const auto Result = Log.CanAdvance() ?
            Log.PlanSettlement(Record.Bag, Effect.Coins, Effect.Materials, Balance) : EGHResult::JournalLimit;
        if (Result == EGHResult::JournalLimit || Result == EGHResult::Funds) return Reply(INVTEXT("余额不足或超过上限。"));
        if (Result != EGHResult::Success) return Reply(INVTEXT("请检查材料、背包容量和交付预留。"));
        Record.Journal.SettleBalance(Balance, Record.Journal.Wallet.PlayedMs);
    }
    if (!Commit(*Host, Topic, *Live, Next, Id, C, Effect, Assets ? &Assets.GetValue() : nullptr))
        return Reply(INVTEXT("保存失败，未结算，请重试。"));
    if (Assets) PC->PublishSettlement(MoveTemp(*Assets));
    Reply(INVTEXT("操作已完成。"));
}
