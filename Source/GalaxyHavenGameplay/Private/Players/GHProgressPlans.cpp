#include "Players/GHProgressPlans.h"
#include "Abilities/GHSkillCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHInventoryReservations.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"

namespace GH::Players
{
    EGHResult PlanAcceptance(const FGHJournal& Journal, const FGHQuestDefinition* Offer,
        const FGHInventorySnapshot* Bag, FGHQuestProgress* Out)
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
            if (const auto Result = CheckInventory(*Bag, Next, Journal.Order); Result != R::Success) return Result;
        }
        if (Out) *Out = MoveTemp(Next);
        return R::Success;
    }

    EGHResult TurnIn(FGHQuestProgress& Quest, FGHWallet& Wallet)
    {
        if (const auto Check = Quests::CheckClaim(Quest); Check != EGHResult::Success) return Check;
        const auto Credit = Economy::ApplyBalance(Wallet.Balance, Quest.Reward);
        if (Credit == EGHResult::Success) Quest.RecordClaim();
        return Credit;
    }

    EGHResult Learn(FGHSkillBook& Skills, FGHWallet& Wallet, const FGHSkillDefinition* Skill)
    {
        if (const auto Check = Skills.CheckLearn(Skill); Check != EGHResult::Success) return Check;
        const auto Debit = Economy::ApplyBalance(Wallet.Balance, -int64(Skill->LearnPrice));
        if (Debit == EGHResult::Success) Skills.RecordLearning(Skill->Id);
        return Debit;
    }
}
