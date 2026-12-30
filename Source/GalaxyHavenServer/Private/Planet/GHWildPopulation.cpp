#include "Planet/GHWildlife.h"
#include "Planet/GHPlanetCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"

namespace
{
    using GH::AI::FPlacementBatch;
    using GH::AI::FPopulationRules;
    using GH::AI::ESpawnReject;
    using GH::AI::FSpawnPose;
    using GH::Planet::FSurfaceSite;

    FVector SpawnHeading(uint32 Seed, int32 Slot, int32 Generation, int32 Site)
    {
        const uint32 Keys[] = {uint32(Slot), uint32(Generation), uint32(Site)};
        return FRandomStream(int32(GH::Planet::SiteTicket(Seed, "facing", Keys))).VRand();
    }
}

bool UGHWildlife::IsCurrent(const AGHHomeScene* Expected) const
{
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    return Expected && Scene.Get() == Expected && Expected->IsReady() && Game &&
        Habitat.Get() == &Game->Planet() && Habitat->Scene() == Expected;
}

bool UGHWildlife::StartPopulation()
{
    if (!IsCurrent(Scene.Get())) return false;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Field = Habitat->Terrain();
    if (!Field) return false;
    const FPopulationRules Rules{int32(GH::Debug::Read(GetWorld(), EGHParam::WildMin)),
        int32(GH::Debug::Read(GetWorld(), EGHParam::WildMax))};
    const auto Spec = GH::AI::MakePopulation(Field->WildlifeSeed(), Rules, Game->Catalogs().Monsters().WildMonsterIds);
    if (!Spec) return false;
#if WITH_DEV_AUTOMATION_TESTS
    if (bFightTest)
    {
        Herd.SetNum(Random.RandRange(Rules.MinCount, Rules.MaxCount));
        return true;
    }
#endif
    FirstSpecies = Spec->FirstSpecies;
    Herd.SetNum(Spec->Count);
    return true;
}

void UGHWildlife::PrepareBatch(FPlacementBatch& Batch, double Now)
{
    const double StartTime = FPlatformTime::Seconds();
    Batch.Round = PlacementRound++;
    Batch.Count = Herd.Num();
    if (!IsCurrent(Scene.Get())) return;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Field = Habitat->Terrain();
    const auto& Catalog = Game->Catalogs().Monsters();
    const auto& Ids = Catalog.WildMonsterIds;
    if (!Field || Ids.IsEmpty()) return;

    TArray<int32> Species;
    for (int32 I = 0; I < Herd.Num(); ++I)
        if (Herd[I].NeedsSite(Now))
            Species.AddUnique(Herd[I].MonsterId ? Herd[I].MonsterId : Ids[(FirstSpecies + I) % Ids.Num()]);

    Batch.Seed = Field->WildlifeSeed();
    Batch.RadiusM = Field->Radius();
    Batch.DetectionCm = HomeDetectionCm();
    auto Samples = Field->BuildSurfaceSites();
    if (GH::Planet::Role(*GetWorld()) == EGHPlanetRole::Resource)
        Samples.RemoveAll([&](const FSurfaceSite& Site)
        {
            return GH::Planet::Protected(*GetWorld(), Habitat->Frame().ToWorld(Site.FootM), GH::AI::WildClearance);
        });
    Batch.Candidates = Samples.Num();
    if (!Samples.IsEmpty())
        Batch.Orders = GH::AI::BuildOrders(GH::AI::BuildHabitats(*Field, Samples, &Batch.Stats.Habitat),
            Catalog, Species, Batch.Seed, Batch.Round);
    Batch.Stats.Elapsed = FPlatformTime::Seconds() - StartTime;
}

