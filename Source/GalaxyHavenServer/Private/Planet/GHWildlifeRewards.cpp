#include "Planet/GHWildlife.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"

void UGHWildlife::OnDirectHit(AGHWildBeast& Beast, const FGHActorAuthority& Player)
{
    if (auto* Walker = FindWalker(Beast))
        FieldHunt.Record(Walker->Encounter, Beast, Player);
}

void UGHWildlife::OnDefeated(AGHWildBeast& Beast, const FGHActorAuthority& Killer, double DefeatTime)
{
    auto* Walker = FindWalker(Beast);
    if (!Walker) return;
    Walker->ResetPursuit();
    if (!IsCurrent(Scene.Get())) return;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    FieldHunt.Defeated(Walker->Encounter, Beast, Killer, DefeatTime, Game->Catalogs());
}
