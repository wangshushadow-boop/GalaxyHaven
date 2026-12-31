#include "Planet/GHAntiGravity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Planet/GHPlanetCatalog.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHJourneyTest.h"
#include "Tests/GHSlateTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAntiGravityTest, "GalaxyHaven.Network.AntiGravity",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHAntiGravityTest::RunTest(const FString&)
{
    using namespace GH::SlateTests;
    struct FRun
    {
        double Deadline = FPlatformTime::Seconds() + 75.;
        int32 Step = 0;
        double Floor = 0.;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() > Run->Deadline)
        {
            SendWalkKey(EKeys::SpaceBar, false);
            SendWalkKey(EKeys::C, false);
            AddError(FString::Printf(TEXT("反重力测试超时，步骤 %d"), Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || !Bag || !Bag->GetSnapshot().Revision ||
            !Game || !Game->Planet().Terrain()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
            if (Peer->GetLocalRole() == ROLE_SimulatedProxy) Other = Peer;
        if (!Other || !Other->GetPlayerState()) return false;
        const bool bPilot = Pawn->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
        auto& Pilot = bPilot ? *Pawn : *Other;
        const auto& Move = *Pilot.GetCharacterMovement();
        const auto& Pack = Pilot.AntiGravity();
        const double Radius = Game->Planet().Frame().ToLocal(Pilot.GetActorLocation()).Size();
        if (!bPilot)
        {
            if (Pack.Active() && Move.IsFlying() && Pilot.GetVelocity().Dot(Pilot.GetActorUpVector()) > 100.)
                Run->Step = 1;
            if (!Run->Step || Pack.Active() || !Move.IsMovingOnGround()) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkAntiGravity OK pilot=0"));
            return true;
        }

        const auto& Layout = Bag->GetSnapshot().Layout;
        const auto Switch = [&]
        {
            Pilot.ShowToolFeedback(true, FText::GetEmpty(), 0.);
            SendWalkKey(EKeys::P, true);
            SendWalkKey(EKeys::P, false);
            ++Run->Step;
        };
        switch (Run->Step)
        {
        case 0:
            if (const auto View = PlanetView(); View && View->HasKeyboardFocus() && Move.IsMovingOnGround())
            {
                const auto& Planet = Game->Planet();
                const FVector Center = Planet.Frame().ToWorld(Planet.Terrain()->Landmarks().Plateau);
                const FVector Up = Planet.Frame().UpAt(Center);
                const FVector Rim = Center + Up * (GH::Planet::SafeRadiusCm + 60.);
                const FVector Outside = Rim + Up * 40.;
                const FVector Side = FRotationMatrix::MakeFromZ(Up).GetUnitAxis(EAxis::X) * 400.;
                if (!TestTrue(TEXT("胶囊端部侵入以及两端在外但中段擦过均被拒绝"),
                    Pilot.CrossesFlightExclusion(Rim, Rim) &&
                    !Pilot.CrossesFlightExclusion(Rim - Side, Rim - Side) &&
                    !Pilot.CrossesFlightExclusion(Rim + Side, Rim + Side) &&
                    Pilot.CrossesFlightExclusion(Rim - Side, Rim + Side) &&
                    !Pilot.CrossesFlightExclusion(Outside - Side, Outside + Side))) return true;
                Switch();
            }
            break;
        case 1:
        {
            if (!Pilot.WasToolRejected() || Pilot.GetToolFeedback().IsEmpty()) break;
            const auto* Item = GH::Pack::FindItem(TEXT("VoyagePack"));
            const int32 Source = Item ? Layout.EquipmentSource(Item->Entry) : INDEX_NONE;
            if (!TestTrue(TEXT("背包中持有但未穿戴不能起飞"), Source != INDEX_NONE && !Pack.Active())) return true;
            Bag->ServerMove(FGHActorIntent::From(Bag->GetOwner()), Source, GH::Pack::BackSlot, 1, Layout.Version);
            ++Run->Step;
            break;
        }
        case 2:
            if (Pack.EquippedPack()) Switch();
            break;
        case 3:
            if (Pilot.WasToolRejected() && !Pilot.GetToolFeedback().IsEmpty() &&
                TestFalse(TEXT("穿戴后仍禁止在星港台地起飞"), Pack.Active())) ++Run->Step;
            break;
        case 4:
        {
            const auto Trail = Game->Planet().Terrain()->ApproachTrail();
            if (Trail.Num() >= 3 && GH::JourneyTests::ApproachMarker(Pilot, Trail[1], 175.)) ++Run->Step;
            break;
        }
        case 5:
            if (GH::JourneyTests::ApproachMarker(Pilot, Game->Planet().Terrain()->Landmarks().Training, 185.) &&
                Move.IsMovingOnGround() && Pilot.CanFlyHere())
            {
                Run->Floor = Radius;
                Switch();
            }
            break;
        case 6:
            if (!Pack.Active() || !Move.IsFlying()) break;
            TestFalse(TEXT("空中不能换装"), Pilot.Actions().Allows(EGHMotion::Equip));
            SendWalkKey(EKeys::SpaceBar, true);
            ++Run->Step;
            break;
        case 7:
            if (Radius < Run->Floor + 2.) break;
            SendWalkKey(EKeys::SpaceBar, false);
            SendWalkKey(EKeys::C, true);
            ++Run->Step;
            break;
        case 8:
            if (Pack.Active() || !Move.IsMovingOnGround()) break;
            SendWalkKey(EKeys::C, false);
            TestTrue(TEXT("主动下降接地，剩余电量保留"), Pack.SecondsLeft() > 0. && Pack.SecondsLeft() < 8.);
            Switch();
            break;
        case 9:
            if (Pack.Active() && Move.IsFlying()) ++Run->Step;
            break;
        case 10:
            if (Pack.Active() || !Move.IsMovingOnGround() || Pack.SecondsLeft() < .3) break;
            TestTrue(TEXT("悬停耗尽后恢复球形重力并从零充电"), Pack.SecondsLeft() < 1. &&
                Radius < Run->Floor + .5 && Move.GetGravityDirection().Dot(Pilot.GetActorUpVector()) < -.99);
            UE_LOG(LogTemp, Display, TEXT("NetworkAntiGravity OK pilot=1"));
            return true;
        }
        return false;
    }));
    return true;
}
#endif
