#include "Journey/GHJourneyPlans.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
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

    using P = EGHParam;
    static int32 Value(const UWorld* World, P Id) { return int32(Debug::Read(World,Id)); }

    FString Validate(TConstArrayView<double> Values, P First, UWorld* World)
    {
        if (First >= P::LootOne && First <= P::LootThree &&
            Values[uint16(P::LootOne)] + Values[uint16(P::LootTwo)] + Values[uint16(P::LootThree)] == 0)
            return TEXT("至少一项掉落权重须大于零");
        if (!World || (First != P::WoodLimit && First != P::MaterialLimit)) return {};
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            if (!It->IsValid()) continue;
            if (const auto* Component = It->Get()->FindComponentByClass<UGHInventoryComponent>())
            {
                const auto& Stock = Component->GetSnapshot();
                if (Stock.Revision == MAX_int32) return TEXT("库存版本已用尽");
                for (int32 Item=0; Item<ResourceCount; ++Item)
                {
                    if (Stock.bFreeTerrain && Item >= Soil && Item <= CopperOre) continue;
                    const double Limit = Values[uint16(Item == Wood ? P::WoodLimit : P::MaterialLimit)];
                    if (Stock.Quantity(Item) > Limit || Stock.Quantity(Item,false) > Limit)
                        return TEXT("新上限低于现有背包或箱子数量，请先整理物品");
                }
            }
            if (const auto* Session = It->Get()->FindComponentByClass<UGHJourney>())
            {
                const auto& State = Session->State();
                if ((State.Order == EGHOrder::Running || State.Order == EGHOrder::Refund) &&
                    State.OrderWood > Values[uint16(P::WoodLimit)]) return TEXT("容量无法容纳待退款木材");
                if ((State.Order == EGHOrder::Running || State.Order == EGHOrder::Ready) &&
                    State.OrderPlanks > Values[uint16(P::MaterialLimit)]) return TEXT("容量无法容纳工单成品");
            }
        }
        return {};
    }

    int64 QuoteVersion(EGHAction Action, const UWorld* World)
    {
        // 每类报价只检查自身领域版本。取消、松键和已开工单不依赖当前价格。
        if (!Debug::Enabled() || !World) return RulesVersion;
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        if (!Store) return RulesVersion;
        P Id;
        switch (Action)
        {
        case EGHAction::SellMetal: case EGHAction::SellWood:
        case EGHAction::BuyBrick: case EGHAction::BuyMetal: Id = P::BuyMetalPrice; break;
        case EGHAction::Craft: case EGHAction::BuildMill: case EGHAction::Start: Id = P::OrderWood; break;
        case EGHAction::Learn: Id = P::LearnPrice; break;
        case EGHAction::Accept: Id = P::QuestReward; break;
        default: return RulesVersion;
        }
        return int64(RulesVersion) + Store->Revision(Id);
    }

    TOptional<FPrice> Price(EGHAction Action, const UWorld* World)
    {
        EResource Item;
        int32 Quantity, Unit;
        switch (Action)
        {
        case EGHAction::SellMetal: Item = Metal; Quantity = -Value(World,P::SellMetalCount); Unit = Value(World,P::SellMetalPrice); break;
        case EGHAction::SellWood: Item = Wood; Quantity = -Value(World,P::SellWoodCount); Unit = Value(World,P::SellWoodPrice); break;
        case EGHAction::BuyBrick: Item = Brick; Quantity = 1; Unit = Value(World,P::BuyBrickPrice); break;
        case EGHAction::BuyMetal: Item = Metal; Quantity = 1; Unit = Value(World,P::BuyMetalPrice); break;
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

    EGHResult Exchange(EGHAction Action, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World)
    {
        const auto Offer = Price(Action,World);
        if (!Offer) return EGHResult::Invalid;
        int64 Candidate = Balance;
        if (!Adjust(Candidate, Offer->Coins)) return EGHResult::Funds;
        FAmounts Changes{};
        Changes[Offer->Item] = Offer->Quantity;
        if (!Bag.PlanMaterials(Changes)) return Offer->Quantity < 0 ? EGHResult::Missing : EGHResult::NoRoom;
        Balance = Candidate;
        return EGHResult::Success;
    }

    EGHResult Recipe(bool bEquipment, FGHInventorySnapshot& Bag, int32& Products, const UWorld* World)
    {
        using namespace crafting;
        if (Bag.Bag.Num() != ResourceCount) return EGHResult::Invalid;
        if (bEquipment && Bag.Layout.Has(Pack::EEntry::SurveyPack)) return EGHResult::Already;
        // 最后一项只表示独立产物，实例由格位布局创建。
        const Ingredient Boards[]{{Wood,Value(World,P::OrderWood)}};
        const Ingredient Gear[]{{Plank,Value(World,P::GearPlank)}, {Metal,Value(World,P::GearMetal)}};
        const int32 Quantity = bEquipment ? 1 : Value(World,P::OrderPlanks);
        if (!bEquipment && Quantity > Bag.Limit(Plank)) return EGHResult::NoRoom;
        const Ingredient Result[]{{bEquipment ? uint32(ResourceCount) : uint32(Plank), Quantity}};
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

    EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After, const UWorld* World)
    {
        const EResource Item = bWood ? Wood : Metal;
        const auto Plan = resource::plan_harvest(Remaining, Value(World,bWood ? P::WoodYield : P::MetalYield),
            1, Bag.Limit(Item) - Bag.Quantity(Item));
        if (Plan.status == resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        if (!Bag.PlanMaterials(Changes)) return EGHResult::NoRoom;
        After = Plan.remaining_after;
        return EGHResult::Success;
    }

    EGHResult Advance(EGHAction Action, FGHJournal& State, const UWorld* World)
    {
        using namespace quest;
        const int32 Target = Action == EGHAction::Accept ? Value(World,P::QuestTarget) : State.QuestTarget;
        const QuestState Before{Stage(State.Quest), State.Quest >= EGHQuest::Ready ? State.QuestTarget : State.QuestProgress};
        QuestEvent Event{};
        switch (Action)
        {
        case EGHAction::Accept: Event.kind = EventKind::Accept; break;
        case EGHAction::TurnIn: Event.kind = EventKind::Claim; break;
        case EGHAction::Attack: Event = {EventKind::Progress, 1}; break;
        default: return EGHResult::Invalid;
        }
        const auto Plan = advance(Target, Before, Event);
        if (Plan.status != QuestStatus::Success || Plan.next == Before)
            return State.Quest == EGHQuest::Claimed ? EGHResult::Already : EGHResult::NotReady;
        if (Plan.claim_requested && !Adjust(State.Balance, State.QuestReward)) return EGHResult::Funds;
        if (Action == EGHAction::Accept)
        {
            State.QuestTarget = Target;
            State.QuestReward = Value(World,P::QuestReward);
        }
        State.QuestProgress = Plan.next.current;
        State.Quest = EGHQuest(Plan.next.stage);
        return EGHResult::Success;
    }

    EGHResult Learn(FGHJournal& State, const UWorld* World)
    {
        const auto Plan = skill::check_learn(State.bLearned, true, Value(World,P::LearnPrice), State.Balance);
        if (Plan.status == skill::LearnStatus::AlreadyKnown) return EGHResult::Already;
        if (Plan.status != skill::LearnStatus::Success || !Adjust(State.Balance, -Plan.debit)) return EGHResult::Funds;
        State.bLearned = true;
        return EGHResult::Success;
    }

    static std::array<uint32,3> Weights(const UWorld* World)
    {
        return {uint32(Value(World,P::LootOne)),uint32(Value(World,P::LootTwo)),uint32(Value(World,P::LootThree))};
    }
    uint32 TotalWeight(const UWorld* World) { return loot::total_weight(Weights(World)).total; }
    int32 Drop(uint32 Ticket, const UWorld* World)
    {
        const auto Result = loot::select_entry(Weights(World), Ticket);
        return Result.status == loot::LootStatus::Success ? int32(Result.index) + 1 : 0;
    }
}
