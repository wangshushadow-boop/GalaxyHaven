#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Data/GHOfferCatalog.h"
#include "EngineUtils.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GHJourneyTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::JourneyTests
{
    // 甲用正式请求完成首航和采矿往返。乙不换世界，连续核对三次离开与重聚。
    struct FFirstFlight final : FJourneyTest
    {
        explicit FFirstFlight(FAutomationTestBase& InTest) : FJourneyTest(InTest, TEXT("PlanetTravel"), 420.)
        {
            bFirst = !FParse::Param(FCommandLine::Get(), TEXT("GHSecondPlayer"));
        }

        TWeakObjectPtr<AGHPlanetCharacter> Original;
        TArray<FGHBagSlot> Slots;
        int32 Copper = 0;
        bool bEquipping = false;

        bool Advance(AGHPlanetCharacter* Pawn, UGHJourney* Journey, UGHInventoryComponent* PackComponent, double) override
        {
            auto* World = Pawn->GetWorld();
            auto* Game = World->GetGameState<AGHGalaxyGameState>();
            auto* Travel = Pawn->GetController()->FindComponentByClass<UGHPlanetTravel>();
            if (!Game || !Travel || !Game->Planet().Terrain() || !Game->Catalogs().Quests().Version ||
                !Game->Catalogs().Offers().Shops.Version) return false;
            const auto& Chart = Game->GetChart();
            const auto& Id = Chart.Generation.PlanetId;
            const auto& Stock = PackComponent->GetSnapshot();
            const auto& Log = Journey->State();
            const auto& Task = Log.Quest.Get(Quests::FirstVoyage);
            const int32 Wood = Stock.Quantity(Inventory::Wood);
            int32 Peers = 0;
            for (TActorIterator<AGHPlanetCharacter> It(World); It; ++It)
                if (*It != Pawn && It->GetPlayerState()) ++Peers;
            if (!bFirst)
            {
                if (!Original.IsValid() && !Step) { Original = Pawn; Slots = Stock.Layout.Slots; }
                if (Id != TEXT("C") || Original.Get() != Pawn || Slots != Stock.Layout.Slots ||
                    Log.Wallet.Balance || Task.Progress) return Fail(TEXT("留守角色或个人资产变化"));
                if (Peers == (Step % 2 ? 0 : 1)) ++Step;
                return Step == 7;
            }
            const auto& Sites = Game->Planet().Terrain()->Landmarks();
            const auto Approach = [&](FVector PointM, double Range)
            {
                const FVector Delta = Game->Planet().Frame().ToWorld(PointM) - Pawn->GetActorLocation();
                if (Delta.Size() > Range)
                {
                    Pawn->AddMovementInput(FVector::VectorPlaneProject(Delta, Pawn->GetActorUpVector()).GetSafeNormal(), .65f);
                    return false;
                }
                return Pawn->GetVelocity().SizeSquared() < 100. && Pawn->Actions().Allows(EGHMotion::Interact);
            };
            const auto Fly = [&](const TCHAR* To)
            {
                if (Approach(Sites.Port, 190.) && AGHFieldStation::AtPort(*Pawn))
                {
                    Travel->Visit(To);
                    ++Step;
                    bEquipping = false;
                }
                return false;
            };
            const auto Open = [&]
            {
                if (!Approach(Sites.Service, 310.) || !AGHFieldStation::Nearby(*Pawn)) return false;
                return Send(*Journey, Action::Open, Step + 1);
            };
            if (Id == TEXT("C"))
            {
                if (Peers != 1 || !AGHFieldStation::Ready(*World)) return false;
                switch (Step)
                {
                case 0:
                {
                    const auto* Hill = Chart.Planets.FindByPredicate([](const auto& P){ return P.Id == TEXT("B1"); });
                    const auto* Valley = Chart.Planets.FindByPredicate([](const auto& P){ return P.Id == TEXT("A2"); });
                    if (!Chart.Homes.IsEmpty() || !Hill || !Hill->Resources.Contains(TEXT("富铜")) ||
                        !Valley || !Valley->Resources.Contains(TEXT("石材")) || Wood != 5 || Log.Wallet.Balance ||
                        AGHFieldStation::AtPort(*Pawn)) return Fail(TEXT("主星落点、初始资产或星图错误"));
                    return Open();
                }
                case 1: return Wait(*Journey, Journey->SendDefinition(Action::Accept, Quests::FirstVoyage), 2);
                case 2:
                    if (Task.Stage != EGHQuest::Active || Task.Progress) return Fail(TEXT("初始木材抵扣了进度"));
                    return Fly(TEXT("A1"));
                case 4:
                    if (Wood != 10 || Task.Stage != EGHQuest::Ready || Task.Progress != 5) return Fail(TEXT("返航进度丢失"));
                    return Open();
                case 5: return Wait(*Journey, Journey->SendDefinition(Action::TurnIn, Quests::FirstVoyage), 6);
                case 6:
                    if (Log.Wallet.Balance != 10 || Wood != 10) return Fail(TEXT("交单扣料或发奖错误"));
                    return Wait(*Journey, Journey->SendDefinition(Action::TurnIn, Quests::FirstVoyage), 7, EExpect::Refusal);
                case 7: return Wait(*Journey, Journey->SendDefinition(Action::Learn, Skills::DefaultDash), 8);
                case 8: return Wait(*Journey, Journey->SendDefinition(Action::Learn, Skills::DefaultDash), 9, EExpect::Refusal);
                case 9: return Wait(*Journey, Journey->SendDefinition(Action::Trade, 1002), 10);
                case 10:
                    if (Wood != 8 || Log.Wallet.Balance != 4 || !Log.Skills.Knows(Skills::DefaultDash))
                        return Fail(TEXT("首航结算不符"));
                    Slots = Stock.Layout.Slots;
                    return Fly(TEXT("A2"));
                case 12:
                    if (Stock.Layout.Slots != Slots) return Fail(TEXT("苔谷往返更改背包"));
                    return Fly(TEXT("B1"));
                case 14:
                    return (Copper > 0 && Stock.Quantity(Inventory::CopperOre) == Copper && Wood == 8 &&
                        Log.Wallet.Balance == 4 && Log.Skills.Knows(Skills::DefaultDash) &&
                        Task.Stage == EGHQuest::Claimed) || Fail(TEXT("采矿返航未保留物资或成长"));
                default: return false;
                }
            }
            if (Peers || !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
            const auto* Stone = Offers::ResolveDefinition(Action::Trade, 1012, World);
            if (!Game->Catalogs().Offers().Shops.Find(1012) || (Stone != nullptr) != (Id == TEXT("A2")))
                return Fail(TEXT("本地收购范围错误"));
            if (Step == 11 && Id == TEXT("A2")) return Fly(TEXT("C"));
            if ((Step == 3 && Id == TEXT("A1")) || (Step == 13 && Id == TEXT("B1")))
            {
                if (!bEquipping)
                {
                    Pawn->Hands().EquipEntry(Pack::EEntry::Tunnel);
                    bEquipping = true;
                    return false;
                }
                if (Step == 3 && (Wood != 10 || Task.Stage != EGHQuest::Ready)) return false;
                if (Step == 13)
                {
                    Copper = Stock.Quantity(Inventory::CopperOre);
                    if (Copper <= 0) return false;
                }
                return Fly(TEXT("C"));
            }
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetTravelNetworkTest, "GalaxyHaven.Network.PlanetTravel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPlanetTravelNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::JourneyTests::FFirstFlight>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
