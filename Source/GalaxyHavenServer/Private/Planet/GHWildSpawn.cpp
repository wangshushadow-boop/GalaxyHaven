#include "Planet/GHWildlife.h"
#include "Planet/GHPlanetCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHWildBeast.h"

namespace
{
    using GH::AI::ESpawnReject;
    using GH::AI::FSpawnPose;
    using GH::AI::FSpawnResult;

    FSpawnResult SpawnRejected(ESpawnReject Reason)
    {
        return FSpawnResult(TInPlaceType<ESpawnReject>{}, Reason);
    }

    bool SpawnBlocked(UWorld& World, const FVector& Center, const AGHWildBeast* Self,
        const FCollisionResponseParams& Responses)
    {
        return World.OverlapBlockingTestByChannel(Center, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(GH::AI::WildClearance),
            FCollisionQueryParams(SCENE_QUERY_STAT(WildSpawn), true, Self), Responses);
    }

    FRotator SpawnRotation(const GH::Planet::FPlanetFrame& Coordinates, const FSpawnPose& Pose)
    {
        return FRotationMatrix::MakeFromZX(Coordinates.UpAt(Pose.CenterCm), Pose.Forward).Rotator();
    }
}

FSpawnResult UGHWildlife::ProbeSurface(FVector Up, FVector Heading, ESpawnSite Site) const
{
    auto& World = *GetWorld();
    if (!IsCurrent(Scene.Get()) || !Up.IsNormalized() || Heading.ContainsNaN())
        return SpawnRejected(ESpawnReject::Invalid);
    const auto& Coordinates = Habitat->Frame();
    const auto Field = Habitat->Terrain();
    if (!Field) return SpawnRejected(ESpawnReject::Invalid);
    const double Floor = Radius + Field->SurfaceHeight(Up) * 100.;
    const double Top = (Field->OuterRadius() + 1.) * 100.;
    if (!Scene->EnsureMovement(Coordinates.CenterCm + Up * Top, Coordinates.CenterCm + Up * (Floor - 200.),
        AGHWildBeast::BodyHeight + GH::AI::WildClearance)) return SpawnRejected(ESpawnReject::Pending);
    FVector Center;
    if (!GH::AI::Ground(World, Coordinates, Up, Top, Floor - 200., Center))
        return SpawnRejected(ESpawnReject::Support);
    const FVector FootM = Coordinates.ToLocal(Center - Up * AGHWildBeast::BodyHeight);
    if (GH::Planet::Protected(World, Center, GH::AI::WildClearance) ||
        (Site != ESpawnSite::Target && Field->IsReserved(FootM))) return SpawnRejected(ESpawnReject::Reserved);
    if (Site == ESpawnSite::Natural)
    {
        const auto Env = Field->Environment(Up);
        if (Env.River > 0. || Env.Lake > 0.) return SpawnRejected(ESpawnReject::Water);
    }

    FVector Forward = FVector::VectorPlaneProject(Heading, Up).GetSafeNormal();
    if (Forward.IsZero())
    {
        FVector Other;
        Up.FindBestAxisVectors(Forward, Other);
    }
    return FSpawnResult(TInPlaceType<FSpawnPose>{}, FSpawnPose{Center, Forward});
}

UGHWildlife::EHomeStatus UGHWildlife::InspectRest(const FRest& Rest) const
{
    if (!IsCurrent(Scene.Get()) || !Habitat->Terrain()) return EHomeStatus::Invalid;
    if (!Rest.Pose) return EHomeStatus::Rebind;
    const auto& Point = Rest.Pose->CenterCm;
    if (!Scene->EnsureMovement(Point, Point, AGHWildBeast::BodyHeight + GH::AI::WildClearance))
        return EHomeStatus::Pending;
    if (!Rest.Health) return EHomeStatus::Valid;

    // 施工埋住原位置时另找落脚点。临时占用只等待，不挪动休眠中的个体。
    auto& World = *GetWorld();
    if (Habitat->IsSolidAt(Point) ||
        SpawnBlocked(World, Point, nullptr, GH::AI::FixedSurfaceResponses())) return EHomeStatus::Rebind;
    if (!Clear(Point, nullptr, 210.) || SpawnBlocked(World, Point, nullptr, FCollisionResponseParams::DefaultResponseParam))
        return EHomeStatus::Pending;
    return EHomeStatus::Valid;
}

FSpawnResult UGHWildlife::CheckSpace(FSpawnResult Surface, const AGHWildBeast* Self) const
{
    if (Surface.IsType<ESpawnReject>()) return Surface;
    const auto& Center = Surface.Get<FSpawnPose>().CenterCm;
    if (SpawnBlocked(*GetWorld(), Center, Self, FCollisionResponseParams::DefaultResponseParam))
        return SpawnRejected(SpawnBlocked(*GetWorld(), Center, Self, GH::AI::FixedSurfaceResponses()) ?
            ESpawnReject::Fixed : ESpawnReject::Overlap);
    if (!Clear(Center, Self, Self ? 210. : 800.)) return SpawnRejected(ESpawnReject::Crowd);
    return Surface;
}

