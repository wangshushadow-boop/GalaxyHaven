#include "Journey/GHJourneyHandlers.h"
#include "EngineUtils.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    ERoute Route(EGHAction Action)
    {
        switch (Action)
        {
        case A::Open: return ERoute::Camp;
        case A::Hunt: return ERoute::Encounter;
        case A::Charge: case A::ReleaseCharge: case A::CancelCharge: return ERoute::Melee;
        case A::Guard: case A::MultiHit: return ERoute::Training;
        case A::Dash: return ERoute::Skill;
        case A::Mount: case A::Dismount: return ERoute::Mount;
        case A::Harvest: case A::Mine: return ERoute::Resource;
        case A::StockCraft: return ERoute::StockCraft;
        case A::StartRecipe: case A::Collect: case A::BuildMill: return ERoute::Production;
        case A::CraftRecipe: return ERoute::Craft;
        case A::Wear: case A::Remove: return ERoute::Equipment;
        case A::Accept: case A::TurnIn: return ERoute::Quest;
        case A::Loot: return ERoute::Reward;
        case A::Learn: return ERoute::Learning;
        case A::Trade: return ERoute::Trade;
        default: return ERoute::Invalid;
        }
    }

    static AGHFieldStation* OpenCamp(AGHPlanetCharacter& Player)
    {
        UWorld* World = Player.GetWorld();
        for (auto* Station : TActorRange<AGHFieldStation>(World))
            if (!Station->FloorId) return Station;

        const FVector Up = Player.GetActorUpVector();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(CampGround), true, &Player);
        for (int32 I = 0; I < 8; ++I)
        {
            const FVector P = Player.GetActorLocation() + Player.GetActorRightVector().RotateAngleAxis(45 * I, Up) * 200;
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, P + Up * 150, P - Up * 400, ECC_Visibility, Query) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Hit.ImpactNormal) < .8) continue;
            auto* Camp = World->SpawnActor<AGHFieldStation>(Hit.ImpactPoint, Player.GetActorRotation());
            if (!Camp) return nullptr;
            const FGuid Seed = FGuid::NewGuid();
            Camp->SessionSeed = (uint64(Seed.A) << 32) | Seed.B;
            return Camp;
        }
        return nullptr;
    }

    R CampAction(const FContext& C, AGHFieldStation*& Opened)
    {
        if (IsValid(C.Journal.Camp)) return R::Success;
        if (!C.Journal.CanAdvance(A::Open)) return R::Stale;
        Opened = OpenCamp(C.Player);
        return Opened ? R::Success : R::NoFloor;
    }
}
