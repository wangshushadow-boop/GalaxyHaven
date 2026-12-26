#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

namespace GH::Building
{
    EPlacement Validation::CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, bool bSnap, int32 IgnoreId, TConstArrayView<int32> Retired, FText* Hint)
    {
        if (!Part.Fixed() || !ValidPlacement(Part)) return EPlacement::Invalid;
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
                    if (Retired.Contains(Box->PieceIndex) || (IgnoreId > 0 && Other.Id == IgnoreId)) continue;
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

        for (const auto& Shape : Part.CollisionBoxes())
        {
            const double Skin = FMath::Min3(Settings.ContactSkinCm,.01,Shape.Extent.GetMin()*.1);
            Matches.Reset();
            World.OverlapMultiByObjectType(Matches,Pose.TransformPosition(Shape.Center),Pose.GetRotation(),
                Objects,FCollisionShape::MakeBox(Shape.Extent-FVector(Skin)));
            if (Blocked()) return EPlacement::Occupied;
        }
        // 无直接接地点的方材仍可通过整批结构中的相邻件获得支撑。
        const auto Result = Module::CheckGround(World,Part);
        return Result == EPlacement::NeedSupport ? EPlacement::Ready : Result;
    }

}
