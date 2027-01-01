#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Building
{
    EPlacement Validation::CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, TConstArrayView<int32> Retired, FText* Hint)
    {
        if (!Part.Fixed() || !ValidPlacement(Part)) return EPlacement::Invalid;
        // 首次选星使用独立的候选地表。正式场景须先补齐碰撞，避免把缺块判成空地。
        const auto* State = World.GetGameState<AGHGalaxyGameState>();
        if (State && State->Planet().Role() == EGHPlanetRole::Home && State->Planet().Terrain())
        {
            // 按最终构件包围盒检查，避免用跨距或蓝图封死降落点与返程星港。
            const auto& Planet = State->Planet();
            const FVector Center = Planet.Frame().ToWorld(Planet.Terrain()->Landmarks().Plateau);
            if (Part.WorldBounds().ComputeSquaredDistanceToPoint(Center) <= FMath::Square(GH::Planet::SafeRadiusCm))
            {
                if (Hint) *Hint = INVTEXT("请在星港保护区外建造");
                return EPlacement::Protected;
            }
        }
        if (auto* Scene = State ? State->Planet().Scene() : nullptr; Scene && !Module::EnsurePart(Scene,Part))
            return EPlacement::Pending;
        FCollisionObjectQueryParams Objects;
        for (const auto Channel : {ECC_Pawn,ECC_PhysicsBody,ECC_WorldDynamic,ECC_WorldStatic})
            Objects.AddObjectTypesToQuery(Channel);
        const auto Pose = Part.Pose();
        TArray<FOverlapResult> Matches;
        const auto Blocked = [&]()
        {
            for (const auto& Match : Matches)
            {
                const auto* Component = Match.GetComponent();
                if (Component && Component->ComponentHasTag(TEXT("HomeSurface"))) continue;
                const auto* Box = Cast<UGHBuildingBox>(Component);
                if (Box && Pieces.IsValidIndex(Box->PieceIndex) && Pieces[Box->PieceIndex].Owns(Box))
                {
                    const auto& Other = Pieces[Box->PieceIndex];
                    if (Retired.Contains(Box->PieceIndex)) continue;
                    if (Other.Fixed() && Other.Kind == EPart::Module)
                    {
                        if (!IsDuplicate(Part,Other)) continue;
                        if (Hint) *Hint = FText::Format(NSLOCTEXT("GHBuilding","StockDuplicate",
                            "与方材 #{0} 完全重合，请调整位置或方向"),Other.Id);
                        return true;
                    }
                }
                if (Hint)
                {
                    if (Cast<AGHBuildingDebris>(Match.GetActor())) *Hint =
                        NSLOCTEXT("GHBuilding","DebrisOverlap","残件占用，请拆除或用绞盘拖走");
                    else if (Cast<APawn>(Match.GetActor())) *Hint =
                        NSLOCTEXT("GHBuilding","PlayerOverlap","角色占用，请离开建造范围");
                    else *Hint = NSLOCTEXT("GHBuilding","OtherOverlap","有物体占用，请先移开");
                }
                return true;
            }
            return false;
        };

        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            const FBox Shape = Part.LocalBox(I);
            const auto Extent = Shape.GetExtent();
            const double Skin = FMath::Min3(Settings.ContactSkinCm,.01,Extent.GetMin()*.1);
            Matches.Reset();
            World.OverlapMultiByObjectType(Matches,Pose.TransformPosition(Shape.GetCenter()),Pose.GetRotation(),
                Objects,FCollisionShape::MakeBox(Extent-FVector(Skin)));
            if (Blocked()) return EPlacement::Occupied;
        }
        // 无直接接地点的方材仍可通过整批结构中的相邻件获得支撑。
        const auto Result = Module::CheckGround(World,Part);
        return Result == EPlacement::NeedSupport ? EPlacement::Ready : Result;
    }

}
