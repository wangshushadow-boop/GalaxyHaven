#include "Players/GHProgressPlans.h"
#include "Abilities/GHSkillCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"

namespace GH::Players
{
    EGHResult PlanAcceptance(const FGHJournal& Journal, const FGHQuestDefinition* Offer,
        const FGHInventorySnapshot* Bag, FGHQuestLog* Out)
    {
        using R = EGHResult;
        const bool bGather = Offer && Offer->Kind == EGHQuestKind::Gather;
        if (bGather && (!Bag || Bag->Revision <= 0 || Bag->Layout.Version <= 0)) return R::NotReady;
        auto Next = Journal.Quest;
        const auto Status = Quests::AcceptQuest(Next, Offer, bGather ? Bag->Revision : 0);
        if (Status != R::Success) return Status;
        if (!Journal.CanAdvance(EGHAction::Accept, &Next)) return R::JournalLimit;
        if (bGather)
        {
            const auto Result = Journal.PendingGrants(nullptr, &Next).Check(*Bag);
            if (Result != Inventory::EChange::Success) return Inventory::InventoryResult(Result);
        }
        if (Out) *Out = MoveTemp(Next);
        return R::Success;
    }

    EGHResult TurnIn(FGHQuestLog& Log, int32 Id, FGHWallet& Wallet, const FString& PlanetId)
    {
        return Quests::Claim(Log, Id, PlanetId, [&Wallet](int32 Reward)
        {
            return Economy::ApplyBalance(Wallet.Balance, Reward);
        });
    }

    EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet,
        const FGHSkillDefinition* Skill, const FGHQuestLog& Quests)
    {
        if (const auto Check = Skills.CheckLearn(Skill, Quests); Check != EGHResult::Success) return Check;
        const auto Debit = Economy::ApplyBalance(Wallet.Balance, -int64(Skill->LearnPrice));
        if (Debit == EGHResult::Success) Skills.RecordLearning(Skill->Id);
        return Debit;
    }
}