// 先按天然地貌分配整球巢位，只有玩家接近时才检查当前地表、建筑与占用。
bool UGHWildlife::ReserveSite(int32 Index, FPlacementBatch& Batch)
{
    if (!Herd.IsValidIndex(Index) || !Herd[Index].NeedsSite(GetWorld()->GetTimeSeconds()) || !IsCurrent(Scene.Get())) return false;
    const double StartTime = FPlatformTime::Seconds();
    auto& World = *GetWorld();
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    const auto& Ids = Game->Catalogs().Monsters().WildMonsterIds;
    const auto Field = Habitat->Terrain();
    if (!Field || Ids.IsEmpty()) return false;
    const int32 MonsterId = Herd[Index].MonsterId ? Herd[Index].MonsterId : Ids[(FirstSpecies + Index) % Ids.Num()];
    const auto& Coordinates = Habitat->Frame();
    // 换巢也避开自己的旧位置，避免再选回已确认失效的邻域。
    TArray<FVector, TInlineAllocator<64>> Occupied;
    for (const auto& Walker : Herd)
        if (Walker.MonsterId || Walker.Beast.IsValid()) Occupied.Add(Coordinates.UpAt(Walker.Home));

    const auto NaturalCenterM = [](const FSurfaceSite& Site)
    {
        return Site.FootM + Site.FootM.GetSafeNormal() * (AGHWildBeast::BodyHeight * .01);
    };
    const auto Visible = [&](const FSurfaceSite& Site)
    {
        const auto Up = Site.ApproachUp;
        const auto Eye = Up * (Field->Radius() + Field->SurfaceHeight(Up) + 1.4);
        const auto From = NaturalCenterM(Site);
        const int32 Steps = FMath::CeilToInt(FVector::Distance(From, Eye));
        for (int32 I = 1; I < Steps; ++I)
        {
            const FVector P = FMath::Lerp(From, Eye, double(I) / Steps);
            if (P.Size() <= Field->Radius() + Field->SurfaceHeight(P.GetSafeNormal())) return false;
        }
        return true;
    };
    const auto Choice = GH::AI::SelectSite(Batch, MonsterId, Index, Occupied, Visible);
    Batch.Stats.Elapsed += FPlatformTime::Seconds() - StartTime;
    if (!Choice) return false;
    auto& Walker = Herd[Index];
    Walker.Home = Coordinates.ToWorld(NaturalCenterM(Choice->Site));
    Walker.SiteId = Choice->Site.Id;
    Walker.MonsterId = MonsterId;
    Walker.RetryAt = 0.;
    if (bTrace) UE_LOG(LogTemp, Display, TEXT("Wildlife site id=%d monster=%d site=%d home=%.1f,%.1f,%.1f approachM=%.3f sight=%d"),
        Index + 1, MonsterId, Walker.SiteId, Walker.Home.X, Walker.Home.Y, Walker.Home.Z,
        FMath::IsFinite(Choice->Site.ApproachArcM) ? Choice->Site.ApproachArcM : -1., int32(Choice->bTrail));
    return true;
}

void UGHWildlife::ReportPopulation(const FPlacementBatch& B) const
{
    const auto& Stats = B.Stats;
    if ((!Stats.Selected && B.Round % 10) || !IsCurrent(Scene.Get())) return;
    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto Field = Habitat->Terrain();
    if (!Field || !Habitat->Node()) return;
    const FVector Plateau = Habitat->Frame().ToWorld(Field->Landmarks().Plateau);
    int32 Present = 0, Down = 0, Active = 0;
    TMap<int32, int32> Counts;
    for (const auto& Walker : Herd)
    {
        const auto* Beast = Walker.Beast.Get();
        if (Walker.SiteId == INDEX_NONE && !Beast) continue;
        ++Present;
        Active += Beast != nullptr;
        if (Beast ? Beast->Phase() == EGHWildPhase::Down : Walker.Rest && !Walker.Rest->Health) ++Down;
        ++Counts.FindOrAdd(Beast ? Beast->MonsterId() : Walker.MonsterId);
    }
    FString Species;
    for (const int32 Id : Game->Catalogs().Monsters().WildMonsterIds)
        Species += FString::Printf(TEXT(" species%d=%d"), Id, Counts.FindRef(Id));
    UE_LOG(LogTemp, Display, TEXT("WildPopulation round=%u target=%d candidates=%d eligible=%d selected=%d ")
        TEXT("present=%d alive=%d down=%d missing=%d active=%d priority=%d/%d trail=%d trailChecks=%d detectionCm=%.2f ")
        TEXT("priorityScope=batch seed=%u planet=%s algo=v3%s elapsedUs=%.1f plateau=%.1f,%.1f,%.1f"),
        B.Round, B.Count, B.Candidates, B.Orders ? B.Orders->Sites.Num() : 0, Stats.Selected,
        Present, Present - Down, Down, B.Count - Present, Active, Stats.Priority, B.Quota(), Stats.Trail, Stats.TrailChecks, B.DetectionCm, B.Seed,
        *Habitat->Node()->Id, *Species, Stats.Elapsed * 1.e6, Plateau.X, Plateau.Y, Plateau.Z);
    UE_LOG(LogTemp, Display, TEXT("WildReject reserved=%d water=%d steep=%d spacing=%d invalid=%d"),
        Stats.Habitat.Reserved, Stats.Habitat.Water, Stats.Habitat.Steep, Stats.Spacing, Stats.Invalid);
}

bool UGHWildlife::TryRespawn(FWalker& Walker)
{
    auto* Beast = Walker.Beast.Get();
    if (!Beast || Beast->Phase() != EGHWildPhase::Down || Beast->Health() ||
        Beast->Encounter() == MAX_int32 || FindWalker(*Beast) != &Walker || !IsCurrent(Scene.Get())) return false;
    EHomeStatus Status;
    const auto Pose = FindHome(Walker, Beast->GetNumber() - 1, Beast->Encounter() + 1, Status);
    if (Pose) return CommitRespawn(*Beast, *Pose, Status == EHomeStatus::Rebind);
    if (Status != EHomeStatus::Pending)
        TraceEvent(*Beast, TEXT("Respawn"), Status == EHomeStatus::Exhausted ? TEXT("HomeInvalid") : TEXT("HomeOccupied"), TEXT("Blocked"));
    RetryHome(Walker, Status);
    return false;
}

