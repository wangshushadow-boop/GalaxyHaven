#include "Galaxy/GHGalaxySubsystem.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"

void UGHGalaxySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client)
    {
        return;
    }

    std::optional<uint32> Seed = GH::Galaxy::DefaultSeed;
    if (const TCHAR* Option = InWorld.URL.GetOption(TEXT("GalaxySeed="), nullptr))
    {
        Seed = GH::Galaxy::ParseSeed(TCHAR_TO_UTF8(Option));
    }
    PublicMap = Seed ? GH::Galaxy::Generate(*Seed) : std::nullopt;
    if (auto* State = InWorld.GetGameState<AGHGalaxyGameState>())
    {
        State->PublishChart();
    }
    if (!PublicMap)
    {
        UE_LOG(LogTemp, Error, TEXT("公共星图生成失败，请检查种子和星位配置"));
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven GalaxySeed=%u Planets=%d Routes=%d"),
           *Seed, int32(PublicMap->Planets.size()), int32(PublicMap->Routes.size()));
}
