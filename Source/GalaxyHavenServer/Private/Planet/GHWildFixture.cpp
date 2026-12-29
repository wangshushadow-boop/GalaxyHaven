#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

// 成本和战斗夹具保留固定随机流及指定站位。仅玩家相对靶位允许进入预留区。
bool UGHWildlife::PlaceFixture(int32 Index, const AGHPlanetCharacter* Near)
{
    using GH::Planet::HomeCenter;
    using GH::AI::Ground;
    using GH::AI::FSpawnPose;
    auto& World = *GetWorld();
    if (!IsCurrent(Scene.Get()) || !Herd.IsValidIndex(Index)) return false;
    const auto& Species = World.GetGameState<AGHGalaxyGameState>()->Catalogs().Monsters().WildMonsterIds;
    if (Herd[Index].Beast.IsValid() || Species.IsEmpty()) return false;
    const bool bInPack = Herd[Index].bInPack;
    const bool bPair = bInPack || bFieldTargets;
    const bool bTarget = bPair || bArcheryTest || (bFightTest && Index == 0);
    if (bTarget && (!IsValid(Near) || Near->GetWorld() != &World || !Near->IsPlayerControlled() || Near->Health() <= 0))
        return false;
    const FVector Origin = bTarget ? Near->GetActorLocation() : FVector::ZeroVector;
    const int32 MonsterId = bPair ? 6101 : Species[Index % Species.Num()];
    for (int32 Attempt = 0; Attempt < 32; ++Attempt)
    {
        FVector Up = Random.VRand();
        if (bPair)
        {
            const double Offset = ((Attempt + 1) / 2) * (Attempt % 2 ? 11.25 : -11.25);
            const double Yaw = (Index == 0 ? -90. : 35.) + Offset;
            const FVector Forward = Near->GetActorForwardVector().RotateAngleAxis(Yaw, Near->GetActorUpVector());
            Up = (Origin - HomeCenter + Forward * 750.).GetSafeNormal();
        }
        else if (bArcheryTest)
        {
            // 从角色前方向两侧寻找约 21 米外的可见落点，保留实际地表、遮挡和飞行时间。
            const double Yaw = ((Attempt + 1) / 2) * (Attempt % 2 ? 11.25 : -11.25);
            const FVector Forward = Near->GetActorForwardVector().RotateAngleAxis(Yaw, Near->GetActorUpVector());
            Up = (Origin - HomeCenter + Forward * 2150.).GetSafeNormal();
        }
        else if (bTarget)
            Up = (Origin - HomeCenter - Near->GetActorRightVector() * 700.).GetSafeNormal();
        auto Result = ProbeSpawn(Up, FVector::ForwardVector, nullptr,
            bTarget ? ESpawnSite::Target : ESpawnSite::Fixture);
        if (!Result.IsType<FSpawnPose>()) continue;
        const auto& Point = Result.Get<FSpawnPose>().CenterCm;
        FVector Heading = Random.VRand();
        if (bInPack)
        {
            if (!GH::Combat::HasSightLine(World, Point, Origin, Near->GetActorUpVector(),
                FCollisionQueryParams(SCENE_QUERY_STAT(PackHuntSpawn), true, Near))) continue;
            Heading = Origin - Point;
        }
        if (bArcheryTest)
        {
            const FVector Start = Origin + Near->GetActorUpVector() * 40.;
            Heading = Point - Origin;
            // 单个可见点可能位于狭窄山脊，前后都没有可走的地面。预检游荡及追击路段。
            const FVector Tangent = FVector::VectorPlaneProject(Heading, Up).GetSafeNormal();
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(WildArchery), true, Near);
            bool Passable = true;
            for (int32 Offset = -640; Offset <= 200; Offset += 40)
            {
                const FVector Along = (Point - HomeCenter + Tangent * Offset).GetSafeNormal();
                FVector Sample;
                if (!Ground(World, Along, Radius + 2000., Radius - 1800., Sample) ||
                    World.LineTraceTestByChannel(Start, Sample, ECC_Visibility, Query))
                {
                    Passable = false;
                    break;
                }
            }
            if (!Passable) continue;
        }
        if (!CommitBirth(Index, MonsterId, {Point, Heading})) return false;
        if (bArcheryTest)
        {
            Herd[Index].Speed = 60.;
            Herd[Index].Steps = 100;
            UE_LOG(LogTemp, Display, TEXT("WildArchery spawn range=%.1f"), FVector::Dist(Point, Origin));
        }
        return true;
    }
    return false;
}
#endif
