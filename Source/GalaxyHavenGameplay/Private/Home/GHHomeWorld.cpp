#include "Home/GHHomeWorld.h"
#include "Home/GHHomeStore.h"
#include "Home/GHHomeFixtures.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Home
{
    static bool Header(FArchive& Ar, uint32 Galaxy, FGHPlanetGeneration& G)
    {
        constexpr uint32 WorldFormat = 2;
        uint32 Format = WorldFormat, Seed = Galaxy;
        Ar << Format << Seed;
        if (Ar.IsError() || Format != WorldFormat || Seed != Galaxy) return false;
        Ar << G.PlanetId << G.DiameterM << G.TerrainSeed << G.TemplateId
           << G.ConfigCRC << G.GeneratorVersion << G.Candidate;
        return !Ar.IsError();
    }

    bool ReadGeneration(TConstArrayView<uint8> Data, uint32 Seed, FGHPlanetGeneration& Out)
    {
        if (Data.IsEmpty()) return false;
        FMemoryReaderView Ar(MakeMemoryView(Data));
        return Header(Ar, Seed, Out);
    }

    static bool SerializeWorld(UWorld& World, FArchive& Ar)
    {
        auto* State = World.GetGameState<AGHGalaxyGameState>();
        if (!State || !State->HasAuthority() || State->Planet().Role() != EGHPlanetRole::Home) return false;
        const auto& Chart = State->GetChart();
        auto G = Chart.Generation;
        return Header(Ar, Chart.Seed, G) && G == Chart.Generation &&
            State->Planet().SerializeChanges(Ar) && SerializeFixtures(World, Ar) && !Ar.IsError();
    }

    bool CaptureWorld(UWorld& World, TArray<uint8>& Out)
    {
        TArray<uint8> Bytes;
        FMemoryWriter Ar(Bytes);
        if (!SerializeWorld(World, Ar)) return false;
        Out = MoveTemp(Bytes);
        return true;
    }

    bool RestoreWorld(UWorld& World, TConstArrayView<uint8> Data)
    {
        if (Data.IsEmpty()) return false;
        FMemoryReaderView Ar(MakeMemoryView(Data));
        if (!SerializeWorld(World, Ar) || Ar.Tell() != Data.Num()) return false;
        World.GetGameState<AGHGalaxyGameState>()->Planet().MarkSaved();
        return true;
    }
}
