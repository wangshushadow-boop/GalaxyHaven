#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Galaxy/GHGalaxyGameState.h"
#include "GHJourneyTest.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHCampTest.h"
#include "Quest/GHQuestCatalog.h"
#include "UI/Journey/GHCampWidgets.h"

namespace GH::JourneyTests
{
    struct FFreight final : FJourneyTest
    {
        explicit FFreight(FAutomationTestBase& InTest) : FJourneyTest(InTest, TEXT("Freight"), 300.) {}

        int32 DepartJournal = 0, DepartStock = 0;

        bool Advance(AGHPlanetCharacter* Pawn, UGHJourney* Journey, UGHInventoryComponent* Bag, double) override
        {
            auto* World = Pawn->GetWorld();
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            auto* Travel = Pawn->GetController()->FindComponentByClass<UGHPlanetTravel>();
            const auto& Stock = Bag->GetSnapshot();
            const auto& Log = Journey->State();
            if (!Game || !Travel || !Game->Planet().Terrain() || !Game->Catalogs().Quests().Version ||
                !Game->Catalogs().Offers().Recipes.Version || !AGHFieldStation::Ready(*World) ||
                Log.Revision < DepartJournal || Stock.Revision < DepartStock || !Pawn->Actions().Allows(EGHMotion::Interact))
                return false;

            constexpr int32 Freight = 5011, Apprentice = 5014, Carpenter = 5015;
            const auto& Here = Game->GetChart().Generation.PlanetId;
            const Camp::FVisit Visit{Journey, FGHActorIntent(*Pawn)};
            const auto& Sites = Game->Planet().Terrain()->Landmarks();
            const int32 Wood = Stock.Quantity(Inventory::Wood), Planks = Stock.Quantity(Inventory::Plank);
            const auto& Shipment = Log.Quest.Get(Freight);
            const auto Fly = [&](const TCHAR* To)
            {
                if (!ApproachMarker(*Pawn, Sites.Port, 190.) || !AGHFieldStation::AtPort(*Pawn)) return false;
                DepartJournal = Log.Revision;
                DepartStock = Stock.Revision;
                Travel->Visit(To);
                ++Step;
                return false;
            };
            const auto Click = [&](int32 Id, int32 Next)
            {
                const auto& Catalog = Game->Catalogs().Quests();
                if (const auto* Offer = Catalog.Find(Id))
                {
                    auto Old = Visit;
                    ++Old.Actor.Life;
                    if (!Camp::RejectsStaleClick(Camp::QuestRow(Old, *Offer, Catalog.Version), Camp::QuestTag(Id), *Journey))
                        return Fail(TEXT("复活后旧委托仍能接取或交单"));
                }
                if (!Camp::ClickQuest(Camp::Entries(Visit, Action::Accept), Id)) return Fail(TEXT("委托入口未开放"));
                return Wait(*Journey, Journey->LastRequest().Id, Next);
            };

            if (Step == 0 || Step == 12 || Step == 15)
            {
                if (Here != (Step == 0 ? TEXT("A1") : Step == 12 ? TEXT("C") : TEXT("B1"))) return false;
                if (!Step && Wood != 8) return false;
                if (!ApproachMarker(*Pawn, Sites.Service, 310.) || !AGHFieldStation::Nearby(*Pawn)) return false;
                return Send(*Journey, Action::Open, Step + 1);
            }
            if (!IsValid(Log.Camp)) return false;
            if (Step >= 8 && Step < 17 && (Planks != 1 || Wood || Log.Wallet.Balance != 20 ||
                Shipment.Stage != EGHQuest::Ready || Shipment.Material != Inventory::Plank ||
                Shipment.Origin != TEXT("A1") || Shipment.Destination != TEXT("B1") ||
                Shipment.Target != 3 || Shipment.Reward != 24))
                return Fail(TEXT("跨星货单、背包或余额发生漂移"));
            switch (Step)
            {
            case 1: return Wait(*Journey, Journey->SendDefinition(Action::Accept, Carpenter), 2, EExpect::NotReady);
            case 2: return Click(Apprentice, 3);
            case 3: return Wait(*Journey, Journey->SendWork(0, 2001), 4);
            case 4:
            {
                const auto& Order = Log.Production.Places[0].Order;
                if (Order.Stage != EGHOrder::Ready) return false;
                if (Order.DurationMs != (Planks ? 2700 : 3000) || Order.Consumed(Inventory::Wood) != 2)
                    return Fail(TEXT("加工未使用熟练度或正确配料"));
                return Wait(*Journey, Journey->SendWork(0, 0), 5);
            }
            case 5:
                if (Planks <= 0 || Planks > 4 || Wood != 8 - 2 * Planks) return Fail(TEXT("加工收支错误"));
                if (Planks == 1) return Click(Apprentice, 6);
                if (Planks == 4) return Click(Carpenter, 7);
                return Wait(*Journey, Journey->SendWork(0, 2001), 4);
            case 6: return Click(Carpenter, 3);
            case 7:
                if (!Log.Quest.Completed(Carpenter) || Log.Wallet.Balance != 20) return Fail(TEXT("制造链未结算"));
                return Click(Freight, 8);
            case 8: case 17: return Resend(*Journey, Journey->LastRequest(), Step + 1, EExpect::Replay);
            case 9: return Wait(*Journey, Journey->SendDefinition(Action::Accept, Freight), 10, EExpect::Refusal);
            case 10: case 13:
                if (Camp::ClickQuest(Camp::Entries(Visit, Action::Accept), Freight)) return Fail(TEXT("异地交货按钮可用"));
                return Wait(*Journey, Journey->SendDefinition(Action::TurnIn, Freight), Step + 1, EExpect::Blocked);
            case 11: return Fly(TEXT("C"));
            case 14: return Fly(TEXT("B1"));
            case 16: return Click(Freight, 17);
            case 18: return Wait(*Journey, Journey->SendDefinition(Action::TurnIn, Freight), 19, EExpect::Refusal);
            default:
                return (Here == TEXT("B1") && Log.Quest.Completed(Freight) && Log.Wallet.Balance == 44 &&
                    !Wood && Planks == 1) || Fail(TEXT("货运重复结算或重复扣货"));
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFreightNetworkTest, "GalaxyHaven.Network.Freight",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHFreightNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::JourneyTests::FFreight>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{ return Run->Tick(); }));
    return true;
}
#endif
