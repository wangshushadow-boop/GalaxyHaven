#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"

EGHResult GH::Quests::HandleQuest(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto Check = Players::CheckTransaction(C, nullptr, true);
    if (Check != EGHResult::Success) return Check;
    auto Quest = C.Journal.Quest;
    auto Wallet = C.Journal.Wallet;
    const auto Result = C.Intent.Action == EGHAction::Accept
        ? AcceptQuest(Quest, C.Selection.Quest) : Players::TurnIn(Quest, Wallet);
    if (Result == EGHResult::Success) Session.CommitQuest(MoveTemp(Quest), Wallet);
    return Result;
}
