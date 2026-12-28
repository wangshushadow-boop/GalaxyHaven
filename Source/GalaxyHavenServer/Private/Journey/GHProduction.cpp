#include "Journey/GHJourneyHandlers.h"
#include "Journey/GHJourneyPlans.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    // 先限定候选的距离，再检查整个工作台足迹。偶数根并排时允许落在两件的接缝上。
    static R SelectMillSite(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State, FMillSite& Site)
    {
        if (!State.Structures().FootingsReady()) return R::NotReady;
        auto* Scene = State.Home().Scene();
        double Distance = FMath::Square(GH::Debug::Read(Player.GetWorld(),EGHParam::MillReach));
        double MissingDistance = TNumericLimits<double>::Max();
        const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
        const FVector Half = AGHFieldStation::WorkExtent();
        const FBox Workspace(FVector(-Half.X,-Half.Y,0.), FVector(Half.X,Half.Y,AGHFieldStation::WorkHeight+Half.Z));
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
                // 一次覆盖支撑面、设备和视线。缺块时不能把较远的候选当成最近的空位。
                if (Scene && !Scene->EnsureArea(Workspace.TransformBy(Pose) + Eye, 1.))
                {
                    MissingDistance = FMath::Min(MissingDistance, D);
                    continue;
                }
                const FVector Center = P + Pose.GetUnitAxis(EAxis::Z)*AGHFieldStation::WorkHeight;
                if (World->OverlapAnyTestByObjectType(Center,Pose.GetRotation(),Objects,
                    FCollisionShape::MakeBox(Half)) ||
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
        if (MissingDistance <= Distance) return R::NotReady;
        return Site.FloorId ? R::Success : R::NoFloor;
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
        if (Station == Journal.Mill.Get())
        {
            const auto* State = Actor.GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (State && !State->Structures().FootingsReady()) return R::NotReady;
            if (!Station->HasSupport()) return R::Stale;
        }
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
            const auto Status = SelectMillSite(C.Player, C.State, Change.Mill.Emplace());
            if (Status != R::Success) return Status;
            return Recipe(C.Selection.Line, Bag, World);
        }

        const auto* Station = SelectOrderStation(J, Intent.Action);
        const auto Access = CheckOrderAccess(C.Player, Station, J, Intent.OrderId, Intent.OrderStage);
        if (Access != R::Success) return Access;
        return PlanOrder(*Station, Change.Order.Emplace(J.Order), Intent.Action, C.Selection, Bag, World);
    }
}
