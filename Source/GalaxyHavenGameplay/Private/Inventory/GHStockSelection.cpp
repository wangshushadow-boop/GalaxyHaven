#include "Inventory/GHStock.h"
#include "Building/GHPartShape.h"
#include "Building/GHConstruction.h"

namespace GH::Stock
{
    EGHShape Choose(TConstArrayView<int32> Counts, uint8 Material, double RequiredCm, EGHShape Lock)
    {
        if (Counts.Num() != SlotCount || !ValidMaterial(Material) || !FMath::IsFinite(RequiredCm) ||
            RequiredCm <= 0.) return EGHShape::None;
        for (const auto& Row : Building::Module::Catalog())
            if ((Lock == EGHShape::None || Lock == Row.Shape) &&
                Row.Size.Z + UE_DOUBLE_SMALL_NUMBER >= RequiredCm && Counts[Index(Material,Row.Shape)] > 0)
                return Row.Shape;
        return EGHShape::None;
    }

    bool ReserveGroup(TArray<int32>& Counts, TArray<Building::FPiece>& Members, Building::FConstructionCost& Cost)
    {
        using namespace Building::Module;
        if (Members.IsEmpty() || Counts.Num() != SlotCount) return false;
        auto Trial = Counts;
        auto Quote = Cost;
        TArray<FGHPartSpec,TInlineAllocator<8>> Specs;
        Specs.Reserve(Members.Num());
        for (const auto& P : Members)
        {
            if (!ValidSpec(P.Spec)) return false;
            auto& S = Specs.Add_GetRef(P.Spec);
            // 复制已截短的方材，换毛坯时仅移动整格。原有中间格点相对端头保持不变。
            const double Start = FMath::Fmod(S.StartCm,double(PitchCm));
            const double End = Start+SpanCm(S);
            const auto Shape = Choose(Trial,S.Material,End);
            if (Shape == EGHShape::None) return false;
            if (S.Shape != Shape)
            {
                S.Shape = Shape;
                S.StartCm = Start;
                S.EndCm = FMath::IsNearlyEqual(End,StockCm(Shape),UE_DOUBLE_SMALL_NUMBER) ? 0. : End;
            }
            if (!Quote.AddModule(S)) return false;
            --Trial[Index(S.Material,S.Shape)];
        }
        for (int32 I = 0; I < Members.Num(); ++I) Members[I].Spec = Specs[I];
        Counts = MoveTemp(Trial);
        Cost = Quote;
        return true;
    }

    bool PlanSpan(TConstArrayView<int32> Counts, uint8 Material, double LengthCm,
        TArray<FSegment>& Result, EGHShape Lock)
    {
        using namespace Building::Module;
        const auto Shapes = Catalog();
        if (Counts.Num() != SlotCount || !ValidMaterial(Material) || !FMath::IsFinite(LengthCm) ||
            LengthCm <= ContactToleranceCm || LengthCm > Building::Construction::MaxPieces * Shapes.Last().Size.Z)
            return false;
        if (const auto One = Choose(Counts,Material,LengthCm,Lock); One != EGHShape::None)
        {
            Result = {{One,0.,LengthCm}};
            return true;
        }

        // 四档长度互为整倍数。按损耗从小到大枚举总长，同一总长优先大规格以减少接缝。
        const int32 Target = FMath::CeilToInt((LengthCm-UE_DOUBLE_SMALL_NUMBER)/PitchCm);
        const int32 Longest = Shapes.Last().Size.Z / PitchCm;
        for (int32 Total = Target; Total < Target + Longest; ++Total)
        {
            int32 Left = Total;
            int32 Pieces = 0;
            std::array<int32,LengthCount> Selected{};
            for (int32 I = LengthCount-1; I >= 0 && Left; --I)
            {
                if (Lock != EGHShape::None && Lock != Shapes[I].Shape) continue;
                const int32 Units = Shapes[I].Size.Z / PitchCm;
                Selected[I] = FMath::Clamp(Counts[Index(Material,Shapes[I].Shape)],0,Left / Units);
                Pieces += Selected[I];
                Left -= Selected[I] * Units;
            }
            if (Left || Pieces > Building::Construction::MaxPieces) continue;

            Result.Reset(Pieces);
            double Start = 0.;
            for (int32 I = LengthCount-1; I >= 0; --I)
            for (int32 J = 0; J < Selected[I]; ++J)
            {
                const double End = Start + Shapes[I].Size.Z;
                Result.Add({Shapes[I].Shape,Start,End});
                Start = End;
            }
            // 尾段短到低于几何精度时，把最后一道接缝往前挪半格。
            auto& Last = Result.Last();
            if (Result.Num() > 1 && LengthCm-Last.StartCm <= ContactToleranceCm)
            {
                Last.StartCm -= PitchCm*.5;
                Result.Last(1).EndCm = Last.StartCm;
            }
            Last.EndCm = LengthCm;
            return true;
        }
        return false;
    }
}