void UGHWildlife::RetryHome(FWalker& Walker, EHomeStatus Status)
{
    if (Status == EHomeStatus::Pending) return;
    Walker.RetryAt = GetWorld()->GetTimeSeconds() + 1.;
    if (Status != EHomeStatus::Exhausted || !Walker.MonsterId) return;
    // 原巢与两圈邻点均失效。下一轮重选天然巢，保留原物种、代次、生命及击败结算。
    Sleep(Walker);
    if (Walker.Rest) Walker.Rest->Pose.Reset();
    Walker.SiteId = INDEX_NONE;
}

// 初次激活、休眠位置被占和真正复活共用一套实地检查。候选缺块时保留原顺序等待。
TOptional<FSpawnPose> UGHWildlife::FindHome(const FWalker& Walker, int32 Index, int32 Generation, EHomeStatus& Status) const
{
    Status = EHomeStatus::Invalid;
    const auto* Beast = Walker.Beast.Get();
    if (!IsCurrent(Scene.Get())) return {};
    const auto& Coordinates = Habitat->Frame();
    const auto Field = Habitat->Terrain();
    if (!Field) return {};

    const FVector Up = Coordinates.UpAt(Walker.Home);
    if (!Up.IsNormalized()) return {};
    FVector X, Y;
    Up.FindBestAxisVectors(X, Y);
    const double Leash = GH::Debug::Read(GetWorld(), EGHParam::WildLeash);
    const uint32 Seed = Field->WildlifeSeed();
    const auto Heading = [&](int32 I) { return SpawnHeading(Seed, Index, Generation, I ? I : Walker.SiteId); };
    bool bRebind = false;
    int32 OccupiedCount = 0, UnusableCount = 0;
    TArray<FVector, TInlineAllocator<64>> Occupied;
    for (int32 I = 0; I <= 16; ++I)
    {
        FVector Direction = Up;
        if (I)
        {
            // 两圈各八向，外圈错开半个扇区。每次都从原巢心出发。
            const double Arc = (I <= 8 ? 3. : 8.) / Field->Radius();
            const double Angle = FMath::DegreesToRadians(((I - 1) % 8) * 45. + (I > 8 ? 22.5 : 0.));
            Direction = Up * FMath::Cos(Arc) + (X * FMath::Cos(Angle) + Y * FMath::Sin(Angle)) * FMath::Sin(Arc);
        }
        const auto Result = ProbeSpawn(Direction, Heading(I), Beast);
        if (Result.IsType<ESpawnReject>())
        {
            const auto Reason = Result.Get<ESpawnReject>();
            if (Reason == ESpawnReject::Pending) { Status = EHomeStatus::Pending; return {}; }
            if (Reason == ESpawnReject::Invalid) return {};
            if (Reason == ESpawnReject::Crowd || Reason == ESpawnReject::Overlap) ++OccupiedCount;
            else
            {
                if (I == 0) bRebind = true;
                ++UnusableCount;
            }
            continue;
        }
        const auto& Pose = Result.Get<FSpawnPose>();
        if (I == 0 && FVector::Dist(Pose.CenterCm, Walker.Home) > GH::AI::MaxStepHeight) bRebind = true;
        if (bRebind || (!Beast && !Walker.Rest))
        {
            if (Occupied.IsEmpty())
                for (const auto& Other : Herd)
                    if (&Other != &Walker && (Other.SiteId != INDEX_NONE || Other.Beast.IsValid()))
                        Occupied.Add(Coordinates.UpAt(Other.Home));
            const auto ClearHome = GH::Planet::MeetsSpacing(Direction, Occupied, Field->Radius(), FPopulationRules::GapM);
            if (!ClearHome) return {};
            if (!*ClearHome) { ++UnusableCount; continue; }
        }
        else if (FVector::DistSquared(Walker.Home, Pose.CenterCm) > Leash * Leash) continue;
        Status = bRebind ? EHomeStatus::Rebind : EHomeStatus::Valid;
        return Pose;
    }
    // 玩家、活动刚体或其它兽暂时占位时保留领地。只有整片失效才更换全局候选。
    Status = bRebind && !OccupiedCount ? EHomeStatus::Exhausted : EHomeStatus::Occupied;
    if (bTrace) UE_LOG(LogTemp, Display, TEXT("Wildlife blocked id=%d occupied=%d unusable=%d relocate=%d"),
        Index + 1, OccupiedCount, UnusableCount, int32(Status == EHomeStatus::Exhausted));
    return {};
}
