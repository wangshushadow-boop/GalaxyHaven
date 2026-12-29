#include "Production/GHProductionPlans.h"
#include "Production/GHOrderRules.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Data/GHOfferCatalog.h"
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

    int64 ReservedRevisions(const FGHProductionState& Production, TOptional<EGHAction> Action)
    {
        // 正在加工要留完工和领取两次写入，尚存的每个私人设施还要保留失厂通知。
        int64 Reserved = Production.AwayFacilities;
        for (const auto& Place : Production.Places) Reserved += int32(Place.Id && !Place.bLost);
        Production.ForEachOrder([&](const auto& Order)
        {
            Reserved += Order.Stage == EGHOrder::Running ? 2 : int32(CanCollectOrder(Order.Stage));
        });
        if (Action == EGHAction::StartRecipe) return Reserved + 2;
        if (Action == EGHAction::BuildMill) return Reserved + 1;
        return Reserved - int32(Action == EGHAction::Collect && Reserved > 0);
    }

    bool OrderFits(const FGHProductionOrder& Order, int32 Item, int32 Limit)
    {
        const auto Rule = ToRuleStage(Order.Stage);
        return Rule && crafting::fits_order_capacity(*Rule, Order.Consumed(Item), Order.Produced(Item), Limit);
    }

    void ReserveOrder(FGHInventoryReservation& Pending, const FGHProductionOrder& Order)
    {
        // 个人设施加工中可能失厂，成品和退料互斥。
        if (CanStartOrder(Order.Stage)) return;
        auto& Batch = Pending.Orders.AddDefaulted_GetRef();
        if (Order.Stage == EGHOrder::Running || Order.Stage == EGHOrder::Ready) Batch.Delivery = Order.Outputs;
        if (Order.Stage == EGHOrder::Refund || (Order.Stage == EGHOrder::Running && Order.FacilityId))
            Batch.Alternative = Order.Inputs;
    }

    EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable)
    {
        const auto Rule = ToRuleStage(Stage);
        if (!Rule) return Stage;
        return ToOrderStage(crafting::finish_order(*Rule, bFacilityAvailable)).Get(Stage);
    }

    // 工单产物和原料共用材料索引。末位供独立产物计数，装备另存物品编号，设施由专服放置。
    struct FRecipePlan
    {
        int32 Counts[ResourceCount + 1]{};
        crafting::RecipeLine Lines[ResourceCount + 1]{};
        FAmounts Deltas{};
        Pack::EEntry Equipment = Pack::EEntry::Empty;
    };

    static EGHResult PlanRecipe(const FGHOffer& Line, const FGHInventorySnapshot& Bag,
        const UWorld* World, FRecipePlan& Plan)
    {
        using namespace crafting;
        const auto Materials = Bag.Layout.Materials();
        const int32 Count = MaterialCount();
        if (!Materials || Line.Inputs.Num() > Count) return EGHResult::Invalid;
        const int32 Quantity = Line.Quantity.Get(World);
        uint8 Product = ResourceCount;
        if (Line.Kind == EGHOfferKind::Work)
        {
            Product = Line.Material();
            if (Product >= Count) return EGHResult::Invalid;
        }
        else if (Line.Kind == EGHOfferKind::Craft)
        {
            const auto* Item = Line.EquipmentProduct();
            if (Quantity != 1 || !Item) return EGHResult::Invalid;
            Plan.Equipment = Item->Entry;
            if (Bag.Layout.Has(Plan.Equipment)) return EGHResult::Already;
        }
        else if (Line.ProductId != INDEX_NONE || Quantity != 1) return EGHResult::Invalid;
        Ingredient Inputs[ResourceCount]{};
        int32 Size = 0;
        for (const auto& Input : Line.Inputs)
        {
            // 最后一个索引仅供独立产物使用，不能当作可扣除的原料。
            if (Input.Item >= Count) return EGHResult::Invalid;
            Inputs[Size++] = {Input.Item, Input.Quantity.Get(World)};
        }
        const Ingredient Result[]{{Product, Quantity}};
        for (int32 I = 0; I < ResourceCount; ++I) Plan.Counts[I] = (*Materials)[I];
        const auto Status = plan_recipe({Inputs, size_t(Size)}, Result, 1, Plan.Counts, Plan.Lines).status;
        if (Status == RecipeStatus::InsufficientMaterials) return EGHResult::Missing;
        if (Status != RecipeStatus::Success) return EGHResult::Invalid;
        for (int32 I = 0; I < ResourceCount; ++I) Plan.Deltas[I] = -Plan.Lines[I].consume;
        return EGHResult::Success;
    }

    EGHResult Recipe(const FGHOffer* Line, FGHInventorySnapshot& Bag, const UWorld* World)
    {
        if (!Line || (Line->Kind != EGHOfferKind::Craft && Line->Kind != EGHOfferKind::Facility))
            return EGHResult::Invalid;
        FRecipePlan Plan;
        if (const auto Result = PlanRecipe(*Line, Bag, World, Plan); Result != EGHResult::Success) return Result;
        return InventoryResult(Bag.PlanMaterials(Plan.Deltas, EGrant::Materials, Plan.Equipment));
    }

    EGHResult PlanOrder(EGHAction Action, const FGHOffer* Line, int32 FacilityId, FGHInventorySnapshot& Bag,
        FGHProductionOrder& Order, const UWorld* World)
    {
        if (Action == EGHAction::StartRecipe) return StartOrder(Line, FacilityId, Bag, Order, World);
        // 完工或退料只使用开工时的快照，改价、失厂不重新解析配方。
        if (Action == EGHAction::Collect) return CollectOrder(Order, Bag);
        return EGHResult::Invalid;
    }

    EGHResult StartOrder(const FGHOffer* Line, int32 FacilityId, FGHInventorySnapshot& Bag,
        FGHProductionOrder& Order, const UWorld* World)
    {
        using namespace crafting;
        const auto Rule = ToRuleStage(Order.Stage);
        if (!Rule) return EGHResult::Invalid;
        if (!can_start_order(*Rule) || Order.Id == MAX_int32) return EGHResult::Busy;
        if (!Line || Line->Kind != EGHOfferKind::Work ||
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
        // 平时直接在调用方候选上扣料。只有临近耗尽时，扣料后才可能因无法交付而撤回。
        TOptional<FGHInventorySnapshot> Pending;
        if (Bag.NeedsDeliveryCheckAfterWrite()) Pending = Bag;
        const auto Paid = InventoryResult((Pending ? *Pending : Bag).PlanMaterials(Plan.Deltas));
        if (Paid != EGHResult::Success) return Paid;
        FGHProductionOrder Job;
        Job.Id = Order.Id + 1;
        Job.Stage = *Next;
        Job.FacilityId = FacilityId;
        Job.DurationMs = Line->DurationMs.Get(World);
        Job.DefinitionId = Line->Id;
        Job.Inputs = TArray<int32>(Consumed.data(), MaterialCount());
        Job.Outputs = TArray<int32>(Produced.data(), MaterialCount());
        if (Pending)
        {
            FGHInventoryReservation Grants;
            ReserveOrder(Grants, Job);
            if (Grants.Check(*Pending) != EChange::Success) return EGHResult::DeliveryBlocked;
            Bag = MoveTemp(*Pending);
        }
        Order = MoveTemp(Job);
        return EGHResult::Success;
    }

    EGHResult CollectOrder(FGHProductionOrder& Order, FGHInventorySnapshot& Bag)
    {
        using namespace crafting;
        const auto Rule = ToRuleStage(Order.Stage);
        if (!Rule) return EGHResult::Invalid;
        FAmounts Delta{};
        const auto Plan = plan_collection(*Rule,
            {Order.Inputs.GetData(), size_t(Order.Inputs.Num())},
            {Order.Outputs.GetData(), size_t(Order.Outputs.Num())}, {Delta.data(), size_t(MaterialCount())});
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
