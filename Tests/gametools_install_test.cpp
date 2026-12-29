#include <gametools/action/combo.hpp>
#include <gametools/action/interaction.hpp>
#include <gametools/quest/progress.hpp>
#include <gametools/building/snap.hpp>
#include <gametools/building/stock.hpp>
#include <gametools/combat/draw.hpp>
#include <gametools/combat/contribution.hpp>
#include <gametools/combat/hit_window.hpp>
#include <gametools/combat/magazine.hpp>
#include <gametools/combat/periodic.hpp>
#include <gametools/combat/target.hpp>
#include <gametools/math/spring.hpp>
#include <gametools/crafting/order.hpp>
#include <gametools/crafting/recipe.hpp>
#include <gametools/destruction/footprint.hpp>
#include <gametools/economy/trade.hpp>
#include <gametools/inventory/slots.hpp>
#include <gametools/planet/drainage.hpp>
#include <gametools/planet/grid.hpp>
#include <gametools/planet/path.hpp>
#include <gametools/planet/slope.hpp>
#include <gametools/skill/eligibility.hpp>
#include <gametools/skill/grants.hpp>
#include <gametools/terrain/field.hpp>
#include <gametools/terrain/hydrology.hpp>
#include <gametools/terrain/soil.hpp>
#include <gametools/voxel/footprint.hpp>
#include <gametools/voxel/demand.hpp>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

