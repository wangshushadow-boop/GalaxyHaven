#include "Production/GHProductionPlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourneyCatalog.h"
#include <gametools/crafting/order.hpp>
#include <gametools/crafting/recipe.hpp>

namespace GH::Production
{
    using namespace GH::Inventory;
    using namespace gametools;

    // 网络编号和规则库枚举分别维护，开工、完工、失厂与领取共用这一份对应关系。
    using crafting::OrderStage;
    struct FOrderStage
    {
        EGHOrder Game;
        OrderStage Rule;
    };
    static constexpr FOrderStage OrderStages[] = {
        {EGHOrder::Idle, OrderStage::Idle},
        {EGHOrder::Running, OrderStage::Running},
        {EGHOrder::Ready, OrderStage::Ready},
        {EGHOrder::Refund, OrderStage::Refund},
        {EGHOrder::Collected, OrderStage::Collected}
    };

    static TOptional<OrderStage> ToRuleStage(EGHOrder Stage)
    {
        for (const auto& Pair : OrderStages)
            if (Pair.Game == Stage) return Pair.Rule;
        return {};
    }

    static TOptional<EGHOrder> ToOrderStage(OrderStage Stage)
    {
        for (const auto& Pair : OrderStages)
            if (Pair.Rule == Stage) return Pair.Game;
        return {};
    }

    bool CanStartOrder(EGHOrder Stage)
    {
        const auto Rule = ToRuleStage(Stage);
        return Rule && crafting::can_start_order(*Rule);
    }

    bool CanCollectOrder(EGHOrder Stage)
    {
        const auto Rule = ToRuleStage(Stage);
        return Rule && crafting::can_collect_order(*Rule);
    }

    int32 ReservedRevisions(EGHOrder Stage, bool bHasMill, TOptional<EGHAction> Action)
    {
        // 完工、领取和可能的失厂各留一次写入，其他操作不能占用。
        const bool bRunning = Action == EGHAction::StartRecipe || Stage == EGHOrder::Running;
        const bool bPending = Action != EGHAction::Collect && (bRunning || CanCollectOrder(Stage));
        return int32(bRunning) + int32(bPending) + int32(bHasMill || Action == EGHAction::BuildMill);
    }

    bool OrderFits(const FGHProductionOrder& Order, int32 Item, int32 Limit)
    {
        const auto Rule = ToRuleStage(Order.Stage);
        return Rule && crafting::fits_order_capacity(*Rule, Order.Consumed(Item), Order.Produced(Item), Limit);
    }

    EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable)
    {
        const auto Rule = ToRuleStage(Stage);
        if (!Rule) return Stage;
        return ToOrderStage(crafting::finish_order(*Rule, bFacilityAvailable)).Get(Stage);
    }

    // 最后一项代表独立产物。勘探背包由格位布局创建，设施由专服提交时放置。
    struct FRecipePlan
    {
        int32 Counts[ResourceCount + 1]{};
        crafting::RecipeLine Lines[ResourceCount + 1]{};
        FAmounts Deltas{};
    };

    static EGHResult PlanRecipe(const FGHJourneyDefinition& Line, const FGHInventorySnapshot& Bag,
        const UWorld* World, FRecipePlan& Plan)
    {
        using namespace crafting;
        const auto Materials = Bag.Layout.Materials();
        if (!Materials || Line.Inputs.Num() > ResourceCount) return EGHResult::Invalid;
        if (Line.Kind == EGHJourneyKind::Craft && Bag.Layout.Has(Pack::EEntry::SurveyPack)) return EGHResult::Already;
        Ingredient Inputs[ResourceCount]{};
        int32 Size = 0;
        for (const auto& Input : Line.Inputs)
        {
            // 最后一个索引仅供独立产物使用，不能当作可扣除的原料。
            if (Input.Item >= ResourceCount) return EGHResult::Invalid;
            Inputs[Size++] = {Input.Item, Input.Quantity.Get(World)};
        }
        const uint32 Product = Line.Kind == EGHJourneyKind::Work ? uint32(Line.Item) : uint32(ResourceCount);
        const Ingredient Result[]{{Product, Line.Quantity.Get(World)}};
        for (int32 I = 0; I < ResourceCount; ++I) Plan.Counts[I] = (*Materials)[I];
        const auto Status = plan_recipe({Inputs, size_t(Size)}, Result, 1, Plan.Counts, Plan.Lines).status;
        if (Status == RecipeStatus::InsufficientMaterials) return EGHResult::Missing;
        if (Status != RecipeStatus::Success) return EGHResult::Invalid;
        for (int32 I = 0; I < ResourceCount; ++I) Plan.Deltas[I] = -Plan.Lines[I].consume;
        return EGHResult::Success;
    }

    EGHResult Recipe(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, const UWorld* World)
    {
        if (!Line || (Line->Kind != EGHJourneyKind::Craft && Line->Kind != EGHJourneyKind::Facility))
            return EGHResult::Invalid;
        FRecipePlan Plan;
        if (const auto Result = PlanRecipe(*Line, Bag, World, Plan); Result != EGHResult::Success) return Result;
        const auto Grant = Line->Kind == EGHJourneyKind::Craft ? EGrant::SurveyPack : EGrant::Materials;
        return InventoryResult(Bag.PlanMaterials(Plan.Deltas, Grant));
    }

    EGHResult StartOrder(const FGHJourneyDefinition* Line, int32 FacilityId, FGHInventorySnapshot& Bag,
        FGHProductionOrder& Order, const UWorld* World)
    {
        using namespace crafting;
        const auto Rule = ToRuleStage(Order.Stage);
        if (!Rule) return EGHResult::Invalid;
        if (!can_start_order(*Rule)) return EGHResult::Busy;
        if (!Line || Line->Kind != EGHJourneyKind::Work || Line->Item >= ResourceCount ||
            (Line->FacilityId && Line->FacilityId != FacilityId)) return EGHResult::Invalid;
        FRecipePlan Plan;
        if (const auto Result = PlanRecipe(*Line, Bag, World, Plan); Result != EGHResult::Success) return Result;
        FAmounts Limits, Consumed, Produced;
        for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Bag.Limit(I);
        const auto Start = plan_order_start(*Rule, {Plan.Lines, ResourceCount},
            {Plan.Counts, ResourceCount}, Limits, Consumed, Produced);
        if (Start.status == OrderStatus::NoCapacity) return EGHResult::NoRoom;
        const auto Next = ToOrderStage(Start.next);
        if (Start.status != OrderStatus::Success || !Next) return EGHResult::Invalid;
        const auto Paid = InventoryResult(Bag.PlanMaterials(Plan.Deltas));
        if (Paid != EGHResult::Success) return Paid;
        Order.Stage = *Next;
        Order.FacilityId = FacilityId;
        Order.DurationMs = Line->DurationMs.Get(World);
        Order.DefinitionId = Line->Id;
        Order.Inputs = TArray<int32>(Consumed.data(), ResourceCount);
        Order.Outputs = TArray<int32>(Produced.data(), ResourceCount);
        return EGHResult::Success;
    }

    EGHResult CollectOrder(FGHProductionOrder& Order, FGHInventorySnapshot& Bag)
    {
        using namespace crafting;
        const auto Rule = ToRuleStage(Order.Stage);
        if (!Rule) return EGHResult::Invalid;
        FAmounts Delta;
        const auto Plan = plan_collection(*Rule,
            {Order.Inputs.GetData(), size_t(Order.Inputs.Num())},
            {Order.Outputs.GetData(), size_t(Order.Outputs.Num())}, Delta);
        if (Plan.status == OrderStatus::InvalidTransition) return EGHResult::NotReady;
        const auto Next = ToOrderStage(Plan.next);
        if (Plan.status != OrderStatus::Success || !Next) return EGHResult::Invalid;
        const auto Received = InventoryResult(Bag.PlanMaterials(Delta, EGrant::Delivery));
        if (Received != EGHResult::Success) return Received;
        Order.Stage = *Next;
        Order.EndTime = 0;
        return EGHResult::Success;
    }
}
