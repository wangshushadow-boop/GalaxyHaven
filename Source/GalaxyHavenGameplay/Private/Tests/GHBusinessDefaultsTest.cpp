#include "Data/GHBusinessDefaults.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHDataTables.h"
#include "Debug/GHDebug.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHRegionalDemandTest, "GalaxyHaven.Data.RegionalDemand",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHRegionalDemandTest::RunTest(const FString&)
{
    using GH::Data::ValidateRegionalDemand;
    TArray<FGHRegionalDemand> Rows{{TEXT("C"), TEXT("Wood"), 3}, {TEXT("A1"), TEXT("0"), 4}};
    TestTrue(TEXT("同一材料能在不同星球分别报价"), ValidateRegionalDemand(Rows).IsEmpty());
    Rows[1].PlanetId = TEXT("C");
    TestTrue(TEXT("材料键与编号不能在同一区域重复报价"), ValidateRegionalDemand(Rows).Contains(TEXT("重复")));
    for (const TCHAR* Id : {TEXT("H1"), TEXT("H2"), TEXT("Unknown")})
    {
        Rows[1].PlanetId = Id;
        TestTrue(TEXT("拒绝测试场、家园及未知星球"), ValidateRegionalDemand(Rows).Contains(TEXT("主星或资源星")));
    }
    Rows[1].PlanetId = TEXT("A1");
    for (const TCHAR* Item : {TEXT("NotAnItem"), TEXT("28"), TEXT("256")})
    {
        Rows[1].Item = Item;
        TestTrue(TEXT("拒绝未知材料、装备与越界编号"), ValidateRegionalDemand(Rows).Contains(TEXT("库存材料")));
    }
    Rows[1].Item = TEXT("Wood");
    for (const int32 Price : {2, GH::Commerce::MaxUnitPrice + 1})
    {
        Rows[1].UnitPrice = Price;
        TestFalse(TEXT("降价后仍须为正且不超上限"), ValidateRegionalDemand(Rows).IsEmpty());
    }
    Rows.Reset();
    TestFalse(TEXT("空表禁止区域收购"), ValidateRegionalDemand(Rows).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBusinessDefaultsTest, "GalaxyHaven.Data.BusinessDefaults",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBusinessDefaultsTest::RunTest(const FString&)
{
    using namespace GH::Data;
    using P = EGHParam;
    const FGHFarmTerms Terms{37, 53, 19};
    TestTrue(TEXT("农场标签只使用下发的生产周期和雇佣报价"),
        Terms.Label(EGHFarmAction::Sow).Contains(TEXT("37 秒")) &&
        Terms.Label(EGHFarmAction::Feed).Contains(TEXT("53 秒")) &&
        Terms.Label(EGHFarmAction::Hire).Contains(TEXT("19 星币")));
    TArray<double> Baseline;
    Baseline.Init(-1., GH::Debug::Definitions().Num());
    TArray<FGHBusinessDefaultRow> Rows;
    if (auto Error = ReadBusinessRows(Rows); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (auto Error = ReadBusinessDefaults(Baseline); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("本机手感基线不受业务表影响"), Baseline[uint16(P::BaseFov)], -1.);
    Rows.Swap(0, Rows.Num() - 1);
    auto Updated = Baseline;
    TestTrue(TEXT("键绑定与行序无关"), BuildBusinessDefaults(Rows, Updated).IsEmpty() && Updated == Baseline);

    const auto FindKey = [&](P Id)
    {
        const auto* Key = GH::Debug::Def(Id).Key;
        return Rows.IndexOfByPredicate([Key](const auto& Row){ return Row.Key == Key; });
    };
    const int32 Offset = FindKey(P::SwordOffsetMs);
    const int32 Angle = FindKey(P::SwordHalfAngleDeg);
    if (!TestTrue(TEXT("剑击时间和扇区来自业务表"), Offset != INDEX_NONE && Angle != INDEX_NONE)) return false;
    Rows[Offset].Value = LexToString(int32(GH::Debug::Def(P::SwordOffsetMs).Min));
    Rows[Angle].Value = TEXT("32.75");
    TestTrue(TEXT("有符号整数下界与小数无损读取"), BuildBusinessDefaults(Rows, Updated).IsEmpty() &&
        Updated[uint16(P::SwordOffsetMs)] == GH::Debug::Def(P::SwordOffsetMs).Min &&
        Updated[uint16(P::SwordHalfAngleDeg)] == 32.75);

    const auto Reject = [&](const TCHAR* Label, auto Change)
    {
        auto Invalid = Rows;
        Change(Invalid);
        auto Before = Baseline;
        TestTrue(Label, !BuildBusinessDefaults(Invalid, Before).IsEmpty() && Before == Baseline);
    };
    Reject(TEXT("拒绝缺失的业务键"), [](auto& R){ R.Pop(); });
    Reject(TEXT("拒绝重复引用同一键"), [](auto& R){ R.Last().Key = R[0].Key; });
    Reject(TEXT("拒绝未知业务键"), [](auto& R){ R.Last().Key = TEXT("Unknown.Key"); });
    Reject(TEXT("拒绝覆盖本机手感"), [](auto& R){ R.Last().Key = GH::Debug::Def(P::BaseFov).Key; });
    Reject(TEXT("整数不能带小数"), [Offset](auto& R){ R[Offset].Value = TEXT("1.5"); });
    Reject(TEXT("拒绝越界整数"), [Offset](auto& R){ R[Offset].Value = TEXT("2147483648"); });
    for (const TCHAR* Text : {TEXT(""), TEXT("nan"), TEXT("inf"), TEXT("40°"), TEXT("40 0"), TEXT("-1")})
        Reject(TEXT("拒绝非法扇区半角"), [Angle, Text](auto& R){ R[Angle].Value = Text; });
    return true;
}
#endif
