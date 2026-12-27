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

    AGHFieldStation* SelectOrderStation(const FGHJournal& Journal, EGHAction Action)
    {
        // 营地工单仍在营地领取。失厂时保留工单的设施编号，改在营地取件或退料。
        if (Action == A::Collect)
            return Journal.Order.FacilityId && Journal.Mill ? Journal.Mill.Get() : Journal.Camp.Get();
        if (Action == A::StartRecipe)
            return IsValid(Journal.Mill) ? Journal.Mill.Get() : Journal.Camp.Get();
        return nullptr;
    }

    R CheckOrderAccess(const AGHPlanetCharacter& Actor, const AGHFieldStation* Station,
        const FGHJournal& Journal, int32 OrderId, EGHOrder Stage)
    {
        if (!IsValid(Station) || !Station->InReach(Actor)) return R::TooFar;
        if (Station == Journal.Mill.Get() && !Station->HasSupport()) return R::Stale;
        if (OrderId != Journal.Order.Id || Stage != Journal.Order.Stage) return R::Stale;
        return R::Success;
    }

    R PlanOrder(const AGHFieldStation& Station, FGHProductionOrder& Order, A Action,
        const FSelection& Selection, FGHInventorySnapshot& Bag, const UWorld* World)
    {
        // 领取只认开工时锁定的投入产出，即使当前目录或报价已改变。
        if (Action == A::Collect) return CollectOrder(Order, Bag);
        if (Action != A::StartRecipe) return R::Invalid;
        if (Selection.Result != R::Success) return Selection.Result;
        if (Order.Id == MAX_int32) return R::Busy;
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!State) return R::Invalid;
        const auto Status = StartOrder(Selection.Line, Station.FacilityId, Bag, Order, World);
        if (Status != R::Success) return Status;
        Order.EndTime = State->GetServerWorldTimeSeconds() + Order.DurationMs / 1000.;
        ++Order.Id;
        return R::Success;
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

        const auto* Station = SelectOrderStation(J, Intent.Action);
        const auto Access = CheckOrderAccess(C.Player, Station, J, Intent.OrderId, Intent.OrderStage);
        if (Access != R::Success) return Access;
        return PlanOrder(*Station, Change.Order.Emplace(J.Order), Intent.Action, C.Selection, Bag, World);
    }
}
