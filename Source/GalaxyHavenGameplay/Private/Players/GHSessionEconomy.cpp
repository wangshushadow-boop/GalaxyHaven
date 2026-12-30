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

// 仅换掉已提交的待领物资。保留本地尚未发奖的战斗凭据与去重序号。
void UGHPlayerSession::PublishRewards(FGHCharacterRecord& Saved)
{
    Rewards.Drops = MoveTemp(Saved.Drops);
    Rewards.HeadIndex = 0;
    Rewards.Refresh(Journal.Loot);
    Journal.LootChanged = Saved.Journal.LootChanged;
}

// 登录、存取和容量变动需要尝试复工。平时仅在批次到期时才复制库存试算。
void UGHPlayerSession::AdvanceFarm(UGHInventoryComponent& Inventory, bool bStockChanged)
{
    auto& Farm = Journal.Production.Farm;
    if (!bBound || Farm.Empty() || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Manage)) return;
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (!bStockChanged && !bFarmRetry && !Farm.NeedsAdvance(Now))
    {
        Farm.Checkpoint(Now);
        return;
    }
    // 复工被交付预留阻止时可能没有下一批到期，保留重试信号直到结算成功。
    const FString Error = TendFarm(Inventory, {});
    if (!Error.IsEmpty() && !bFarmRetry)
        UE_LOG(LogTemp, Warning, TEXT("农场保留原批次，等待下次结算：%s"), *Error);
    bFarmRetry = !Error.IsEmpty();
}

FString UGHPlayerSession::TendFarm(UGHInventoryComponent& Inventory, TOptional<EGHFarmAction> Action)
{
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (!bBound || GetNetMode() != NM_DedicatedServer || Inventory.GetOwner() != GetOwner() ||
        GH::Planet::Role(*GetWorld()) != EGHPlanetRole::Home || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Manage))
        return TEXT("当前不能经营家园。");
    if (!Inventory.HasChest()) return TEXT("请先在家园建造私人箱子并存入物资。");
    if (!Journal.CanAdvance()) return TEXT("请先结清待交付工单。");

    auto& Farm = Journal.Production.Farm;
    auto Next = Farm;
    const auto& Current = Inventory.GetSnapshot();
    auto Bag = Current;
    TArray<FGHFarmEvent> Events;
    int64 Balance = Journal.Wallet.Balance;
    if (Action)
    {
        const auto Error = Next.Apply(*Action, Bag, Balance, Now, &Events);
        if (!Error.IsEmpty()) return Error;
    }
    else if (!Next.Advance(Bag, Now, &Events))
    {
        if (Next.NeedsAdvance(Now)) return TEXT("未能结算到期批次。");
        Farm.MaterialLimit = Next.MaterialLimit;
        Farm.Checkpoint(Now);
        return {};
    }

    const auto Result = Inventory.CommitSnapshot(MoveTemp(Bag), Current.Revision, Current.Layout.Version, [&]
    {
        Farm = Next;
        PendingFarmEvents.Append(MoveTemp(Events));
        if (Balance != Journal.Wallet.Balance) Journal.SettleBalance(Balance, PlayedMs());
        else InventoryChanged();
    }, GH::Inventory::EGrant::Chest);
    if (Result != EGHResult::Success) return TEXT("请检查库存版本和交付预留后重试。");
    return {};
}
