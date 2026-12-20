#include "Data/GHBusinessDefaults.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHDataTables.h"
#include "Debug/GHDebug.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBusinessDefaultsTest, "GalaxyHaven.Data.BusinessDefaults",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBusinessDefaultsTest::RunTest(const FString&)
{
    using namespace GH::Data;
    using P = EGHParam;
    TArray<double> Baseline;
    Baseline.Init(-1., GH::Debug::Definitions().Num());
    TArray<FGHBusinessDefaultRow> Rows;
    if (auto Error = Read(TEXT("Tuning/Business"), Rows); !Error.IsEmpty())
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
