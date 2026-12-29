#include "Quest/GHGatherCredit.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"
#include "Resource/GHHarvest.h"

void GH::Quests::OnHarvest(const Resource::FHarvestReceipt& Receipt)
{
    auto* Session = Receipt.Player.FindComponentByClass<UGHPlayerSession>();
    if (!Session || !Session->IsBound()) return;
    const auto& Journal = Session->State();
    if (Journal.Quest.Stage != EGHQuest::Active || Journal.Quest.Kind != EGHQuestKind::Gather ||
        !Journal.CanAdvance()) return;
    auto Quest = Journal.Quest;
    if (CreditGather(Quest, Receipt.Gains, Receipt.Operation))
        Session->CommitQuest(MoveTemp(Quest), Journal.Wallet);
}
