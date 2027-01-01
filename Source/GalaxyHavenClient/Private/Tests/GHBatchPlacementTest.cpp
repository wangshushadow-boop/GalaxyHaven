#include "Building/GHConstructionTool.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHStockUITest.h"
#include "Building/GHConstructionComponent.h"
#include "UI/Building/GHBuildText.h"
#include "Tests/GHConstructionMeshChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBatchPlacementTest, "GalaxyHaven.Network.BatchPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBatchPlacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const auto& Message = UGHConstructionComponent::BuildMessage;
    if (!TestTrue(TEXT("联机客户端已绑定施工回执提示"), Message.IsBound())) return false;
    TSet<FString> Reasons;
    for (auto Result : {EPlacement::Obstructed, EPlacement::PlanetRestricted, EPlacement::BuildDenied,
        EPlacement::DismantleDenied, EPlacement::ActionLocked, EPlacement::ProtectedZone, EPlacement::BurntDebris})
    {
        const auto Preview = BuildText::Reason(Result);
        TestTrue(TEXT("同一拒绝原因的预览和回执一致，不按动作猜测原因"),
            !Preview.IsEmpty() && Preview.EqualTo(Message.Execute(Result, EGHBuildAction::Place)) &&
            Preview.EqualTo(Message.Execute(Result, EGHBuildAction::Blueprint)) &&
            Preview.EqualTo(Message.Execute(Result, EGHBuildAction::Winch)));
        Reasons.Add(Preview.ToString());
    }
    TestTrue(TEXT("七类施工拒绝原因各自独立，不回退为无效请求"),
        Reasons.Num() == 7 && !Reasons.Contains(BuildText::Reason(EPlacement::Invalid).ToString()));
    MeshChecks::Check(*this);
    FPiece Installed;
    Installed.Id = 1;
    Installed.Kind = EPart::Module;
    Installed.Spec.Material = 1;
    Installed.Spec.Shape = EGHShape::Rod4;
    Installed.Spec.EndCm = 205.;
    FConstructionTool Tool;
    Tool.MeasureTrim(Installed,1);
    TestTrue(TEXT("205 cm 平端方材最多保留 200 cm"),Tool.Draft().MaxCm == 200. && !Tool.Draft().bCutStart);
    Tool.SwitchEnd();
    TestTrue(TEXT("完整方材两端可截长度一致"),Tool.Draft().MaxCm == 200. && Tool.Draft().bCutStart);
    Tool.SetLength(205.);
    Tool.SwitchEnd();
    TestTrue(TEXT("切换保留端自动收回越界长度"),Tool.Draft().LengthCm == 200. && !Tool.Draft().bCutStart);
    Installed.Spec.EndCm = 20.;
    Tool.MeasureTrim(Installed,2);
    TestTrue(TEXT("同编号更新几何后截短范围必须失效"),Tool.Draft().MaxCm == 0. && Tool.Draft().OtherMaxCm == 0.);
    Tool.ResetIntent();
    TestTrue(TEXT("退出截短不污染下一笔"),Tool.Draft().LengthCm == 0. && !Tool.Draft().Frozen && !Tool.Draft().Anchor);
    return FGHStockUITestRun::Start(*this,TEXT("BatchPlacement"));
}
#endif
