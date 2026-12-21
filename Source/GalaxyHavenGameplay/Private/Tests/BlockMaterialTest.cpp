#include "Building/GHBlockMaterial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockReplica.h"
#include "Misc/AutomationTest.h"
#include <gametools/inventory/batch.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockMaterialTest, "GalaxyHaven.GameTools.BlockMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockMaterialTest::RunTest(const FString&)
{
    using namespace GH::Building::Block;
    using GH::Inventory::FAmounts;
    TestTrue(TEXT("木石承载与重量分别配置"), MassKg(Wood) == 4. && MassKg(Stone) == 16. &&
        CapacityKN(Wood) == 3. && CapacityKN(Stone) == 10. && MassKg(0) == 0. && CapacityKN(5) == 0.);
    TestTrue(TEXT("木墩两发打穿"), RemainingHP(Wood, MaxHP(Wood), 12) == 10 &&
        RemainingHP(Wood, 10, 12) == 0);
    int32 HP = MaxHP(Stone);
    for (int32 Hit = 1; Hit <= 5; ++Hit)
    {
        HP = RemainingHP(Stone, HP, 12);
        TestEqual(TEXT("石墩每发损失六点"), HP, 30 - 6 * Hit);
    }
    TestTrue(TEXT("抵消和过量伤害"), RemainingHP(Stone, 15, 0) == 15 &&
        RemainingHP(Stone, 15, 6) == 15 && RemainingHP(Wood, 1, MAX_int32) == 0);
    TestTrue(TEXT("非法材料、耐久和负伤害"), RemainingHP(0, 1, 1) == -1 &&
        RemainingHP(255, 1, 1) == -1 && RemainingHP(Wood, 0, 1) == -1 &&
        RemainingHP(Wood, 21, 1) == -1 && RemainingHP(Stone, 30, -1) == -1);

    FAmounts Cost{};
    TestTrue(TEXT("矿石按对应库存扣料并沿用石材强度"), MaxHP(Iron) == MaxHP(Stone) &&
        MassKg(Copper) == MassKg(Stone) && CapacityKN(Copper) == CapacityKN(Stone) &&
        PlanCost(ETool::Fill, {{1,0,Iron},{2,0,Copper}},Cost) &&
        Cost[GH::Inventory::IronOre] == -1 && Cost[GH::Inventory::CopperOre] == -1 &&
        Cost[GH::Inventory::Stone] == 0 && Cost[GH::Inventory::Wood] == 0);
    const GH::Building::Block::FChange Bridge[] = {{1,0,Wood}, {2,0,Wood}, {3,0,Wood}, {4,0,Wood}, {5,0,Wood}};
    TestTrue(TEXT("两墩三格桥面消耗五木"), PlanCost(ETool::Fill, Bridge, Cost) &&
        Cost[GH::Inventory::Wood] == -5 && Cost[GH::Inventory::Stone] == 0);
    FAmounts Bag{}, Limits{};
    for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I) Limits[I] = GH::Inventory::Resources[I].Capacity;
    Bag[GH::Inventory::Wood] = 4;
    const auto Initial = Bag;
    using namespace gametools::inventory;
    TestTrue(TEXT("缺一份，背包不变"), apply_batch(Bag, Cost, Limits) == BatchStatus::InsufficientSource &&
        Bag == Initial);
    ++Bag[GH::Inventory::Wood];
    TestTrue(TEXT("刚好用完"), apply_batch(Bag, Cost, Limits) == BatchStatus::Success && Bag == FAmounts{});
    TestTrue(TEXT("换石只收石、修木只收木"),
        PlanCost(ETool::Replace, {{2,Wood,Stone}}, Cost) &&
        Cost[GH::Inventory::Stone] == -1 && Cost[GH::Inventory::Wood] == 0 &&
        PlanCost(ETool::Repair, {{1,Wood,Wood}}, Cost) &&
        Cost[GH::Inventory::Wood] == -1 && Cost[GH::Inventory::Stone] == 0);
    const auto Good = Cost;
    TestTrue(TEXT("拒绝越界、重复、非法换料和假修复，费用输出不变"),
        !PlanCost(ETool::Fill, {{1,0,Wood}, {SectionCells,0,Stone}}, Cost) &&
        !PlanCost(ETool::Line, {{1,0,Wood}, {1,0,Wood}}, Cost) &&
        !PlanCost(ETool::Replace, {{1,0,Stone}}, Cost) &&
        !PlanCost(ETool::Place, {{1,Wood,Stone}}, Cost) &&
        !PlanCost(ETool::Repair, {{1,Wood,Stone}}, Cost) &&
        !PlanCost(ETool::Place, {{1,0,5}}, Cost) && Cost == Good);
    TestTrue(TEXT("同材重放、拆除和打穿不扣料"),
        PlanCost(ETool::Place, {{1,Wood,Wood}}, Cost) && Cost == FAmounts{} &&
        PlanCost(ETool::Erase, {{1,Wood,0}}, Cost) && Cost == FAmounts{} &&
        PlanCost(ETool::Shoot, {{2,Stone,0}}, Cost) && Cost == FAmounts{});
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockReplicaTest, "GalaxyHaven.GameTools.BlockReplica",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockReplicaTest::RunTest(const FString&)
{
    using namespace GH::Building::Block;
    TArray<uint8> Current, Before, Next;
    TArray<uint32> Data;
    Pack({}, {}, Data);
    TestTrue(TEXT("空快照"), Data.IsEmpty() && Unpack({}, Data, Current) && Current.IsEmpty());
    const int64 Far = SectionStart(4096) + SectionCells - 1;
    Append(Before, 0, Wood);
    Append(Before, 7, Stone);
    Append(Before, 8, Wood);
    Append(Before, Far, Stone);
    Pack({}, Before, Data);
    if (!TestTrue(TEXT("两段间无填充，段内格号与材料独立"),
        Data == TArray<uint32>{0,3,8192,16384 + 7,8192 + 8,4096,1,16384 + 6399} &&
        Unpack({}, Data, Current) && Current == Before)) return false;
    Append(Next, 0, Wood);
    Append(Next, 7, Wood);
    Append(Next, Far, Stone);
    Pack(Before, Next, Data);
    if (!TestTrue(TEXT("换料与清格，末段沿用基线"),
        Data == TArray<uint32>{0,2,8192 + 7,8} &&
        Unpack(Current, Data, Current) && Current == Next)) return false;
    Pack(Next, Next, Data);
    TestTrue(TEXT("同形不发，原地解码无需另存基线"),
        Data.IsEmpty() && Unpack(Current, Data, Current) && Current == Next);
    Pack(Next, {}, Data);
    TestTrue(TEXT("删除末格时两个空段均有显式差量"), Data == TArray<uint32>{0,0,4096,0} &&
        Unpack(Current, Data, Current) && Current.IsEmpty());

    Current = Next;
    TArray<uint32> Oversized;
    Oversized.Init(0u, MaxWords + 1);
    TestTrue(TEXT("重复、乱序、越界、非法材质、超限和不完整基线均回滚"),
        !Unpack(Before, {1u, 1u}, Current) &&
        !Unpack(Before, {0x7fffffffu,1,8192}, Current) && !Unpack(Before, {0x80000000u,1,8192}, Current) &&
        !Unpack(Before, {uint32(SectionLimit),1,8192}, Current) &&
        !Unpack(Before, {uint32(-SectionLimit-1),1,8192}, Current) &&
        !Unpack(Before, {0,0,0,0}, Current) && !Unpack(Before, {4096,0,0,0}, Current) &&
        !Unpack(Before, {0,1,8192 + 6400}, Current) && !Unpack(Before,{0,2,7,7},Current) &&
        !Unpack(Before, {0,1,8192 * 5}, Current) && !Unpack(Before, {0,0x80000001u,1}, Current) &&
        !Unpack(Before, Oversized, Current) && !Unpack({1}, {}, Current) && Current == Next);
    TArray<uint8> Full;
    for (int32 I = 0; I < SectionCells; ++I) Append(Full, SectionStart(-1) + I, 1 + I % 4);
    Pack({}, Full, Data);
    TestTrue(TEXT("负段交替填充整段恢复"),
        Data.Num() == 1602 && Unpack({}, Data, Current) && Current == Full);
    Pack(Full, {}, Data);
    TestTrue(TEXT("完整负段清空仅发头部"), Data.Num() == 2 &&
        Unpack(Full, Data, Current) && Current.IsEmpty());
    return true;
}
#endif
