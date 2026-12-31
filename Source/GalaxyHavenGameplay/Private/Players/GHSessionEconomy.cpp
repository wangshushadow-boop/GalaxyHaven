#include "Players/GHCharacterRecord.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"

// 已落库的累计时长包含本次在线时间，内存中仍由 JoinedAt 推进，不重复累加。
void UGHPlayerSession::PublishSettlement(const FGHJournal& Saved)
{
    const int64 Base = Journal.Wallet.PlayedMs;
    Journal.Ship = Saved.Ship;
    Journal.Wallet = Saved.Wallet;
    Journal.Wallet.PlayedMs = Base;
    Journal.WalletChanged = Saved.WalletChanged;
    Journal.Revision = Saved.Revision;
}

bool UGHPlayerSession::BurnFuel(int32 Amount)
{
    if (!bBound || GetNetMode() != NM_DedicatedServer || !FGHCharacterRecord::Write.IsBound() || !Journal.CanAdvance() ||
        !Journal.Ship.bOwned || Amount <= 0 || Amount > Journal.Ship.Fuel) return false;
    const auto* Inventory = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    auto Next = Journal;
    Next.Ship.Fuel -= Amount;
    ++Next.Revision;
    if (!Inventory || !GH::Players::SaveCandidate(GetOwner(), Inventory->GetSnapshot(), Next)) return false;
    PublishSettlement(Next);
    return true;
}

// 仅换掉已提交的待领物资。保留本地尚未发奖的战斗凭据与去重序号。
void UGHPlayerSession::PublishRewards(FGHCharacterRecord& Saved)
{
    Rewards.Drops = MoveTemp(Saved.Drops);
    Rewards.HeadIndex = 0;
    Rewards.Refresh(Journal.Loot);
    Journal.LootChanged = Saved.Journal.LootChanged;
}

// 同一时刻先用旧库存结清到期批次，再存取，最后才允许新原料或腾出的空间触发复工。
EGHResult UGHPlayerSession::CommitTransfer(UGHInventoryComponent& Inventory,
    TFunctionRef<EGHResult(FGHInventorySnapshot&)> Transfer)
{
    if (!bBound || GetNetMode() != NM_DedicatedServer || Inventory.GetOwner() != GetOwner()) return EGHResult::NotReady;
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (!GH::Home::Allowed(*GetOwner(), EGHHomeRight::Manage)) return EGHResult::Blocked;
    const auto& Current = Inventory.GetSnapshot();
    auto Bag = Current;
    auto Next = Journal.Production.Farm;
    TArray<FGHFarmEvent> Events;
    bool bChanged = false;
    if (Next.NeedsAdvance(Now))
    {
        bChanged = Next.Advance(Bag, Now, &Events);
        // 撤回补料后，复工请求可以结清而不产生新批次。
        if (Next.NeedsAdvance(Now)) return EGHResult::Blocked;
    }
    if (const auto Result = Transfer(Bag); Result != EGHResult::Success) return Result;
    Next.Checkpoint(Now, Bag.MaterialLimit);
    if (Next.bHired && Now >= Next.ChangedAt) bChanged |= Next.Advance(Bag, Now, &Events);
    if (bChanged && !Journal.CanAdvance()) return EGHResult::JournalLimit;

    return Inventory.CommitSnapshot(MoveTemp(Bag), Current.Revision, Current.Layout.Version, [&]
    {
        Journal.Production.Farm = Next;
        if (bChanged)
        {
            PendingFarmEvents.Append(MoveTemp(Events));
            InventoryChanged();
        }
        bFarmRetry = false;
    });
}

// 登录和容量变动需要尝试复工。平时仅在批次到期时才复制库存试算。
void UGHPlayerSession::AdvanceFarm(UGHInventoryComponent& Inventory, bool bStockChanged)
{
    auto& Farm = Journal.Production.Farm;
    if (!bBound || Farm.Empty() || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Manage)) return;
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    const bool bClockBehind = Now < Farm.ChangedAt;
    if (bClockBehind && !bStockChanged) return;
    if (bClockBehind || (!bStockChanged && !bFarmRetry && !Farm.NeedsAdvance(Now)))
    {
        Farm.Checkpoint(Now, Inventory.GetSnapshot().MaterialLimit);
        return;
    }
    // 复工被交付预留阻止时可能没有下一批到期，保留重试信号直到结算成功。
    const FString Error = TendFarm(Inventory, {}, Now);
    if (!Error.IsEmpty() && !bFarmRetry)
        UE_LOG(LogTemp, Warning, TEXT("农场保留原批次，等待下次结算：%s"), *Error);
    bFarmRetry = !Error.IsEmpty();
}

FString UGHPlayerSession::TendFarm(UGHInventoryComponent& Inventory, TOptional<EGHFarmAction> Action, int64 Now)
{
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
    else
    {
        if (Bag.Revision <= 0 || Bag.Revision >= GH::Inventory::LastRegularVersion)
            return TEXT("库存版本已用尽。");
        if (!Next.Advance(Bag, Now, &Events))
        {
            if (Next.NeedsAdvance(Now)) return TEXT("未能结算到期批次。");
            Next.Checkpoint(Now, Bag.MaterialLimit);
            Farm = Next;
            return {};
        }
        ++Bag.Revision;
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
