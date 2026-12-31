#include "Galaxy/GHGalaxySubsystem.h"
#include "Galaxy/GHServerTime.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Engine/World.h"
#include "TimerManager.h"

GH::Time::FClock GH::Time::Clock;
GH::Time::FCalendar GH::Time::Calendar;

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
        const auto* Child = Cast<UGHPlanetGameInstance>(InWorld.GetGameInstance());
        Host = Child ? Child->Host : MakeShared<FGHGalaxyHost>();
        State->PublishChart();
        if (Host && PublicMap && State->Planet().Terrain() && !State->GetChart().bFailed)
        {
            const FString& Id = State->GetChart().Generation.PlanetId;
            if (!Child)
            {
                Host->Seed = *Seed;
                Host->Entry = Id;
                Host->BasePort = FGHGalaxyHost::ListeningPort(InWorld);
            }
            if (Host->Seed == *Seed && (!Child || Child->Planet == Id))
            {
                Host->Worlds.Add(Id, &InWorld);
                if (!Child && (GH::Home::LoadRegistry.IsBound() || GH::Coop::Read.IsBound()))
                {
                    AdvanceGalaxy();
                    FTimerHandle Timer;
                    InWorld.GetTimerManager().SetTimer(Timer, this, &UGHGalaxySubsystem::AdvanceGalaxy, 1.f, true);
                }
                // 开星时刷新已发布的预览，所选模板与直径始终取自真实世界。
                for (const auto& Pair : Host->Worlds)
                    if (const auto* World = Pair.Value.Get())
                        if (auto* Game = World->GetGameState<AGHGalaxyGameState>())
                        {
                            Game->Chart.DescribeSites(Game->Catalogs());
                            Game->ForceNetUpdate();
                        }
            }
        }
    }
    if (!PublicMap)
    {
        UE_LOG(LogTemp, Error, TEXT("公共星图生成失败，请检查种子和星位配置"));
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven GalaxySeed=%u Planets=%d Routes=%d"),
           *Seed, int32(PublicMap->Planets.size()), int32(PublicMap->Routes.size()));
}

void UGHGalaxySubsystem::AdvanceGalaxy()
{
    auto& Homes = Host->Homes;
    if (!Homes.Names.IsEmpty() || (GH::Home::LoadRegistry.IsBound() && GH::Home::LoadRegistry.Execute(Host->Seed, Homes)))
        Homes.Advance(GH::Time::Now());
    if (GH::Coop::Read.IsBound()) Host->AdvanceCoop();
}
