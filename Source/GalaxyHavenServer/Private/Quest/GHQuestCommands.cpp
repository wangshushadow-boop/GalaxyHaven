#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Inventory/GHInventoryComponent.h"

EGHResult GH::Quests::HandleQuest(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto Check = Players::CheckTransaction(C, nullptr, true);
    if (Check != EGHResult::Success) return Check;
    FGHQuestLog Quest;
    auto Wallet = C.Journal.Wallet;
    if (C.Intent.Action == EGHAction::Accept)
    {
        const auto* Bag = Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        const auto Result = Players::PlanAcceptance(C.Journal, C.Selection.Quest, Bag ? &Bag->GetSnapshot() : nullptr, &Quest);
        if (Result != EGHResult::Success) return Result;
    }
    else
    {
        Quest = C.Journal.Quest;
        const auto Result = Players::TurnIn(Quest, C.Intent.DefinitionId, Wallet);
        if (Result != EGHResult::Success) return Result;
    }
    Session.CommitQuest(MoveTemp(Quest), Wallet);
    return EGHResult::Success;
}
