#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSharedRulesTest, "GalaxyHaven.Network.SharedRules",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSharedRulesTest::RunTest(const FString&)
{
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start]
    {
        if (FPlatformTime::Seconds() - Start > 60.)
        {
            AddError(TEXT("等待双端角色和玩法参数超时"));
            return true;
        }
        auto* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        if (!PC || !PC->GetPawn<AGHPlanetCharacter>()) return false;
        int32 Players = 0;
        for (TActorIterator<AGHPlanetCharacter> It(World); It; ++It)
        {
            if (!It->GetPlayerState()) continue;
            if (!It->HasActorBegunPlay()) return false;
            if (!TestTrue(TEXT("本机与远端玩家均装配完整探索组件"),
                It->Ranged() && It->Mount() && It->AntiGravity() &&
                It->Construction() && It->WinchTool() && It->TerrainTool())) return true;
            TestEqual(TEXT("本机及远端角色使用专服速度"), It->GetCharacterMovement()->MaxWalkSpeed, 615.f);
            ++Players;
        }
        if (Players < 2) return false;
        const auto* Service = PC->FindComponentByClass<UGHDebugComponent>();
        TestFalse(TEXT("普通局无调试会话"), GH::Debug::Enabled() || (Service && Service->SessionId()));
        const auto* Rules = World->GetSubsystem<UGHDebugTuning>();
        TestEqual(TEXT("普通局移动基线"), Rules->Baseline(EGHParam::MoveWalk), 615.);
        TestEqual(TEXT("普通局箱子费用"), Rules->Get(EGHParam::ChestCost), 3.);
        UE_LOG(LogTemp, Display, TEXT("NetworkSharedRules OK walk=%.0f cost=%.0f fov=%.0f"),
            Rules->Get(EGHParam::MoveWalk), Rules->Get(EGHParam::ChestCost), Rules->Get(EGHParam::BaseFov));
        return true;
    }));
    return true;
}
#endif
