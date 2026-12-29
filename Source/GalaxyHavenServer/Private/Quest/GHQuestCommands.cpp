#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Quest/GHQuestPlans.h"

EGHResult GH::Quests::HandleQuest(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto Check = Players::CheckTransaction(C, nullptr, true);
    if (Check != EGHResult::Success) return Check;
    auto Quest = C.Journal.Quest;
    auto Wallet = C.Journal.Wallet;
    const auto* Offer = C.Selection.Quest;
    int32 Revision = 0;
    if (Offer && Offer->Kind == EGHQuestKind::Gather)
    {
        const auto* Bag = Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag) return EGHResult::Invalid;
        Revision = Bag->GetSnapshot().Revision;
    }
    const auto Result = C.Intent.Action == EGHAction::Accept
        ? AcceptQuest(Quest, Offer, Revision) : Players::TurnIn(Quest, Wallet);
    if (Result != EGHResult::Success) return Result;
    if (!C.Journal.CanAdvance(C.Intent.Action, &Quest)) return EGHResult::JournalLimit;
    Session.CommitQuest(MoveTemp(Quest), Wallet);
    return EGHResult::Success;
}
