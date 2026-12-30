#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHOfferCatalog.h"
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
        const TArray<FString> Route{TEXT("A1"), TEXT("A2"), TEXT("B1"), TEXT("H1")};
        TArray<FGHBagSlot> Slots;
        TWeakObjectPtr<AGHPlanetCharacter> Original;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 300.)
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
            const auto& Sites = State->GetChart().Planets;
            const auto* Valley = Sites.FindByPredicate([](const auto& P){ return P.Id == TEXT("A2"); });
            const auto* Hill = Sites.FindByPredicate([](const auto& P){ return P.Id == TEXT("B1"); });
            TestTrue(TEXT("出发前能看到苔谷收购和铜丘矿带"), Valley && Hill &&
                Valley->Resources.Contains(TEXT("本地收购")) && Valley->Resources.Contains(TEXT("石材")) &&
                Hill->Resources.Contains(TEXT("富铜")) && !Hill->Resources.Contains(TEXT("本地收购")));
            Travel->Visit(Run->Route[0]);
            ++Run->Step;
        }
        else if (Run->Step <= Run->Route.Num() && Id == Run->Route[Run->Step - 2])
        {
            const auto& Shops = State->Catalogs().Offers().Shops;
            if (!Shops.Version || !Local->Actions().Allows(EGHMotion::Interact)) return false;
            const auto* Stone = GH::Offers::ResolveDefinition(EGHAction::Trade, 1012, World);
            TestTrue(TEXT("仅在苔谷可交售石材"), Shops.Find(1012) && (Stone != nullptr) == (Id == TEXT("A2")));
            TestTrue(TEXT("异星不复制留守角色且背包无重置"), !Peers && Run->Slots == Layout.Slots &&
                Run->Version == Layout.Version);
            Travel->Visit(Run->Route[Run->Step - 1]);
            ++Run->Step;
        }
        else if (Run->Step == Run->Route.Num() + 1 && Id == Run->Route.Last() && Peers)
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
