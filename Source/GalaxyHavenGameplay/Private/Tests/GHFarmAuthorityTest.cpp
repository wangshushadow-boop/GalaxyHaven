#include "Economy/GHCommerce.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Home/GHHome.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Planet/GHGroundTransfer.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"
#include "Production/GHFarmRules.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFarmAuthorityTest, "GalaxyHaven.Server.FarmAuthority",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFarmAuthorityTest::RunTest(const FString&)
{
    FString Save;
    FGuid Id;
    if (!FParse::Value(FCommandLine::Get(), TEXT("GHSaveTest="), Save) ||
        !FGuid::ParseExact(Save, EGuidFormats::Digits, Id) ||
        !FGHCharacterRecord::Read.IsBound() || !FGHCharacterRecord::Write.IsBound()) return false;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        bool bRequested = false;
        FGHActorIntent Departure;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 150.)
        {
            AddError(TEXT("正式家园农场测试超时"));
            return true;
        }
        FGHGalaxyHost* Host = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer &&
                (Host = FGHGalaxyHost::For(*Context.World()))) break;
        const auto* Slot = Host ? Host->Players.Find(0) : nullptr;
        auto* PC = Slot ? Slot->Online.Get() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (!Pawn || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
        const FString HomeId = TEXT("H2");
        const bool bHome = Slot->Current == HomeId;
        if (Run->Departure.Control && !bHome) return false;
        auto* World = PC->GetWorld();
        auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        auto* Station = AGHFieldStation::StationAt(*World, bHome ? EGHStationSite::Service : EGHStationSite::Port);
        if (!Session || !Session->IsBound() || !Bag || !Station) return false;
        const auto& Log = Session->State();
        const auto& Stock = Bag->GetSnapshot();
        const FGHActorIntent Before(*Pawn);
        if (bHome && !Bag->HasChest())
        {
            if (!TestTrue(TEXT("已进入自有正式家园"), GH::Planet::Role(*World) == EGHPlanetRole::Home &&
                GH::Home::Allowed(*PC, EGHHomeRight::Manage))) return true;
            // 正式家园的出生台地禁止建箱，先到保护区外建造，再回服务站经营。
            if (GH::Planet::Protected(*World, Pawn->GetActorLocation(), 100.))
            {
                const auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
                const auto Center = Planet.Frame().ToWorld(Planet.Terrain()->Landmarks().Plateau);
                auto Anchor = Station->GetActorTransform();
                Anchor.SetLocation(Center + Station->GetActorRightVector() * (GH::Planet::SafeRadiusCm + 400.));
                if (GH::Planet::TransferToGround(*Pawn, Anchor, true) == GH::Planet::EGroundTransfer::Blocked)
                {
                    AddError(TEXT("保护区外找不到建箱落点"));
                    return true;
                }
                return false;
            }
            Bag->ServerBuildChest(Before, Stock.Revision, Bag->ChestCost());
            auto Next = Stock;
            Next.Chest[GH::Inventory::Soil] = GH::Farm::BuildCost;
            ++Next.Revision;
            if (!TestTrue(TEXT("私人箱内备足一次建田材料"), Bag->HasChest() &&
                Bag->CommitSnapshot(MoveTemp(Next), Stock.Revision, Stock.Layout.Version, []{},
                    GH::Inventory::EGrant::Chest) == EGHResult::Success)) return true;
        }
        if (!Station->InReach(*Pawn))
        {
            auto Anchor = Station->GetActorTransform();
            Anchor.AddToTranslation(-Station->GetActorRightVector() * 140.);
            GH::Planet::TransferToGround(*Pawn, Anchor, true);
            return false;
        }
        if (!bHome)
        {
            auto* Home = PC->FindComponentByClass<UGHHomeComponent>();
            auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
            const auto* Site = Home ? Home->Find(HomeId) : nullptr;
            if (!TestTrue(TEXT("主星可办理正式家园租约"), Site && Travel && Slot->Current == Host->Entry)) return true;
            if (!Run->bRequested)
            {
                auto Wallet = Log.Wallet;
                Wallet.Balance = Site->Rent;
                Session->CommitWallet(Wallet);
                Home->ServerRequest(HomeId, EGHHomeAction::Rent, TEXT("Home"), Site->Revision, Log.Revision);
                Run->bRequested = true;
                return false;
            }
            if (!Site->bOwner || !Site->bCanVisit) return false;
            FGHFlightPlan Plan;
            Plan.ToRevision = Site->Revision;
            Plan.Quantity = GH::Transit::Payload(Stock, Log);
            Run->Departure = Before;
            Travel->ServerVisit(Before, HomeId, Plan);
            return false;
        }
        auto* Market = PC->FindComponentByClass<UGHCommerceComponent>();
        if (!TestNotNull(TEXT("经营入口已注册"), Market)) return true;
        Session->EnterCamp(*Station);
        FGHCommerceRequest Order;
        Order.Action = EGHCommerceAction::Farm;
        Order.FarmAction = EGHFarmAction::BuildField;
        Order.FarmTerms = FGHFarmTerms::Current();
        Order.Assets = FGHAssetVersion(Log, Stock);
        PC->UnPossess();
        PC->Possess(Pawn);
        const FGHActorIntent Current(*Pawn);
        if (!TestTrue(TEXT("同角色同生命重新接管，原报价仍有效"), Current.Resolve(PC) == Pawn &&
            Current.Life == Before.Life && Current.Control != Before.Control &&
            Order.Assets == FGHAssetVersion(Log, Stock))) return true;
        // 沿用同一笔有效报价，每次只替换一个授权条件。
        auto OldLife = Current, OldPawn = Current;
        --OldLife.Life;
        OldPawn.Source = Run->Departure.Source;
        for (const auto& Stale : {Before, OldLife, OldPawn})
        {
            Market->ServerRequest(Stale, Order);
            if (!TestTrue(TEXT("旧控制、旧生命或原星角色不能建田或扣料"), Log.Production.Farm.Empty() &&
                Stock.Chest[GH::Inventory::Soil] == GH::Farm::BuildCost && Order.Assets == FGHAssetVersion(Log, Stock))) return true;
        }
        Market->ServerRequest(Current, Order);
        TestTrue(TEXT("本次接管以同一报价建田，仅结算一次"), Log.Production.Farm.Field.bBuilt &&
            !Stock.Chest[GH::Inventory::Soil] && Stock.Revision == Order.Assets.Inventory + 1 &&
            Log.Revision == Order.Assets.Journal + 1);
        FGHCharacterRecord Saved;
        const auto* Site = FGHCharacterRecord::Read.Execute(Host->Seed, PC->AuthenticatedSlot(), Saved) ?
            Saved.Assets.Find(HomeId) : nullptr;
        TestTrue(TEXT("农田及扣料共同入库"), Site && Site->Farm.Field.bBuilt && Site->Chest == Stock.Chest);
        return true;
    }));
    return true;
}
#endif
