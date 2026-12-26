#include "Building/GHConstructionTool.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHStockUITest.h"
#include "Tests/GHConstructionMeshChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHHotbar.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBatchPlacementTest, "GalaxyHaven.Network.BatchPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBatchPlacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    MeshChecks::Check(*this);
    FPiece Installed;
    Installed.Id = 1;
    Installed.Kind = EPart::Module;
    Installed.Spec.Material = 1;
    Installed.Spec.Shape = EGHShape::Rod4;
    Installed.Spec.EndCm = 205.;
    Installed.Spec.EndSlope = FVector2D(1.5,0.);
    FConstructionTool Tool;
    Tool.MeasureTrim(Installed,1);
    TestTrue(TEXT("末端斜切必须越过最内角，不能默认补长到 200 cm"),Tool.MaxCm == 180. && !Tool.bCutStart);
    Tool.SwitchEnd();
    TestTrue(TEXT("另一端可保留更长区域"),Tool.MaxCm == 200. && Tool.bCutStart);
    Tool.LengthCm = 200.;
    Tool.SwitchEnd();
    TestTrue(TEXT("切换保留端自动收回越界长度"),Tool.LengthCm == 180. && !Tool.bCutStart);
    Installed.Spec.EndCm = 20.;
    Installed.Spec.EndSlope = FVector2D::ZeroVector;
    Tool.MeasureTrim(Installed,2);
    TestTrue(TEXT("同编号更新几何后截短范围必须失效"),Tool.MaxCm == 0. && Tool.OtherMaxCm == 0.);
    Tool.ResetIntent();
    TestTrue(TEXT("退出截短不污染下一笔"),Tool.LengthCm == 0. && !Tool.Frozen && !Tool.Anchor);
    return FGHStockUITestRun::Start(*this,TEXT("BatchPlacement"));
}
#endif
