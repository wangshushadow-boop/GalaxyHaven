#include "Journey/GHJourneyPlans.h"
#include <gametools/crafting/recipe.hpp>
#include <gametools/economy/trade.hpp>
#include <gametools/loot/draw.hpp>
#include <gametools/quest/progress.hpp>
#include <gametools/resource/harvest.hpp>
#include <gametools/skill/eligibility.hpp>

namespace GH::Journey
{
    using namespace GH::Inventory;
    using namespace gametools;

    TOptional<FPrice> Price(EGHAction Action)
    {
        EResource Item;
        int32 Quantity, Unit;
        switch (Action)
        {
        case EGHAction::SellMetal: Item = Metal; Quantity = -2; Unit = 10; break;
        case EGHAction::SellWood: Item = Wood; Quantity = -2; Unit = 2; break;
        case EGHAction::BuyBrick: Item = Brick; Quantity = 1; Unit = 10; break;
        case EGHAction::BuyMetal: Item = Metal; Quantity = 1; Unit = 15; break;
        default: return {};
        }
        const auto Q = economy::quote(Unit, FMath::Abs(Quantity), 0);
        if (Q.status != economy::TradeStatus::Success) return {};
        return FPrice{Item, Quantity, Quantity < 0 ? Q.seller_gets : -Q.buyer_pays};
    }

    // 所有入账入口共用同一余额边界，不允许先扣款再补偿。
    static bool Adjust(int64& Balance, int64 Delta)
    {
        if (Balance < 0 || Delta < -Balance || Delta > MAX_int64 - Balance) return false;
        Balance += Delta;
        return true;
    }

    EGHResult Exchange(EGHAction Action, FGHInventorySnapshot& Bag, int64& Balance)
    {
        const auto Offer = Price(Action);
        if (!Offer) return EGHResult::Invalid;
        int64 Candidate = Balance;
        if (!Adjust(Candidate, Offer->Coins)) return EGHResult::Funds;
        FAmounts Changes{};
        Changes[Offer->Item] = Offer->Quantity;
        if (!Bag.PlanMaterials(Changes)) return Offer->Quantity < 0 ? EGHResult::Missing : EGHResult::NoRoom;
        Balance = Candidate;
        return EGHResult::Success;
    }

    EGHResult Recipe(bool bEquipment, FGHInventorySnapshot& Bag, int32& Products)
    {
        using namespace crafting;
        if (Bag.Bag.Num() != ResourceCount) return EGHResult::Invalid;
        if (bEquipment && Bag.Layout.Has(Pack::EEntry::SurveyPack)) return EGHResult::Already;
        // 最后一项只表示独立产物，实例由格位布局创建。
        const Ingredient Boards[]{{Wood, 2}}, Gear[]{{Plank, 1}, {Metal, 1}};
        const Ingredient Result[]{{bEquipment ? uint32(ResourceCount) : uint32(Plank), 1}};
        int32 Counts[ResourceCount + 1]{};
        for (int32 I = 0; I < ResourceCount; ++I) Counts[I] = Bag.Bag[I];
        RecipeLine Lines[ResourceCount + 1]{};
        const auto Inputs = bEquipment ? std::span<const Ingredient>(Gear) : std::span<const Ingredient>(Boards);
        const auto Plan = plan_recipe(Inputs, Result, 1, Counts, Lines);
        if (Plan.status != RecipeStatus::Success) return EGHResult::Missing;
        FAmounts Changes{};
        for (int32 I = 0; I < ResourceCount; ++I) Changes[I] = -Lines[I].consume;
        if (!Bag.PlanMaterials(Changes, bEquipment)) return EGHResult::NoRoom;
        Products = Lines[Result[0].index].produce;
        return EGHResult::Success;
    }

    EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After)
    {
        const EResource Item = bWood ? Wood : Metal;
        const auto Plan = resource::plan_harvest(Remaining, bWood ? 1 : 3, 1, Bag.Limit(Item) - Bag.Quantity(Item));
        if (Plan.status == resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        if (!Bag.PlanMaterials(Changes)) return EGHResult::NoRoom;
        After = Plan.remaining_after;
        return EGHResult::Success;
    }

    EGHResult Advance(EGHAction Action, FGHJournal& State)
    {
        using namespace quest;
        const QuestState Before{Stage(State.Quest), State.Quest >= EGHQuest::Ready ? 1 : 0};
        QuestEvent Event{};
        switch (Action)
        {
        case EGHAction::Accept: Event.kind = EventKind::Accept; break;
        case EGHAction::TurnIn: Event.kind = EventKind::Claim; break;
        case EGHAction::Attack: Event = {EventKind::Progress, 1}; break;
        default: return EGHResult::Invalid;
        }
        const auto Plan = advance(1, Before, Event);
        if (Plan.status != QuestStatus::Success || Plan.next == Before)
            return State.Quest == EGHQuest::Claimed ? EGHResult::Already : EGHResult::NotReady;
        if (Plan.claim_requested && !Adjust(State.Balance, 100)) return EGHResult::Funds;
        State.Quest = EGHQuest(Plan.next.stage);
        return EGHResult::Success;
    }

    EGHResult Learn(FGHJournal& State)
    {
        const auto Plan = skill::check_learn(State.bLearned, true, 10, State.Balance);
        if (Plan.status == skill::LearnStatus::AlreadyKnown) return EGHResult::Already;
        if (Plan.status != skill::LearnStatus::Success || !Adjust(State.Balance, -Plan.debit)) return EGHResult::Funds;
        State.bLearned = true;
        return EGHResult::Success;
    }

    static constexpr uint32 Weights[]{6, 3, 1};
    uint32 TotalWeight() { return loot::total_weight(Weights).total; }
    int32 Drop(uint32 Ticket)
    {
        const auto Result = loot::select_entry(Weights, Ticket);
        return Result.status == loot::LootStatus::Success ? int32(Result.index) + 1 : 0;
    }
}
