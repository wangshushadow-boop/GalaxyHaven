#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Quest/GHQuestPlans.h"

EGHResult GH::Quests::HandleQuest(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto& Here = C.State.GetChart().Generation.PlanetId;
    const auto Id = C.Intent.DefinitionId;
    const bool bAccept = C.Intent.Action == EGHAction::Accept;
    FGHQuestLog Quest;
    auto Wallet = C.Journal.Wallet;
    const auto Commit = [&]{ Session.CommitQuest(MoveTemp(Quest), Wallet); };
    if (bAccept ? C.Selection.Quest && C.Selection.Quest->Kind == EGHQuestKind::Freight : C.Journal.Quest.Get(Id).ReturnDue())
    {
        return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
        {
            if (bAccept) return LoadFreight(C.Journal, *C.Selection.Quest, Here, Bag, Quest);
            Quest = C.Journal.Quest;
            return ReturnFreight(Quest, Id, Here, Bag);
        }, Commit);
    }

    const auto Check = Players::CheckTransaction(C, nullptr, true);
    if (Check != EGHResult::Success) return Check;
    if (bAccept)
    {
        const auto* Bag = Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        const auto Result = Players::PlanAcceptance(C.Journal, C.Selection.Quest, Bag ? &Bag->GetSnapshot() : nullptr, &Quest);
        if (Result != EGHResult::Success) return Result;
    }
    else
    {
        Quest = C.Journal.Quest;
        const auto Result = Players::TurnIn(Quest, Id, Wallet, Here);
        if (Result != EGHResult::Success) return Result;
    }
    Commit();
    return EGHResult::Success;
}
