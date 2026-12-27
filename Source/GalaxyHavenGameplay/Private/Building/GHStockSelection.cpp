#include "Building/GHStockSelection.h"
#include "Building/GHPartShape.h"
#include <numeric>

namespace GH::Stock
{
    namespace Rules = gametools::building;

    static Rules::SpanLayout Layout(const FGHBuildRequest& Request, double SpanCm)
    {
        return {SpanCm,{Request.SeamsCm.GetData(),size_t(Request.SeamsCm.Num())}};
    }

    static TInterval<double> Interval(std::optional<Rules::SpanInterval> Range)
    {
        return Range ? TInterval<double>(Range->start,Range->end) : TInterval<double>();
    }

    TInterval<double> SegmentRange(const FGHBuildRequest& Request, double SpanCm, int32 Index)
    {
        return Interval(Layout(Request,SpanCm).segment(size_t(Index)));
    }

    TInterval<double> SeamRange(const FGHBuildRequest& Request, double SpanCm, int32 Index)
    {
        using namespace Building::Module;
        const double Limit = Request.bAutoStock ? Catalog().Last().Size.Z : StockCm(Request.Spec.Shape);
        return Interval(Layout(Request,SpanCm).seam_range(size_t(Index),SeamMarginCm,Limit));
    }

    void MoveSeam(double& SeamCm, TInterval<double> Range, double TargetCm, bool bSnap)
    {
        const Rules::SpanInterval Bounds{Range.Min,Range.Max};
        if (const auto Target = Bounds.snap(TargetCm,Building::Module::PitchCm,bSnap ? 2. : 0.))
            SeamCm = *Target;
    }

    static Rules::StockView StockTable(TConstArrayView<int32> Counts)
    {
        if (Counts.Num() != SlotCount) return {};
        static const auto Lengths = []
        {
            std::array<int32,LengthCount> Units{};
            const auto Shapes = Building::Module::Catalog();
            for (int32 I = 0; I < LengthCount; ++I)
                Units[I] = Shapes[I].Size.Z / Building::Module::PitchCm;
            return Units;
        }();
        return {Lengths,{Counts.GetData(),SlotCount}};
    }

    static Rules::StockNeed StockNeed(uint8 Material, double LengthCm, EGHShape Lock = EGHShape::None)
    {
        using namespace Building::Module;
        const int32 Row = MaterialRow(Material);
        if (Row == INDEX_NONE || !FMath::IsFinite(LengthCm) || LengthCm <= 0. ||
            LengthCm > Building::Construction::MaxPieces * Catalog().Last().Size.Z) return {};
        const int32 Units = FMath::Max(1,FMath::CeilToInt32((LengthCm-UE_DOUBLE_SMALL_NUMBER)/PitchCm));
        Rules::StockNeed Need{Row,Units};
        if (Lock != EGHShape::None)
        {
            Need.lock = ShapeIndex(Lock);
            if (Need.lock == INDEX_NONE) return {};
        }
        return Need;
    }

    EGHShape Choose(TConstArrayView<int32> Counts, uint8 Material, double RequiredCm, EGHShape Lock)
    {
        const auto Choice = Rules::choose_stock(StockTable(Counts),StockNeed(Material,RequiredCm,Lock));
        return Choice ? Building::Module::Catalog()[*Choice].Shape : EGHShape::None;
    }

    bool FGroupQuote::Plan(TConstArrayView<int32> Counts, TConstArrayView<Building::FPiece> Members,
        Building::FConstructionCost& Cost)
    {
        using namespace Building::Module;
        Needs.Reset(Members.Num());
        for (const auto& P : Members)
        {
            if (!ValidSpec(P.Spec)) return false;
            // 换毛坯时只移动整格，保留截短后中间格点相对端头的位置。
            const double Start = FMath::Fmod(P.Spec.StartCm,double(PitchCm));
            Needs.Add(StockNeed(P.Spec.Material,Start + SpanCm(P.Spec)));
        }
        Choices.SetNumUninitialized(Members.Num(),EAllowShrinking::No);
        if (!Rules::plan_stock_group(StockTable(Counts),{Needs.GetData(),size_t(Needs.Num())},
            {Choices.GetData(),size_t(Choices.Num())},Remaining)) return false;

        // 只暂存需要替换的规格。接近端头的舍入也须通过实际构件的几何检查。
        Replacements.Reset();
        auto Quote = Cost;
        const auto Shapes = Catalog();
        for (int32 I = 0; I < Members.Num(); ++I)
        {
            auto S = Members[I].Spec;
            const auto& Row = Shapes[Choices[I]];
            if (S.Shape != Row.Shape)
            {
                const double Length = SpanCm(S);
                S.Shape = Row.Shape;
                S.StartCm = FMath::Fmod(S.StartCm,double(PitchCm));
                S.EndCm = S.StartCm + Length;
                if (FMath::IsNearlyEqual(S.EndCm,double(Row.Size.Z),UE_DOUBLE_SMALL_NUMBER)) S.EndCm = 0.;
                Replacements.Add({I,S.Shape,S.StartCm,S.EndCm});
            }
            if (!Quote.AddModule(S)) return false;
        }
        Cost = Quote;
        return true;
    }

    void FGroupQuote::Apply(TArrayView<Building::FPiece> Members) const
    {
        for (const auto& Change : Replacements)
        {
            auto& S = Members[Change.Index].Spec;
            S.Shape = Change.Shape;
            S.StartCm = Change.StartCm;
            S.EndCm = Change.EndCm;
        }
    }

    bool QuoteGroup(TConstArrayView<int32> Counts, TConstArrayView<Building::FPiece> Members,
        Building::FConstructionCost& Cost)
    {
        return FGroupQuote{}.Plan(Counts,Members,Cost);
    }

    bool PlanSpan(TConstArrayView<int32> Counts, uint8 Material, double LengthCm,
        TArray<FSegment>& Result, EGHShape Lock)
    {
        using namespace Building::Module;
        std::array<int32,LengthCount> Used;
        if (LengthCm <= ContactToleranceCm || !Rules::plan_stock_span(StockTable(Counts),StockNeed(Material,LengthCm,Lock),
            Building::Construction::MaxPieces,Used))
            return false;

        const auto Shapes = Catalog();
        Result.Reset(std::accumulate(Used.begin(),Used.end(),0));
        double Start = 0.;
        for (int32 I = LengthCount-1; I >= 0; --I)
        for (int32 J = 0; J < Used[I]; ++J)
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
}
