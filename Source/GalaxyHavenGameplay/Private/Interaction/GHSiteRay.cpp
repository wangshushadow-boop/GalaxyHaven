#include "Interaction/GHSiteRay.h"
#include "Building/GHBuildingGrid.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

// 球外观察仍从真实视点检查首击。仅跳过不可能有地形、树干和固定件的远空区块。
static bool EnsureDistantSight(AGHHomeScene& Scene, const UGHPlanetInstance& Instance,
    FVector Eye, FVector Limit, double Margin)
{
    using namespace GH::Planet;
    const auto Terrain = Instance.Terrain();
    const auto* Grid = Instance.Structures().Grid();
    if (!Terrain || (!Grid && !Instance.Structures().Pieces().IsEmpty())) return false;
    constexpr double Chunk = FHomeTerrain::ChunkSize*100.;
    const FVector Direction = (Limit-Eye).GetSafeNormal();
    const double Length = (Limit-Eye).Size();
    double Front = (Instance.Frame().CenterCm-Eye).Dot(Direction) - Terrain->OuterRadius()*100.;
    if (Grid && Grid->Bounds().IsValid)
    {
        const FBox& Box = Grid->Bounds();
        Front = FMath::Min(Front,(Box.GetCenter()-Eye).Dot(Direction)-Box.GetExtent().Dot(Direction.GetAbs()));
    }
    // 额外留一块覆盖树干和临界面。近侧尚未就绪时先等待，避免穿过整颗星球申请背面区块。
    constexpr double Batch = 4.*Chunk;
    double Start = FMath::Max(0.,FMath::Min(Length,Front)-Chunk);
    while (Start+Batch < Length)
    {
        if (!Scene.EnsureSight(Eye+Direction*Start,Eye+Direction*(Start+Batch),Margin)) return false;
        Start += Batch;
    }
    return Scene.EnsureSight(Eye+Direction*Start,Limit,Margin);
}

namespace GH::Interaction
{
    FSiteRay::FSiteRay(const AGHPlanetCharacter& Player, FVector Origin, FVector Direction, FHitResult& Out, bool bComplex)
        : Pawn(Player), State(Player.GetWorld() ? Player.GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr),
          Scene(State ? State->Planet().Scene() : nullptr), Eye(Origin), Aim(Direction), Limit(Origin),
          Hit(Out), Query(SCENE_QUERY_STAT(SiteRay), bComplex, &Player)
    {
        Hit = {};
        if (Aim.ContainsNaN() || !Aim.Normalize()) Aim = FVector::ZeroVector;
    }

    bool FSiteRay::Cast(double Distance)
    {
        if (!Scene || !Scene->IsReady() || (!Pawn.HasAuthority() && !Pawn.IsLocallyControlled()) ||
            !Pawn.IsPlayerControlled() || Eye.ContainsNaN() || !Aim.IsNormalized() ||
            !FMath::IsFinite(Distance) || Distance <= 0.) return false;
        Length = Distance;
        Pawn.GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * Length, ECC_Visibility, Query);
        return true;
    }

    ESiteResult FSiteRay::Check(const FSiteArea& Area, double Margin, bool bDistant)
    {
        // 未命中或越界时，只预留到可操作球的出口。
        Limit = Hit.ImpactPoint;
        if (!Hit.bBlockingHit || !Area.Contains(Limit))
        {
            const auto Miss = Hit.bBlockingHit ? ESiteResult::TooFar : ESiteResult::Miss;
            const FVector Relative = Area.Center - Eye;
            const double Along = Relative.Dot(Aim);
            const double ChordSq = FMath::Square(Area.RadiusCm) - (Relative - Along * Aim).SizeSquared();
            if (ChordSq < 0.) return Miss;
            const double Exit = Along + FMath::Sqrt(ChordSq);
            if (Exit <= 0.) return Miss;
            Limit = Eye + Aim * FMath::Min(Hit.bBlockingHit ? double(Hit.Distance) : Length, Exit);
        }
        if (!(bDistant ? EnsureDistantSight(*Scene, State->Planet(), Eye, Limit, Margin) :
            Scene->EnsureSight(Eye, Limit, Margin)))
        {
            Hit = {};
            return ESiteResult::Pending;
        }
        bSightReady = true;
        if (!Hit.bBlockingHit) return ESiteResult::Miss;
        return Area.Contains(Hit.ImpactPoint) ? ESiteResult::Ready : ESiteResult::TooFar;
    }

    ESiteResult FSiteRay::CheckBody() const
    {
        const FVector From = Pawn.GetActorLocation() + Pawn.GetActorUpVector() * 50.;
        const FVector Target = Hit.ImpactPoint;
        if (!Scene->EnsureSight(From, Target, 1.))
        {
            Hit = {};
            return ESiteResult::Pending;
        }
        return Pawn.GetWorld()->LineTraceTestByChannel(From, Target + (From - Target).GetSafeNormal() * 5,
            ECC_Visibility, Query) ? ESiteResult::Blocked : ESiteResult::Ready;
    }
}
