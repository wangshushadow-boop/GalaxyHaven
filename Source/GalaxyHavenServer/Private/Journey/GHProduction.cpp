#include "Journey/GHJourneyHandlers.h"
#include "Journey/GHJourneyPlans.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    // 先限定候选的距离，再检查整个工作台足迹。偶数根并排时允许落在两件的接缝上。
    static bool SelectMillSite(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State, FMillSite& Site)
    {
        double Distance = FMath::Square(GH::Debug::Read(Player.GetWorld(),EGHParam::MillReach));
        const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
        const auto* World = Player.GetWorld();
        FCollisionObjectQueryParams Objects;
        Objects.AddObjectTypesToQuery(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        for (const auto& Piece : State.Structures().Pieces())
        {
            const auto Surface = AGHFieldStation::MillPose(Piece);
            if (!Surface) continue;
            for (double Shift : {0.,-10.,10.})
            {
                auto Pose = *Surface;
                Pose.AddToTranslation(Pose.GetUnitAxis(EAxis::Y)*Shift);
                const FVector P = Pose.GetLocation();
                const double D = FVector::DistSquared(Player.GetActorLocation(),P);
                if (D > Distance) continue;
                const FVector Center = P + Pose.GetUnitAxis(EAxis::Z)*AGHFieldStation::WorkHeight;
                if (World->OverlapAnyTestByObjectType(Center,Pose.GetRotation(),Objects,
                    FCollisionShape::MakeBox(AGHFieldStation::WorkExtent())) ||
                    World->LineTraceTestByChannel(Eye,Center,ECC_Visibility,
                        FCollisionQueryParams(SCENE_QUERY_STAT(ReachMill),true,&Player))) continue;
                TArray<int32> Supports;
                if (!AGHFieldStation::MillSupport(Pose,State.Structures().Pieces(),Supports) || !Supports.Contains(Piece.Id))
                    continue;
                Site.FloorId = Piece.Id;
                Distance = D;
                Site.Transform = Pose;
                Site.Supports = MoveTemp(Supports);
            }
        }
        return Site.FloorId != 0;
    }

    R PlanProduction(const FContext& C, FChange& Change)
    {
        const auto& J = C.Journal;
        const auto& Intent = C.Intent;
        auto& Bag = Change.Bag.GetValue();
        const auto* World = C.Player.GetWorld();
        if (Intent.Action == A::BuildMill)
        {
            if (J.Mill) return R::Already;
            if (!CanStartOrder(J.Order.Stage)) return R::Busy;
            if (Intent.Building != C.State.Structures().Revision()) return R::Stale;
            if (!SelectMillSite(C.Player, C.State, Change.Mill.Emplace())) return R::NoFloor;
            return Recipe(C.Selection.Line, Bag, World);
        }

        const bool bCollect = Intent.Action == A::Collect;
        // 失厂后保留开工时的设施编号，改在营地取件。
        const bool bAtMill = bCollect ? J.Order.FacilityId && J.Mill : IsValid(J.Mill);
        const auto* Station = bAtMill ? J.Mill.Get() : J.Camp.Get();
        if (!IsValid(Station) || !Station->InReach(C.Player)) return R::TooFar;
        if (bAtMill && !Station->HasSupport()) return R::Stale;
        if (Intent.OrderId != J.Order.Id || Intent.OrderStage != J.Order.Stage) return R::Stale;

        auto& Next = Change.Order.Emplace(J.Order);
        if (bCollect) return CollectOrder(Next, Bag);
        if (J.Order.Id == MAX_int32) return R::Busy;
        const auto Status = StartOrder(C.Selection.Line, Station->FacilityId, Bag, Next, World);
        if (Status != R::Success) return Status;
        Next.EndTime = C.State.GetServerWorldTimeSeconds() + Next.DurationMs / 1000.;
        ++Next.Id;
        return R::Success;
    }
}