// 直接链接 UE 使用的聚合库，避免只有新头文件、库中却没有对应实现。
int main()
{
    using namespace gametools;
    const auto Credit = quest::credit_once(5, {quest::Stage::Active, 0}, 1, 2, 3);
    const auto Replay = quest::credit_once(5, Credit.next, 2, 2, 3);
    if (!action::prefer_interaction({true, 9.}, action::InteractionRank{false, 1.}) ||
        Credit.next.current != 3 || Replay.status != quest::QuestStatus::Duplicate || Replay.next != Credit.next)
    {
        std::fputs("interaction or confirmed quest credit failed\n", stderr);
        return 1;
    }
    constexpr std::int64_t Price = 3;
    const auto Wallet = economy::plan_balance(10, -Price);
    if (skill::check_learn(false, true, Price) != skill::LearnStatus::Success ||
        Wallet.status != economy::TradeStatus::Success || Wallet.balance_after != 7)
    {
        std::fputs("check_learn or plan_balance failed\n", stderr);
        return 1;
    }

    const std::int32_t Held[]{1, 2}, Desired[]{2, 3};
    const auto Grants = skill::plan_grants(Held, Desired);
    std::int32_t BatchCost[2]{};
    const auto Quote = crafting::quote_batches(Held, Desired, 1, 2, 6, BatchCost);
    const combat::Contribution Strike{1, 1, 2., 2., 4., 4., combat::Deadline::Inclusive};
    if (!Grants || Grants->grant != std::vector<std::int32_t>{3} || Grants->revoke != std::vector<std::int32_t>{1} ||
        !Strike.same_life() || !combat::qualifies_for_credit(Strike) ||
        Quote.status != crafting::RecipeStatus::Success || Quote.maximum != 1 || BatchCost[0] != 1 || BatchCost[1] != 2)
    {
        std::fputs("skill, combat or crafting rules failed\n", stderr);
        return 1;
    }

    combat::Magazine Gun{1, 0, 1};
    if (Gun.can_reload() || Gun.use(false) != combat::MagazineAction::Fire ||
        !Gun.auto_reload() || Gun.finish_reload() != 1)
    {
        std::fputs("magazine failed\n", stderr);
        return 1;
    }

    if (combat::ticks_before(0, 2500, 1000, 1000, 3000) != combat::TickBatch{true, 1000, 2, 3000})
    {
        std::fputs("ticks_before failed\n", stderr);
        return 1;
    }

    const combat::Draw Bow{0.8, 0.4};
    if (Bow.strength(0.4) != 0.5f || Bow.power(1.f, 20, 20) != 40 ||
        math::critical_tension(10, 0, 2, 7, 1e6) != 980)
    {
        std::fputs("draw or spring failed\n", stderr);
        return 1;
    }

    const auto Combo = action::plan_combo({100, 300, 200, 350, 1, 3}, 300);
    if (!Combo.has_window || Combo.next_step != 2 ||
        action::charge_stage(200, 200, 600, 1200) != action::ChargeStage::Light ||
        action::charged_power(200, 1200, 30, 40) != 35)
    {
        std::fputs("combo or charge failed\n", stderr);
        return 1;
    }

    // 一格背包先耗尽原料，再接收工单产物。
    inventory::Slot Bag[]{{0, 2, 1}};
    const crafting::RecipeLine Lines[]{{2, 0, 0}, {0, 1, 0}};
    const std::int32_t Counts[]{2, 0}, Limits[]{2, 1};
    std::int32_t Inputs[2]{}, Outputs[2]{}, Received[2]{};
    const auto Start = crafting::plan_order_start(crafting::OrderStage::Idle, Lines, Counts, Limits, Inputs, Outputs);
    const auto Collect = crafting::plan_collection(crafting::finish_order(Start.next, true), Inputs, Outputs, Received);
    const inventory::Slot Targets[]{{0, Counts[0] - Inputs[0]}, {1, Received[1]}};
    if (Start.status != crafting::OrderStatus::Success || Collect.status != crafting::OrderStatus::Success ||
        inventory::reconcile_slots(Bag, Targets) != inventory::SlotStatus::Success || Bag[0] != inventory::Slot{1, 1})
    {
        std::fputs("order or slot planning failed\n", stderr);
        return 1;
    }

    // 一格已满。清空旧堆、逐份接收两次，再清出工单所需的格位。
    const inventory::Incoming Delivery[]{{1, 1, 1}};
    const inventory::Incoming Repeated[]{{2, 2, 2}};
    std::int32_t Reserved[]{1, 0};
    const std::int32_t Produced[]{0, 2}, Refund[]{2, 0};
    if (!combat::prefer_target({1, 4., 2}, combat::TargetRank{1, 4., 3}) ||
        !crafting::reserve_delivery(Reserved, Produced, Refund) || Reserved[0] != 3 || Reserved[1] != 2 ||
        inventory::required_writes(Bag, Repeated, Delivery) != 4)
    {
        std::fputs("target ranking or delivery reservation failed\n", stderr);
        return 1;
    }

    inventory::Slot Gear[]{{3, 1, 11, false}, {0, 2, 9}};
    inventory::Slot Worn{4, 1, 12, false};
    if (inventory::exchange_equipped(Gear, Worn, 0, 2, 1) != inventory::SlotStatus::NoCapacity ||
        Worn.instance != 12 || Gear[0].instance != 11 || Gear[1].count != 2)
    {
        std::fputs("equipment rollback failed\n", stderr);
        return 1;
    }

    const std::int32_t Lengths[]{1, 5, 10, 20}, Stock[]{0, 0, 1, 1};
    std::int32_t Used[4]{};
    if (!building::plan_stock_span({Lengths, Stock}, {0, 30}, 2, Used) || Used[2] != 1 || Used[3] != 1)
    {
        std::fputs("plan_stock_span failed\n", stderr);
        return 1;
    }

    const combat::HitWindow Window[]{{120, 180}};
    combat::HitSlice Slice[1]{};
    const auto Hit = combat::collect_hit_slices(Window, 300, 100, 140, Slice);
    if (Hit.status != combat::WindowStatus::Success || Hit.count != 1 ||
        Slice[0] != combat::HitSlice{0, 120, 140})
    {
        std::fputs("collect_hit_slices failed\n", stderr);
        return 1;
    }

    const destruction::SupportPoint Feet[]{{-1, 0}, {1, 0}};
    if (!destruction::supports_load(Feet, {0, 1}, 1) || destruction::supports_load(Feet, {0, 2}, 1))
    {
        std::fputs("supports_load failed\n", stderr);
        return 1;
    }

    const building::Socket Wall[]{{{1, 0}, {0, -2, 0}, 1, -2}};
    const building::Socket Base[]{{{2, 0}, {0, 1, 0}, 1, 2}};
    const building::OrientedTemplate Shape[]{{1, 0, Wall}};
    const auto Snap = building::generate_poses(Shape, Base);
    if (Snap.status != building::SocketStatus::Success || Snap.poses.size() != 1 ||
        Snap.poses.front().origin != building::GridPoint{0, 3, 0})
    {
        std::fputs("generate_poses failed\n", stderr);
        return 1;
    }

    const auto Bands = voxel::ChunkBands::make(24, 48, 72, 96);
    if (!Bands || !Bands->observe(0) || !Bands->observe(0)->requires_installation() ||
        Bands->observe(0)->retain(false, 0) || !Bands->observe(96 * 96) ||
        Bands->observe(96 * 96)->retain(false) || !Bands->observe(96 * 96)->retain(true, 0) ||
        Bands->observe(97 * 97))
    {
        std::fputs("chunk subscription failed\n", stderr);
        return 1;
    }

    const auto Cells = voxel::collect_cells({{-1, -1, -1}, {3, 3, 3}}, {{0, 0, 0}, 1}, 7);
    if (Cells.status != voxel::FootprintStatus::Success || Cells.cells.size() != 7)
    {
        std::fputs("collect_cells failed\n", stderr);
        return 1;
    }

    // 同一位置先按方向查询地表，再按三维点计算洞穴。
    constexpr planet::Point Point{0, 98, 0};
    constexpr planet::Point Ridge[]{{-60, 80, 0}, {60, 80, 0}};
    const auto Grid = planet::SphereGrid::build(1);
    const auto Bounds = planet::path_bounds(Ridge, 100, 6, {90, 110});
    const auto Surface = planet::closest_on_path(Point, Ridge, 100);
    if (!Grid || !Grid->locate(Point) || !Bounds || Bounds->max[1] < 100 || !Surface || Surface->distance > 1.e-9)
    {
        std::fputs("planet path or grid failed\n", stderr);
        return 1;
    }

    const std::vector<double> Heights(Grid->directions().size(), 0.);
    const auto Slopes = planet::vertex_slopes(*Grid, 100, Heights);
    constexpr planet::RadialRange Shell{90, 110};
    if (!Slopes || Slopes->size() != Heights.size() || Slopes->front().downhill ||
        Shell.intersects_box(Point, Point) != true || Shell.intersects_box({0, 0, 0}, {1, 1, 1}) != false)
    {
        std::fputs("planet slope or radial range failed\n", stderr);
        return 1;
    }

    // 两个等面积地块搬运半米表土，球网出口汇集全部顶点面积。
    constexpr terrain::SoilCell Soil[]{{1., 1., 1., terrain::SoilDescent{1, 1.}}, {1., 0., 0.}};
    const auto Delta = terrain::soil_deltas(Soil, {.5, 1., 1., 2., -2., 2.});
    const auto Areas = planet::vertex_areas(*Grid, 100);
    if (!Areas || !Delta || Delta->size() != 2 || (*Delta)[0] != -.5 || (*Delta)[1] != .5)
    {
        std::fputs("vertex areas or soil transfer failed\n", stderr);
        return 1;
    }
    std::vector<planet::Catchment> Catchments;
    for (double Area : *Areas) Catchments.push_back({0, false, 1, Area});
    const auto Flows = planet::drainage(*Grid, Catchments, 0);
    if (!Flows || Flows->size() != Heights.size() ||
        std::abs(Flows->front().area_m2 - 40000. * std::numbers::pi) > 1.e-8 ||
        !terrain::topographic_wetness(Areas->front(), Flows->front().area_m2, 0., {.01, 4., 10.}) ||
        terrain::river_incision(1., .5, {.25, 1., 1., 1., 1.}) != .75)
    {
        std::fputs("drainage or hydrology failed\n", stderr);
        return 1;
    }

    constexpr terrain::Point Tunnel[]{{-3, 98, 0}, {3, 98, 0}};
    constexpr terrain::BrushRange Range{2, 1.75};
    const auto Rock = terrain::shell_density(Point, 100, 0);
    const auto Cave = terrain::closest_on_path(Point, Tunnel);
    const auto Brush = terrain::brush_bounds(Tunnel, Range);
    if (!Rock || *Rock >= 0 || !Cave || !Brush || Brush->max[2] < 3.75 ||
        terrain::apply_brush(*Rock, Cave->distance, Range, terrain::Brush::Dig) != 2 ||
        terrain::apply_brush(-5, 4, Range, terrain::Brush::Dig) != -5)
    {
        std::fputs("terrain path or brush failed\n", stderr);
        return 1;
    }
    return 0;
}
