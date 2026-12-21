#include "Building/GHPartShape.h"
#include "Building/GHConstruction.h"

namespace GH::Building::Module
{
    namespace
    {
        struct FRecipe
        {
            const TCHAR* Name;
            Inventory::EResource Main;
            Inventory::EResource Secondary;
            double KgPerM3;
            double Capacity;
        };

        // 毛料、制成品与现场配料均引用已有可取得资源。单项配方用 ResourceCount 表示无副料。
        const FRecipe* Recipe(uint8 Material)
        {
            using namespace Inventory;
            static constexpr FRecipe Rows[] = {
                {TEXT("木材"), Wood, ResourceCount, 500., 18.},
                {TEXT("石材"), Stone, ResourceCount, 2000., 60.},
                {TEXT("铁矿"), IronOre, ResourceCount, 2000., 60.},
                {TEXT("铜矿"), CopperOre, ResourceCount, 2000., 60.},
                {TEXT("木板"), Plank, ResourceCount, 420., 24.},
                {TEXT("金属"), Metal, ResourceCount, 1500., 84.},
                {TEXT("砖块"), Brick, ResourceCount, 1700., 45.},
                {TEXT("玻璃"), Stone, CopperOre, 1200., 12.},
                {TEXT("合金"), Metal, IronOre, 1000., 108.}
            };
            return Material && Material <= UE_ARRAY_COUNT(Rows) ? &Rows[Material-1] : nullptr;
        }

        double VolumeM3(TConstArrayView<Wall::FBoxPart> Boxes)
        {
            double Cm3 = 0.;
            for (const auto& B : Boxes) Cm3 += 8. * B.Extent.X * B.Extent.Y * B.Extent.Z;
            return Cm3 / 1000000.;
        }

        double DesignVolume(EGHShape Shape)
        {
            // 目录不随场景或战损变化，计价不在每帧重建弧面实体。
            static const TMap<EGHShape,double> Volumes = []
            {
                TMap<EGHShape,double> Result;
                FPiece P;
                P.Kind = EPart::Module;
                for (const auto& D : Catalog())
                {
                    P.Spec.Shape = D.Shape;
                    Result.Add(D.Shape,VolumeM3(Boxes(P)));
                }
                return Result;
            }();
            return Volumes.FindRef(Shape);
        }
    }

    FText MaterialName(uint8 Material)
    {
        const auto* Row = Recipe(Material);
        return Row ? FText::FromString(Row->Name) : FText::GetEmpty();
    }

    int32 Cost(FGHPartSpec Spec)
    {
        const double Volume = DesignVolume(Spec.Shape);
        if (!Recipe(Spec.Material) || Volume <= 0. || Spec.Finish > 1) return 0;
        return FMath::Max(1,FMath::CeilToInt(Volume * 5. - UE_SMALL_NUMBER));
    }

    void GetIngredients(FGHPartSpec Spec, Inventory::FAmounts& Result)
    {
        Result = {};
        if (const auto* Row = Recipe(Spec.Material))
        {
            const int32 Count = Cost(Spec);
            Result[Row->Main] = Count;
            if (Row->Secondary != Inventory::ResourceCount) Result[Row->Secondary] = (Count+1)/2;
        }
    }

    double Mass(const FPiece& Part)
    {
        const auto* Row = Recipe(Part.Spec.Material);
        if (!Row) return 0.;
        const double Volume = Part.Drill.Edited() ? VolumeM3(Part.CollisionBoxes()) : DesignVolume(Part.Spec.Shape);
        return Volume * Row->KgPerM3;
    }

    double CapacityKN(const FPiece& Part)
    {
        const auto* Row = Recipe(Part.Spec.Material);
        return Row ? Row->Capacity*Part.Drill.Remaining : 0.;
    }
}

bool GH::Building::FConstructionCost::AddModule(FGHPartSpec Spec)
{
    if (!Module::Cost(Spec)) return false;
    Inventory::FAmounts Need{};
    Module::GetIngredients(Spec, Need);
    auto Next = Changes;
    for (int32 I = 0; I < Inventory::ResourceCount; ++I)
    {
        if (int64(Changes[I])-Need[I] < -MAX_int32) return false;
        Next[I] -= Need[I];
    }
    Changes = Next;
    return true;
}
