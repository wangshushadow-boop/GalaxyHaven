#include "Facility/GHMillPlacement.h"
#include "Facility/GHFieldStation.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Facility
{
    // 先限定候选的距离，再检查整个工作台足迹。偶数根并排时允许落在两件的接缝上。
    EGHResult SelectMillSite(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State, FMillSite& Site)
    {
        if (!State.Planet().Structures().FootingsReady()) return EGHResult::NotReady;
        auto* Scene = State.Planet().Scene();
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
        for (const auto& Piece : State.Planet().Structures().Pieces())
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
                if (!AGHFieldStation::MillSupport(Pose,State.Planet().Structures().Pieces(),Supports) || !Supports.Contains(Piece.Id))
                    continue;
                Site.FloorId = Piece.Id;
                Distance = D;
                Site.Transform = Pose;
                Site.Supports = MoveTemp(Supports);
            }
        }
        if (MissingDistance <= Distance) return EGHResult::NotReady;
        return Site.FloorId ? EGHResult::Success : EGHResult::NoFloor;
    }
}
