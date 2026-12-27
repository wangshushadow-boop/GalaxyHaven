#include "Building/GHSupportIndex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGridSupportTest, "GalaxyHaven.GameTools.GridSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGridSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    TArray<FPiece> Model;
    TArray<int32> Changes;
    const auto Place = [&](int32 X, int32 Z)
    {
        FPiece P;
        P.Id = Model.Num()+1;
        P.FloorId = Z ? 1 : P.Id;
        P.Kind = EPart::Module;
        P.Spec.Shape = EGHShape::Cube;
        P.Spec.Material = 1;
        P.Floor = FTransform(FQuat(FVector::RightVector,1.9),FVector(1500,0,95500));
        P.LocalCm = FIntVector(20*X,0,20*Z+10);
        P.Contacts = Z ? 0 : 1;
        Model.Add(P);
        int32 Problem = 0;
        return RebuildContacts(Model,{P.Id},Changes,true) &&
            Validation::CheckLoad(Model,{},Problem) == EPlacement::Ready && !Problem;
    };
    for (int32 Z = 0; Z <= 4; ++Z)
        if (!TestTrue(TEXT("方块逐格叠放，柱身每一步独立承重"),Place(0,Z))) return false;
    for (int32 X = 1; X <= 4; ++X)
        if (!TestTrue(TEXT("逐格伸出悬臂，转角只算一次"),Place(X,4))) return false;
    auto WithoutFoot = Model;
    WithoutFoot[0].bRemoved = true;
    double Mass = 0.;
    for (const auto& P : Model) Mass += P.MassKg();
    TestTrue(TEXT("九块木方质量一致，左脚拆除则余件保持一组"),
        FMath::IsNearlyEqual(Mass,36.) && !CanRemoveWithoutCollapse(Model,0,{}) &&
        DetachedGroups(WithoutFoot,1) == FGroups{{2,3,4,5,6,7,8,9}});
    for (int32 Z = 3; Z >= 0; --Z)
        if (!TestTrue(TEXT("从悬臂向下补柱，最后一格新增地锚"),Place(4,Z))) return false;
    TestTrue(TEXT("左右任意一侧可独立持有整道门框"),
        CanRemoveWithoutCollapse(Model,0,{}) && CanRemoveWithoutCollapse(Model,12,{}));
    auto Broken = Model;
    Broken[0].Contacts = Broken[12].Contacts = 0;
    Broken[6].bRemoved = true;
    TestTrue(TEXT("两端脱锚且中间出现缺口，按实际连通域拆成两组"),
        DetachedGroups(Broken,1) == FGroups{{1,2,3,4,5,6},{8,9,10,11,12,13}});
    auto Overlap = Model.Last();
    Overlap.Id = 14;
    Model.Add(Overlap);
    TestTrue(TEXT("重复占位拒绝，旧接点没有被写入新编号"),
        !RebuildContacts(Model,{14},Changes,true) && Changes.IsEmpty() &&
        !Model[11].ReferencesSupport(14) && Model[11].ReferencesSupport(13));
    return true;
}
#endif
