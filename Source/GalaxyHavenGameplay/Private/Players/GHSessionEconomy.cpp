#include "Players/GHCharacterRecord.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"

// 已落库的累计时长包含本次在线时间，内存中仍由 JoinedAt 推进，不重复累加。
void UGHPlayerSession::PublishSettlement(const FGHJournal& Saved)
{
    const int64 Base = Journal.Wallet.PlayedMs;
    Journal.Wallet = Saved.Wallet;
    Journal.Wallet.PlayedMs = Base;
    Journal.WalletChanged = Saved.WalletChanged;
    Journal.Revision = Saved.Revision;
}

void UGHPlayerSession::PublishTrade(UGHInventoryComponent& Inventory, FGHCharacterRecord&& Saved)
{
    // 事务内已完成容量及预留检查。星位仓储独立于角色存档里的随身背包。
    PublishSettlement(Saved.Journal);
    auto& Current = Inventory.Snapshot;
    Current.Layout = MoveTemp(Saved.Bag.Layout);
    Current.Revision = Saved.Bag.Revision;
    GetOwner()->ForceNetUpdate();
}

FString UGHPlayerSession::TendFarm(UGHInventoryComponent& Inventory, TOptional<EGHFarmAction> Action)
{
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (!bBound || GetNetMode() != NM_DedicatedServer || Inventory.GetOwner() != GetOwner() ||
        GH::Planet::Role(*GetWorld()) != EGHPlanetRole::Home || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Manage))
        return TEXT("当前不能经营家园。");
    if (!Inventory.HasChest()) return TEXT("请先在家园建造私人箱子并存入物资。");
    if (!Journal.CanAdvance()) return TEXT("请先结清待交付工单。");

    auto Next = Journal.Production.Farm;
    auto Bag = Inventory.GetSnapshot();
    const bool bChanged = Next.Advance(Bag, Now);
    int64 Balance = Journal.Wallet.Balance;
    if (Action)
    {
        const auto Error = Next.Apply(*Action, Bag, Balance, Now);
        if (!Error.IsEmpty()) return Error;
    }
    else if (!bChanged)
    {
        // 在原本就要保存的时刻保留已工作时间，不额外消耗库存或工单版本。
        Journal.Production.Farm.Checkpoint(Now);
        return {};
    }

    if (Journal.PendingGrants().Check(Bag) != GH::Inventory::EChange::Success)
        return TEXT("请先腾出交付空间。");
    Inventory.Snapshot.Chest = MoveTemp(Bag.Chest);
    Inventory.Snapshot.Revision = Bag.Revision;
    Journal.Production.Farm = Next;
    if (Balance != Journal.Wallet.Balance) Journal.SettleBalance(Balance, PlayedMs());
    else InventoryChanged();
    GetOwner()->ForceNetUpdate();
    return {};
}
