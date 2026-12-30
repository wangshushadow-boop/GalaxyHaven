#include "Home/GHHomeWorld.h"
#include "Home/GHHomeFixtures.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Home
{
    uint64 WorldVersion(const UWorld& World)
    {
        const auto* State = World.GetGameState<AGHGalaxyGameState>();
        if (!State) return 0;
        const auto& Site = State->Planet();
        return (uint64(Site.Revision()) << 32) | uint32(Site.Structures().Revision());
    }

    static bool SerializeWorld(UWorld& World, FArchive& Ar)
    {
        auto* State = World.GetGameState<AGHGalaxyGameState>();
        if (!State || !State->HasAuthority() || State->Planet().Role() != EGHPlanetRole::Home) return false;
        const auto& Chart = State->GetChart();
        constexpr uint32 WorldFormat = 1;
        uint32 Format = WorldFormat;
        auto Seed = Chart.Seed;
        auto G = Chart.Generation;
        // 调用方按产权实例选择记录。禁止把旧差量铺在不同种子、生成版本或地貌上。
        Ar << Format;
        if (Ar.IsError() || Format != WorldFormat) return false;
        Ar << Seed << G.PlanetId << G.DiameterM << G.TerrainSeed << G.TemplateId
           << G.ConfigCRC << G.GeneratorVersion << G.Candidate;
        return !Ar.IsError() && Seed == Chart.Seed && G == Chart.Generation &&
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
        if (Data.IsEmpty()) return true;
        FMemoryReaderView Ar(MakeMemoryView(Data));
        return SerializeWorld(World, Ar) && Ar.Tell() == Data.Num();
    }
}
