#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetTravelNetworkTest, "GalaxyHaven.Network.PlanetTravel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPlanetTravelNetworkTest::RunTest(const FString&)
{
    struct FRun
    {
        bool bStay = FParse::Param(FCommandLine::Get(), TEXT("GHSecondPlayer"));
        double Start = FPlatformTime::Seconds();
        int32 Step = 0, Version = 0;
        TArray<FGHBagSlot> Slots;
        TWeakObjectPtr<AGHPlanetCharacter> Original;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 165.)
        {
            AddError(FString::Printf(TEXT("换星超时，阶段 %d"), Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        auto* Travel = PC ? PC->FindComponentByClass<UGHPlanetTravel>() : nullptr;
        if (!State || !Local || !Bag || !Travel || !Bag->GetSnapshot().Revision) return false;
        const auto& Id = State->GetChart().Generation.PlanetId;
        const auto& Layout = Bag->GetSnapshot().Layout;
        int32 Peers = 0;
        for (TActorIterator<AGHPlanetCharacter> It(World); It; ++It)
            if (*It != Local && It->GetPlayerState()) ++Peers;
        if (Run->bStay)
        {
            if (!TestTrue(TEXT("留守端保持原世界和原角色"), Id == TEXT("H1") &&
                (!Run->Step || Run->Original.Get() == Local))) return true;
            if (!Run->Step && Peers) { Run->Original = Local; ++Run->Step; }
            if (Run->Step == 1 && !Peers) ++Run->Step;
            return Run->Step == 2 && Peers == 1;
        }
        if (!Run->Step)
        {
            if (!Peers) return false;
            const int32 From = Layout.Slots.IndexOfByPredicate([](const auto& Slot)
                { return Slot.Item() == GH::Pack::EEntry::Wood && Slot.Count > 0; });
            if (!TestTrue(TEXT("家园有可移动材料与空格"), From >= 0 && Layout.FreeSlot() >= 0)) return true;
            Run->Version = Layout.Version;
            Bag->ServerMove(From, Layout.FreeSlot(), 1, Layout.Version);
            ++Run->Step;
        }
        else if (Run->Step == 1)
        {
            if (Layout.Version <= Run->Version || !Local->Actions().Allows(EGHMotion::Interact)) return false;
            Run->Slots = Layout.Slots;
            Run->Version = Layout.Version;
            Travel->Visit(TEXT("A1"));
            ++Run->Step;
        }
        else if (Run->Step == 2 && Id == TEXT("A1"))
        {
            if (!Local->Actions().Allows(EGHMotion::Interact)) return false;
            TestTrue(TEXT("异星不复制留守角色且背包无重置"), !Peers && Run->Slots == Layout.Slots &&
                Run->Version == Layout.Version);
            Travel->Visit(TEXT("H1"));
            ++Run->Step;
        }
        else if (Run->Step == 3 && Id == TEXT("H1") && Peers)
        {
            TestTrue(TEXT("回程仅有一份原背包及一名同伴"), Peers == 1 && Run->Slots == Layout.Slots &&
                Run->Version == Layout.Version);
            return true;
        }
        return false;
    }));
    return true;
}
#endif
