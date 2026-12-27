#include "Building/GHPartShape.h"
#include "Building/GHConstruction.h"

namespace GH::Stock
{
    namespace
    {
        struct FRecipe
        {
            const TCHAR* Name;
            Inventory::EResource Main;
            Inventory::EResource Secondary;
            double KgPerM3;
            double CapacityKN;
        };

        // 20 cm 基准方块各用一份所列原料。加工与返料始终按同一比例换算。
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
            static_assert(UE_ARRAY_COUNT(Rows) == MaterialCount);
            const int32 Row = MaterialRow(Material);
            return Row == INDEX_NONE ? nullptr : &Rows[Row];
        }
    }

    int32 Index(uint8 Material, EGHShape Shape)
    {
        const int32 Row = MaterialRow(Material);
        const int32 Column = Building::Module::ShapeIndex(Shape);
        return Row == INDEX_NONE || Column == INDEX_NONE ? INDEX_NONE : Row * LengthCount + Column;
    }

    bool GetIngredients(uint8 Material, EGHShape Shape, Inventory::FAmounts& Out)
    {
        if (Index(Material,Shape) == INDEX_NONE) return false;
        const auto& Row = *Recipe(Material);
        const int32 Units = FMath::RoundToInt(Building::Module::StockCm(Shape) / Building::Module::PitchCm);
        Out = {};
        Out[Row.Main] = Units;
        if (Row.Secondary != Inventory::ResourceCount) Out[Row.Secondary] = Units;
        return true;
    }
}

namespace GH::Building::Module
{
    FText MaterialName(uint8 Material)
    {
        const auto* Row = Stock::Recipe(Material);
        return Row ? FText::FromString(Row->Name) : FText::GetEmpty();
    }

    double CapacityKN(const FPiece& Part)
    {
        const auto* Row = Stock::Recipe(Part.Spec.Material);
        return Row ? Row->CapacityKN * Part.Drill.Remaining : 0.;
    }
}

double GH::Building::FPartGeometry::MassKg() const
{
    const auto* Row = Stock::Recipe(Spec.Material);
    return Row ? Module::VolumeCm3(*this) * Row->KgPerM3 / 1000000. : 0.;
}

bool GH::Building::FConstructionCost::AddModule(FGHPartSpec Spec)
{
    const int32 I = Stock::Index(Spec.Material,Spec.Shape);
    if (I == INDEX_NONE || !Module::ValidSpec(Spec) || Changes[I] <= -Stock::Capacity) return false;
    --Changes[I];
    return true;
}

bool GH::Building::FConstructionCost::Refund(const FPiece& Part)
{
    if (!Module::ValidSpec(Part.Spec)) return false;
    Inventory::FAmounts Units{};
    if (!Stock::GetIngredients(Part.Spec.Material, EGHShape::Cube, Units)) return false;
    const double Volume = Module::VolumeCm3(Part);
    if (!FMath::IsFinite(Volume) || Volume < 0.) return false;
    constexpr double Area = double(Module::PitchCm) * Module::PitchCm;
    const double Limit = Module::StockCm(Part.Spec.Shape) * Area;
    const int64 Amount = FMath::FloorToInt64(FMath::Min(Volume,Limit) * Stock::UnitsPerItem / (Area * Module::PitchCm));
    auto Next = Returns;
    for (int32 I = 0; I < Inventory::ResourceCount; ++I)
    {
        const int64 Delta = Amount * Units[I];
        if (Next[I] > MAX_int64 - Delta) return false;
        Next[I] += Delta;
    }
    Returns = Next;
    return true;
}
