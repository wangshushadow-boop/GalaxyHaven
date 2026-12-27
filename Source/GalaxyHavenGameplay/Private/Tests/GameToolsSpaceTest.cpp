#include "GameToolsSpace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FGalaxyHavenGameToolsSpaceTest,
    "GalaxyHaven.GameTools.Space",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGalaxyHavenGameToolsSpaceTest::RunTest(const FString& Parameters)
{
    const FBox Empty(ForceInit);
    const FBox Box(FVector(-12.5,-3.,-.25),FVector(50.,8.,.125));
    const auto Bounds = GH::ToAabb(Box);
    TestTrue(TEXT("空盒与原点退化盒不同"),
        !GH::ToAabb(Empty).valid() && GH::ToAabb(FBox(FVector::ZeroVector,FVector::ZeroVector)).valid());
    TestTrue(TEXT("同一空间内直接按输入轴序和单位测距"),
        Bounds.distance_squared(GH::Axes(FVector(53.,12.,0.))) == 25.);
    const FBox Restored = GH::ToBox(GH::AabbIndex({Bounds}).region());
    TestTrue(TEXT("索引范围往返不改变边界"),Restored.IsValid && Restored.Min == Box.Min && Restored.Max == Box.Max);
    TestFalse(TEXT("空索引没有有效范围"),GH::ToBox(std::nullopt).IsValid != 0);
    return true;
}
#endif
