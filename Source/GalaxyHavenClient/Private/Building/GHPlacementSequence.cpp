#include "Building/GHPlacementSequence.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

bool FPlacementSequence::InCoverage(const AGHPlanetCharacter& Pawn, const FGHBuildRequest& Request)
{
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    return State && Request.CoverageGeneration && Request.CoverageGeneration == State->Planet().LocalCoverage();
}

int32 FPlacementSequence::Submit(AGHPlanetCharacter& Pawn, const FGHBuildRequest& Request)
{
    if (Pending() || !InCoverage(Pawn, Request)) return 0;
    const int32 Operation = Pawn.Construction().SubmitBuild(Request);
    if (Operation)
    {
        SubmittedControl = Pawn.ControlId();
        Await(Operation, FPlatformTime::Seconds() + GH::Debug::Read(Pawn.GetWorld(), EGHParam::BuildReply), &Pawn);
    }
    return Operation;
}

void FPlacementSequence::Update(AGHPlanetCharacter& Pawn, APlayerController* Player)
{
    if (!Pending()) return;
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Bag = Player ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const int32 SceneRevision = State && State->Planet().Structures().IsReady() ? State->Planet().Structures().Revision() : INDEX_NONE;
    const int32 InventoryRevision = Bag ? Bag->GetSnapshot().Revision : INDEX_NONE;
    const auto* Current = Player && Player->GetPawn() == &Pawn && Pawn.MatchesControl(SubmittedControl) ? &Pawn : nullptr;
    auto& Component = Pawn.Construction();
    if (Poll(Component.GetBuildReply(), SceneRevision, InventoryRevision, FPlatformTime::Seconds(), Current))
        Component.ServerQueryBuild(SubmittedControl, Pending());
}
