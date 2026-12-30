#include "Quest/GHGatherCredit.h"
#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestPlans.h"
#include "Resource/GHHarvest.h"

bool GH::Quests::CanRecordHarvest(const Resource::FHarvestReceipt& Receipt)
{
    const auto* Session = Receipt.Player.FindComponentByClass<UGHPlayerSession>();
    if (!Session || !Session->IsBound() || Session->State().CanAdvance()) return true;
    // 仅临界版本需提前试算。无关材料不消耗日志，命中时按实际剩余进度检查预留。
    const auto& Journal = Session->State();
    auto Next = Journal.Quest;
    return !CreditGather(Next, Receipt.Gains, Receipt.Operation, Planet::Role(*Session->GetWorld())) ||
        Journal.CanAdvance({}, &Next);
}

void GH::Quests::OnHarvest(const Resource::FHarvestReceipt& Receipt)
{
    auto* Session = Receipt.Player.FindComponentByClass<UGHPlayerSession>();
    if (!Session || !Session->IsBound()) return;
    const auto& Journal = Session->State();
    if (Journal.Quest.Entries.IsEmpty()) return;
    auto Quest = Journal.Quest;
    if (CreditGather(Quest, Receipt.Gains, Receipt.Operation, Planet::Role(*Session->GetWorld())) &&
        ensure(Journal.CanAdvance({}, &Quest)))
        Session->CommitQuest(MoveTemp(Quest), Journal.Wallet);
}
