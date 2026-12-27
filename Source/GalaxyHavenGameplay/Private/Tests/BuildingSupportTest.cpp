#include "Building/GHBuildingImpact.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHModulePlacement.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockFallTest,"GalaxyHaven.Building.StockFall",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockFallTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TArray<FPiece> Parts;
    for (int32 I = 0; I < 5; ++I)
    {
        auto& P = Parts.AddDefaulted_GetRef();
        P.Id = I+1;
        P.FloorId = 1;
        P.Contacts = I == 0;
        P.Spec.Shape = EGHShape::Rod2;
        P.Spec.Material = 1;
        P.Kind = EPart::Module;
        P.Rotation = 2;
        P.LocalCm = FIntVector(0,20*I,10);
    }
    TArray<int32> Updated;
    RebuildContacts(Parts,{1,2,3,4,5},Updated);
    if (!TestTrue(TEXT("平台靠第一根接地，四条侧接面全部传力"),
        Updated.Num() == 4 && DetachedGroups(Parts,1).IsEmpty())) return false;
    TestFalse(TEXT("试算失败不能放行拆除"),CanRemoveWithoutCollapse(Parts,4,FLoadRules(0.)));
    auto Duplicate = Parts;
    Duplicate.Add(Parts.Last());
    TestTrue(TEXT("重复编号不能产生部分脱落结果"),DetachedGroups(Duplicate,1).IsEmpty());
    Parts[0].Contacts = 0;
    TArray<TArray<int32>> Groups;
    if (!TestTrue(TEXT("唯一支撑移除后整个平台脱落"),EvaluateStock(Parts,{0,1,2,3,4},{},Groups,Updated) &&
        Groups == TArray<TArray<int32>>{{1,2,3,4,5}})) return false;
    for (auto& P : Parts) P.GroupId = 1;
    TestTrue(TEXT("已移交静态图不重复释放"),DetachedGroups(Parts,1).IsEmpty());
    Duplicate = Parts;
    Duplicate.Last().Id = Parts[0].Id;
    TestFalse(TEXT("残件编号重复不能拆分"),PlanDebrisSplit(Duplicate,3,901.,900.,Groups));
    TestFalse(TEXT("低于阈值保持刚体完整"),PlanDebrisSplit(Parts,3,899.,900.,Groups));
    TestFalse(TEXT("组外命中不能触发断裂"),PlanDebrisSplit(Parts,7,901.,900.,Groups));
    TestTrue(TEXT("拒绝后原边、组号和输出不变"),Groups == TArray<TArray<int32>>{{1,2,3,4,5}} &&
        Duplicate[2].GroupId == 1 && Duplicate[2].BrokenSupports.IsEmpty() &&
        Parts[2].GroupId == 1 && Parts[2].BrokenSupports.IsEmpty() && Parts[3].BrokenSupports.IsEmpty());
    auto Reordered = Parts;
    Reordered.Swap(0,4);
    if (!TestTrue(TEXT("强撞中杆后沿两侧接头分裂"),
        PlanDebrisSplit(Parts,3,901.,900.,Groups) && Groups == TArray<TArray<int32>>{{0,1},{2},{3,4}}))
        return false;
    TestTrue(TEXT("各组使用最小成员编号"),Parts[0].GroupId == 1 && Parts[1].GroupId == 1 &&
        Parts[2].GroupId == 3 && Parts[3].GroupId == 4 && Parts[4].GroupId == 4);
    TestTrue(TEXT("原完好边保留，两个断口不能传力"),
        Module::Supports(Parts[0],Parts[1]) && !Module::Supports(Parts[1],Parts[2]) &&
        !Module::Supports(Parts[2],Parts[3]) && Module::Supports(Parts[3],Parts[4]));
    TestTrue(TEXT("打乱输入仍按编号稳定分组"),
        PlanDebrisSplit(Reordered,3,900.,900.,Groups) && Groups == TArray<TArray<int32>>{{4,1},{2},{3,0}});
    TestFalse(TEXT("旧撞击不能越过组边界"),PlanDebrisSplit(Parts,3,2000.,900.,Groups));
    TArray<FPiece> Pair{Parts[3],Parts[4]};
    TestTrue(TEXT("新组可独立继续断裂"),PlanDebrisSplit(Pair,4,900.,900.,Groups) &&
        Groups == TArray<TArray<int32>>{{0},{1}} && Pair[0].GroupId == 4 && Pair[1].GroupId == 5 &&
        Pair[1].BrokenSupports.Contains(4));
    return true;
}
#endif
