#include "Players/GHPlayerSession.h"
#include "Inventory/GHInventoryComponent.h"
#include "Economy/GHTradePlans.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Quest/GHQuestPlans.h"
#include "Production/GHOrderRules.h"

FGHInventoryReservation FGHJournal::PendingGrants(const FGHWorkplace* Candidate, const FGHQuestLog* NextQuest) const
{
    FGHInventoryReservation Result;
    Result.Gather = (NextQuest ? *NextQuest : Quest).GatherNeeds();
    Production.ForEachOrder([&](const auto& Order){ GH::Production::ReserveOrder(Result, Order); }, Candidate);
    return Result;
}

EGHResult FGHJournal::PlanSettlement(FGHInventorySnapshot& Bag, int64 Coins, const GH::Inventory::FAmounts& Materials,
    int64& Balance) const
{
    using namespace GH::Inventory;
    Balance = Wallet.Balance;
    if (GH::Economy::ApplyBalance(Balance, Coins) != EGHResult::Success) return EGHResult::Funds;
    return Materials == FAmounts{} ? EGHResult::Success : InventoryResult(PendingGrants().PlanMaterials(Bag, Materials));
}

UGHInventoryComponent* UGHPlayerSession::BindInventory()
{
    auto* Bag = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    if (!Bag) return nullptr;
    Bag->Reservations.BindWeakLambda(this, [this]{ return Journal.PendingGrants(); });
    if (GetOwner()->HasAuthority())
    {
        Bag->CommitHarvest.BindUObject(this, &UGHPlayerSession::CommitHarvest);
        Bag->CommitTransfer.BindUObject(this, &UGHPlayerSession::CommitTransfer);
        Bag->SyncStock.BindWeakLambda(this, [this, Bag](bool bChanged){ AdvanceFarm(*Bag, bChanged); });
    }
    return Bag;
}

EGHResult UGHPlayerSession::CommitHarvest(const FGHInventorySnapshot& Before, const FGHInventorySnapshot& Next)
{
    if (!bBound || GetNetMode() != NM_DedicatedServer) return EGHResult::NotReady;
    // 进度只认可本次库存实增，直接使用候选库存版本去重。
    auto Candidate = Journal;
    if (!Candidate.Quest.Entries.IsEmpty())
    {
        const auto Initial = Before.Layout.Materials();
        auto Gains = Next.Layout.Materials();
        if (!Initial || !Gains) return EGHResult::Invalid;
        for (int32 I = 0; I < GH::Inventory::MaterialCount(); ++I) (*Gains)[I] -= (*Initial)[I];
        if (GH::Quests::CreditGather(Candidate.Quest, *Gains, Next.Revision, GH::Planet::Role(*GetWorld())))
        {
            if (!Candidate.CanAdvance()) return EGHResult::JournalLimit;
            Candidate.QuestChanged = ++Candidate.Revision;
        }
    }
    // 公共资源先持久化收益。家园在施工完成后把地形、物品和进度一起提交。
    if (GH::Planet::Role(*GetWorld()) != EGHPlanetRole::Home &&
        !GH::Players::SaveCandidate(GetOwner(), Next, Candidate)) return EGHResult::Blocked;
    Journal = MoveTemp(Candidate);
    return EGHResult::Success;
}
