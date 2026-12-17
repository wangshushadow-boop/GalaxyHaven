#include "GameToolsSpace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FGalaxyHavenGameToolsSpaceTest,
    "GalaxyHaven.GameTools.Space",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGalaxyHavenGameToolsSpaceTest::RunTest(const FString& Parameters)
{
    using namespace GalaxyHaven::GameToolsSpace;
    constexpr double Tolerance = 1e-10;

    const FVector Position(125.0, -250.0, 375.0);
    const auto Meters = ToGameToolsPosition(Position);
    TestTrue(TEXT("位置从厘米换算为米并映射三轴"),
        Meters.x == -2.5 && Meters.y == 3.75 && Meters.z == -1.25);
    TestTrue(TEXT("位置往返"), ToUnrealPosition(Meters).Equals(Position, Tolerance));

    const FVector Direction(2.0, -3.0, 5.0);
    const auto ToolsDirection = ToGameToolsDirection(Direction);
    TestTrue(TEXT("方向不缩放也不归一化"),
        ToolsDirection.x == -3.0 && ToolsDirection.y == 5.0 && ToolsDirection.z == -2.0);
    TestTrue(TEXT("方向往返"), ToUnrealDirection(ToolsDirection).Equals(Direction, Tolerance));

    const auto Unit = gametools::math::normalized(ToolsDirection);
    TestTrue(TEXT("跨库归一化与 UE 一致"),
        Unit && ToUnrealDirection(*Unit).Equals(Direction.GetSafeNormal(), Tolerance));

    const auto TurnRight = gametools::math::normalized(gametools::math::Quat{0.0, -1.0, 0.0, 1.0});
    TestTrue(TEXT("GameTools 绕 Y 轴负转 90 度使 UE 前向转为右向"),
        TurnRight && ToUnrealRotation(*TurnRight).RotateVector(FVector::ForwardVector)
            .Equals(FVector::RightVector, Tolerance));

    // 用非坐标轴旋转，避免正反映射中相同的符号错误被往返测试掩盖。
    const FQuat Rotation(FVector(1.0, 2.0, 3.0).GetSafeNormal(), 0.8);
    const auto Quaternion = ToGameToolsRotation(Rotation);
    TestTrue(TEXT("旋转往返"), ToUnrealRotation(Quaternion).Equals(Rotation, Tolerance));
    const auto Rotated = gametools::math::rotate(Quaternion, ToolsDirection);
    TestTrue(TEXT("跨库旋转的方向与 UE 一致"),
        Rotated && ToUnrealDirection(*Rotated).Equals(Rotation.RotateVector(Direction), Tolerance));
    return true;
}
#endif
