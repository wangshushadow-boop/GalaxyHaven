#include "Building/GHSupportIndex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSupportGraphTest, "GalaxyHaven.GameTools.SupportGraph",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSupportGraphTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const auto Rod = [](int32 Id, int32 X, int32 Y)
    {
        FPiece Part;
        Part.Kind = EPart::Module;
        Part.Id = Part.FloorId = Id;
        Part.Floor = FTransform(FVector(X,Y,0));
        Part.LocalCm.Z = 50;
        Part.Spec.Shape = EGHShape::Rod1;
        Part.Spec.Material = 1;
        return Part;
    };
    TArray<FPiece> Parts{Rod(1,-40,0),Rod(2,0,0),Rod(3,40,0)};
    auto Bar = Parts.Last();
    Bar.Id = 4;
    Bar.HostId = 3;
    Bar.LocalCm = FIntVector(-40,0,110);
    Bar.Spec.Shape = EGHShape::Bar1;
    Module::AutoLink({Parts[2],Parts[1],Parts[0]},Bar);
    int32 Rejected = 0;
    if (!TestTrue(TEXT("三柱自动连接且编号不受遍历顺序影响"),Bar.HostId == 3 && Bar.LinkId == 1 &&
        Bar.ExtraSupports == TArray<int32>{2} && Parts[1].Supports(Bar) &&
        Validation::CheckBatch(Parts,{Bar},{},{},Rejected) == EPlacement::Ready)) return false;
    auto Bad = Bar;
    for (int32 Id : {0,1,3,4,5})
    {
        Bad.ExtraSupports[0] = Id;
        TestTrue(TEXT("空端、重复、自引用、缺端均拒绝，已建支柱不变"),
            Validation::CheckBatch(Parts,{Bad},{},{},Rejected) == EPlacement::NeedSupport &&
            Rejected == Bar.Id && Parts[1].Fixed());
    }
    auto Gap = Parts;
    Gap[1].Floor.AddToTranslation(FVector(0.,0.,-1.));
    TestTrue(TEXT("一厘米缝隙不能冒充接点"),
        Validation::CheckBatch(Gap,{Bar},{},{},Rejected) == EPlacement::NeedSupport);
    Parts.Add(Bar);
    TSet<int32> Roots{2};
    Load::ExpandFloors(Roots,Parts);
    TestTrue(TEXT("从第三支点反查全部关联根"),Roots.Num() == 3);
    TArray<uint64> Cuts{JointId(Bar,Parts[0]),JointId(Bar,Parts[2])};
    TestTrue(TEXT("断开前两端后，中柱仍支撑横梁"),DetachedGroups(Parts,2,Cuts).IsEmpty());
    Cuts.Add(JointId(Bar,Parts[1]));
    TestTrue(TEXT("断开最后一端仅横梁掉落"),DetachedGroups(Parts,2,Cuts) == TArray<TArray<int32>>{{4}});
    Parts[3].BrokenSupports = {1,3};
    TestTrue(TEXT("实际断边和试算分载一致"),DetachedGroups(Parts,3,{}).IsEmpty());
    TestTrue(TEXT("拆掉唯一剩余支点，横梁脱落"),DetachedGroups(Parts,2,{},FLoadRules{},2) ==
        TArray<TArray<int32>>{{4}});

    // 一块大板下排放 16×16 根竖杆，匹配数越过单字节边界。
    Parts.Reset();
    for (int32 X = -150; X <= 150; X += 20)
    for (int32 Y = -150; Y <= 150; Y += 20)
        Parts.Add(Rod(Parts.Num()+1,X,Y));
    auto Plate = Parts[0];
    Plate.Id = Parts.Num()+1;
    Plate.HostId = Parts[0].Id;
    Plate.LocalCm = FIntVector(150,150,110);
    Plate.Spec.Shape = EGHShape::Plate4;
    TArray<double> LinkTimes;
    for (int32 I = -32; I < 501; ++I)
    {
        const double Start = FPlatformTime::Seconds();
        Module::AutoLink(Parts,Plate);
        const double Us = (FPlatformTime::Seconds()-Start)*1.e6;
        if (I >= 0) LinkTimes.Add(Us);
    }
    LinkTimes.Sort();
    UE_LOG(LogTemp,Display,TEXT("SupportAutoLink contacts=256 samples=501 p50_us=%.3f p95_us=%.3f"),
        LinkTimes[250],LinkTimes[475]);
    TestTrue(TEXT("所有真实面都参与分载，最后一端仍可查询"),
        Plate.SupportCount() == Parts.Num() && Plate.SupportAt(255) == Parts.Last().Id &&
        Validation::CheckBatch(Parts,{Plate},{},{},Rejected) == EPlacement::Ready);
    Parts.Add(Plate);
    TestTrue(TEXT("批内一次布置所有支撑及大板"),
        Validation::CheckBatch({},Parts,{},{},Rejected) == EPlacement::Ready && !Validation::ModuleOverlap({},Parts,.01));
    Parts.Last().LocalCm.Z -= 1;
    TestTrue(TEXT("空间索引不能漏掉板底侵入"),
        Validation::ModuleOverlap({},Parts,.01) &&
        Validation::CheckBatch({},Parts,{},{},Rejected) == EPlacement::Occupied);

    // 分散的地面件，独立测连接、净空、碰撞及静载，不含场景查询和网络耗时。
    Parts.Reset();
    for (int32 I = 0; I < 2048; ++I) Parts.Add(Rod(I+1,I*50,0));
    TArray<double> Times;
    for (int32 I = -4; I < 41; ++I)
    {
        const double Start = FPlatformTime::Seconds();
        const auto Status = Validation::CheckBatch({},Parts,{},{},Rejected);
        const double Us = (FPlatformTime::Seconds()-Start)*1.e6;
        if (!TestTrue(TEXT("大批分散件可独立承载"),Status == EPlacement::Ready)) return false;
        if (I >= 0) Times.Add(Us);
    }
    Times.Sort();
    UE_LOG(LogTemp,Display,TEXT("SupportGraph parts=2048 samples=41 p50_us=%.3f p95_us=%.3f"),Times[20],Times[38]);
    return true;
}
#endif
