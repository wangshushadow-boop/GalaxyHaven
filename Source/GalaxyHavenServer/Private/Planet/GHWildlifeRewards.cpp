#include "Planet/GHWildlife.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"

void UGHWildlife::OnDirectHit(AGHWildBeast& Beast, AGHPlanetCharacter& Player)
{
    if (auto* Walker = FindWalker(Beast))
        FieldHunt.Record(Walker->Encounter, Beast, Player);
}

void UGHWildlife::OnDefeated(AGHWildBeast& Beast, AGHPlanetCharacter& Killer, double DefeatTime)
{
    auto* Walker = FindWalker(Beast);
    if (!Walker) return;
    Walker->ResetPursuit();
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Game || !Scene.IsValid() || Game->Home().Scene() != Scene.Get() || !Scene->IsReady()) return;
    FieldHunt.Defeated(Walker->Encounter, Beast, Killer, DefeatTime, Game->Catalogs().Quests());
}
