#include "Galaxy/GHGalaxyGameState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFreightTest, "GalaxyHaven.Server.Freight",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFreightTest::RunTest(const FString&)
{
    // 仅补齐样例需要的原木，四次加工、装货、中转和交付均由正式联机请求完成。
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start]
    {
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            auto* World = Context.World();
            if (!World || World->GetNetMode() != NM_DedicatedServer) continue;
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            auto* PC = World->GetFirstPlayerController();
            if (!Game || Game->GetChart().Generation.PlanetId != TEXT("A1") || !PC || !PC->GetPawn()) continue;
            auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            GH::Inventory::FAmounts Extra{};
            Extra[GH::Inventory::Wood] = 3;
            FText Error;
            TestTrue(TEXT("初林补齐八份木材"), Bag && Bag->GetSnapshot().Quantity(GH::Inventory::Wood) == 5 &&
                Bag->ApplyMaterials(Extra, Bag->GetSnapshot().Revision, Error) &&
                Bag->GetSnapshot().Quantity(GH::Inventory::Wood) == 8);
            return true;
        }
        if (FPlatformTime::Seconds() - Start < 120.) return false;
        AddError(TEXT("初林货运玩家未入场"));
        return true;
    }));
    return true;
}
#endif