FSpawnResult UGHWildlife::ProbeSpawn(FVector Up, FVector Heading, const AGHWildBeast* Self, ESpawnSite Site) const
{
    return CheckSpace(ProbeSurface(Up, Heading, Site), Self);
}

void UGHWildlife::BeginLife(FWalker& Walker)
{
    if (Walker.Permit)
    {
        Pack.Release(*Walker.Permit);
        Walker.Permit.Reset();
    }
    Walker.Encounter.Open(Walker.Beast->Encounter());
    Walker.ResetPursuit();
    Walker.RetryAt = Walker.FallSpeed = Walker.Turn = 0.;
    Walker.Steps = Random.RandRange(30, 75);
    Walker.Speed = PatrolSpeed();
}

bool UGHWildlife::CommitBirth(int32 Index, int32 MonsterId, const FSpawnPose& Pose)
{
    const auto* Active = Scene.Get();
    const auto SlotOpen = [&] { return IsCurrent(Active) && Herd.IsValidIndex(Index) && !Herd[Index].Beast.IsValid(); };
    if (!SlotOpen()) return false;
    const FTransform Transform(SpawnRotation(Habitat->Frame(), Pose), Pose.CenterCm);
    auto* Beast = GetWorld()->SpawnActorDeferred<AGHWildBeast>(AGHWildBeast::StaticClass(), Transform);
    if (!IsValid(Beast)) return false;
    if (!SlotOpen())
    {
        Beast->Destroy();
        return false;
    }
    Beast->Number = uint8(Index + 1);
    Beast->DefinitionId = MonsterId;
    bool bWatchWindup = Herd[Index].bInPack;
#if !UE_BUILD_SHIPPING
    bWatchWindup |= TraceNumber == Beast->GetNumber();
#endif
    if (bWatchWindup) Beast->WindupEnded.BindUObject(this, &ThisClass::OnWindupEnded);
    if (FieldHunt.TracksAssists()) Beast->DirectHit.BindUObject(this, &ThisClass::OnDirectHit);
    Beast->Defeated.BindUObject(this, &ThisClass::OnDefeated);
    Beast->FinishSpawning(Transform);
    if (!IsValid(Beast)) return false;
    if (!SlotOpen() ||
        Beast->GetWorld() != GetWorld() || !Beast->Definition() || Beast->MonsterId() != MonsterId ||
        Beast->Encounter() != 1 || Beast->Health() <= 0 || !Beast->GetActorLocation().Equals(Pose.CenterCm, .1))
    {
        Beast->Destroy();
        return false;
    }
    auto& Walker = Herd[Index];
    Walker.Beast = Beast;
    if (Walker.Rest)
    {
        // 同代唤醒沿用出生时的上限，跳过会回满生命、重置时钟或再次开启奖励的 SetPhase 和 BeginLife。
        const auto& Rest = *Walker.Rest;
        Beast->HitPoints = Rest.Health;
        Beast->LifeHealth = Rest.LifeHealth;
        Beast->Generation = Rest.Generation;
        Beast->CurrentPhase = Rest.Phase;
        Beast->PhaseStart = Rest.PhaseStart;
        Beast->PhaseDuration = Rest.PhaseDuration;
        Beast->HealAfter = Rest.HealAfter;
        Walker.Rest.Reset();
        Beast->ForceNetUpdate();
    }
    else
    {
        if (!Walker.MonsterId) Walker.Home = Pose.CenterCm;
        BeginLife(Walker);
    }
    return true;
}

bool UGHWildlife::CommitRespawn(AGHWildBeast& Beast, const FSpawnPose& Pose, bool bRebind)
{
    const auto* Active = Scene.Get();
    const auto Generation = Beast.Encounter();
    auto* Walker = FindWalker(Beast);
    const auto CanCommit = [&]
    {
        return IsCurrent(Active) && IsValid(&Beast) && Walker && FindWalker(Beast) == Walker &&
            Beast.Phase() == EGHWildPhase::Down && !Beast.Health() && Beast.Encounter() == Generation &&
            Generation < MAX_int32 && Beast.Definition() && Beast.Definition()->Health > 0;
    };
    if (!CanCommit() || !Beast.SetActorLocationAndRotation(Pose.CenterCm, SpawnRotation(Habitat->Frame(), Pose)) ||
        !CanCommit() || !Beast.GetActorLocation().Equals(Pose.CenterCm, .1)) return false;
    if (bRebind) Walker->Home = Pose.CenterCm;
    ++Beast.Generation;
    Beast.LifeHealth = Beast.Definition()->Health;
    Beast.SetPhase(EGHWildPhase::Roam);
    BeginLife(*Walker);
    return true;
}
