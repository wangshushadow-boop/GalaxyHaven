#include "Production/GHProductionPlans.h"
#include "Production/GHOrderRules.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Quest/GHQuestProgress.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Data/GHOfferCatalog.h"
#include <gametools/crafting/order.hpp>
#include <gametools/crafting/recipe.hpp>

namespace GH::Production
{
    using namespace GH::Inventory;
    using namespace gametools;

    // 网络枚举不引入工具库头。逐项校对编号，防止任一侧重排后悄悄误读阶段。
    using crafting::OrderStage;
    static_assert(uint8(EGHOrder::Idle) == uint8(OrderStage::Idle) &&
        uint8(EGHOrder::Running) == uint8(OrderStage::Running) &&
        uint8(EGHOrder::Ready) == uint8(OrderStage::Ready) &&
        uint8(EGHOrder::Refund) == uint8(OrderStage::Refund) &&
        uint8(EGHOrder::Collected) == uint8(OrderStage::Collected));

    int32 WorkDurationMs(int32 BaseMs, const FGHQuestLog& Quests)
    {
        return FMath::Max(10, Quests.ReducedByProficiency(EGHQuestKind::Craft, BaseMs));
    }

    bool IsOrderIdle(EGHOrder Stage)
    {
        return crafting::can_start_order(OrderStage(Stage));
    }

    bool CanCollectOrder(EGHOrder Stage)
    {
        return crafting::can_collect_order(OrderStage(Stage));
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
        return crafting::fits_order_capacity(OrderStage(Order.Stage), Order.Consumed(Item), Order.Produced(Item), Limit);
    }

    void ReserveOrder(FGHInventoryReservation& Pending, const FGHProductionOrder& Order)
    {
        // 私人设施失稳或家园回收都可能退料，同一工单只交付一次。
        if (IsOrderIdle(Order.Stage)) return;
        const auto Delivery = crafting::order_delivery(OrderStage(Order.Stage), Order.Refundable());
        auto& Batch = Pending.Orders.AddDefaulted_GetRef();
        if (Delivery.output) Batch.Delivery = Order.Outputs;
        if (Delivery.refund) Batch.Alternative = Order.Inputs;
    }

    EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable)
    {
        return EGHOrder(crafting::finish_order(OrderStage(Stage), bFacilityAvailable));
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
        if (Order.Stage > EGHOrder::Collected) return EGHResult::Invalid;
        if (!CanStartOrder(Order)) return EGHResult::Busy;
        if (!Line || Line->Kind != EGHOfferKind::Work ||
            (Line->FacilityId && Line->FacilityId != FacilityId)) return EGHResult::Invalid;
        FRecipePlan Plan;
        if (const auto Result = PlanRecipe(*Line, Bag, World, Plan); Result != EGHResult::Success) return Result;
        FAmounts Limits, Consumed, Produced;
        for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Bag.Limit(I);
        const auto Start = plan_order_start(OrderStage(Order.Stage), {Plan.Lines, ResourceCount},
            {Plan.Counts, ResourceCount}, Limits, Consumed, Produced);
        if (Start.status == OrderStatus::NoCapacity) return EGHResult::NoRoom;
        if (Start.status != OrderStatus::Success || Start.next > OrderStage::Collected) return EGHResult::Invalid;
        // 平时直接在调用方候选上扣料。只有临近耗尽时，扣料后才可能因无法交付而撤回。
        TOptional<FGHInventorySnapshot> Pending;
        if (Bag.NeedsDeliveryCheckAfterWrite()) Pending = Bag;
        const auto Paid = InventoryResult((Pending ? *Pending : Bag).PlanMaterials(Plan.Deltas));
        if (Paid != EGHResult::Success) return Paid;
        FGHProductionOrder Job;
        Job.Id = Order.Id + 1;
        Job.Stage = EGHOrder(Start.next);
        Job.FacilityId = FacilityId;
        if (const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            State && State->Planet().Role() == EGHPlanetRole::Home)
            Job.HomeId = State->GetChart().Generation.PlanetId;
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
        if (Order.Stage > EGHOrder::Collected) return EGHResult::Invalid;
        FAmounts Delta{};
        const auto Plan = plan_collection(OrderStage(Order.Stage),
            {Order.Inputs.GetData(), size_t(Order.Inputs.Num())},
            {Order.Outputs.GetData(), size_t(Order.Outputs.Num())}, {Delta.data(), size_t(MaterialCount())});
        if (Plan.status == OrderStatus::InvalidTransition) return EGHResult::NotReady;
        if (Plan.status != OrderStatus::Success || Plan.next > OrderStage::Collected) return EGHResult::Invalid;
        const auto Received = InventoryResult(Bag.PlanMaterials(Delta, EGrant::Delivery));
        if (Received != EGHResult::Success) return Received;
        Order.Stage = EGHOrder(Plan.next);
        Order.EndTime = 0;
        return EGHResult::Success;
    }
}
