#include "Building/GHWinch.h"

namespace GH::Building
{
    namespace
    {
        // 射线命中点保留原值。只把用于判定材料归属的采样点沿法线内退一毫米。
        constexpr double ProbeDepth = .1;
        constexpr double EdgeTolerance = .01;

        bool CanAnchor(const FPiece& Part)
        {
            return Part.Id > 0 && Part.GroupId >= 0 && Part.GroupId <= Part.Id &&
                !Part.bRemoved && (Part.Fixed() || Part.GroupId > 0) && Part.Kind <= EPart::Decor && Part.Kind != EPart::Block;
        }

        bool InsideBox(FVector Local, FVector Extent)
        {
            return FMath::Abs(Local.X) <= Extent.X + EdgeTolerance &&
                FMath::Abs(Local.Y) <= Extent.Y + EdgeTolerance &&
                FMath::Abs(Local.Z) <= Extent.Z + EdgeTolerance;
        }

        bool InsideSolid(const FPiece& Part, FVector Local)
        {
            if (Part.Drill.Edited())
                return Part.Drill.Boxes.ContainsByPredicate([&](const FBox& Box)
                {
                    return InsideBox(Local - Box.GetCenter(), Box.GetExtent());
                });
            if (Part.Kind != EPart::StairDeck && Part.Kind != EPart::Stairs) return InsideBox(Local, Part.Extent());
            return Part.CollisionBoxes().ContainsByPredicate([&](const auto& Box)
            {
                return InsideBox(Local - Box.Center, Box.Extent);
            });
        }

        bool InsideCell(FVector Local, int32 Cell)
        {
            const FVector Half = FVector(Wall::Thickness,Wall::CellWidth,Wall::CellHeight) * .5;
            return InsideBox(Local - Wall::CellCenter(Cell), Half);
        }

        bool OwnsCell(const FPiece& Part, int32 Cell)
        {
            if (Wall::OwnsCover(Part.Cells, Part.WallCover, Cell)) return true;
            if (Part.Cells.IsEmpty()) return !Part.WallId && Wall::Original(Cell);
            return Part.Cells.Num() == Wall::Count && Part.Cells[Cell] == 1;
        }

        int32 AnchorCell(const FPiece& Part, FVector Probe)
        {
            if (!Wall::InBounds(Probe)) return INDEX_NONE;
            const int32 Row = FMath::FloorToInt(Probe.Z / Wall::CellHeight + Wall::OriginalRows * .5);
            const int32 Col = FMath::FloorToInt(Probe.Y / Wall::CellWidth + Wall::Columns * .5);
            // 正面命中恰落在边或角时，量化结果可能是空格，只允许改选同样接触该点的实心格。
            for (int32 Y : {Row,Row-1,Row+1})
            for (int32 X : {Col,Col-1,Col+1})
            {
                if (X < 0 || X >= Wall::Columns || Y < 0 || Y >= Wall::Rows) continue;
                const int32 Cell = Y * Wall::Columns + X;
                if (OwnsCell(Part,Cell) && InsideCell(Probe,Cell)) return Cell;
            }
            return INDEX_NONE;
        }
    }

    double WinchTension(double Stretch, double Rate, double InvMass, double MaxForce)
    {
        if (Stretch <= 0 || MaxForce <= 0 || InvMass < 0 || !FMath::IsFinite(Stretch) ||
            !FMath::IsFinite(Rate) || !FMath::IsFinite(InvMass) || !FMath::IsFinite(MaxForce)) return 0;
        // 角频率 7/s，临界阻尼。两端固定时按卷筒等效质量加载，轻小残片额外限制相对加速度。
        const double Mass = InvMass > 0 ? 1. / InvMass : 260.;
        const double Limit = InvMass > 0 ? FMath::Min(MaxForce, Mass * 2800.) : MaxForce;
        return FMath::Clamp(Mass * (49. * Stretch + 14. * Rate), 0., Limit);
    }

    bool HasWinchMaterial(const FPiece& Part, const FGHWinchPoint& Point)
    {
        return Part.Id == Point.Id && Part.GroupId == Point.GroupId && !Part.bRemoved &&
            (!Part.Drill.Edited() || InsideSolid(Part,Point.Local)) &&
            (Part.Kind != EPart::Wall || (Point.WallId == Part.OriginalId() && Point.Cell >= 0 &&
                Point.Cell < Wall::Count && OwnsCell(Part, Point.Cell)));
    }

    bool MakeWinchPoint(const FPiece& Part, FVector Local, FVector LocalNormal, FGHWinchPoint& Out)
    {
        if (!CanAnchor(Part) || Local.ContainsNaN() || LocalNormal.ContainsNaN() ||
            !FMath::IsFinite(LocalNormal.SizeSquared()) || !LocalNormal.Normalize()) return false;
        const FVector Probe = Local - LocalNormal * ProbeDepth;
        FGHWinchPoint Result;
        Result.Id = Part.Id;
        Result.GroupId = Part.GroupId;
        Result.Local = Local;
        if (Part.Kind == EPart::Wall)
        {
            if (Part.Drill.Edited() && (!InsideSolid(Part,Local) || !InsideSolid(Part,Probe))) return false;
            Result.WallId = Part.OriginalId();
            if (Result.WallId <= 0 || Result.WallId > Part.Id) return false;
            Result.Cell = AnchorCell(Part,Probe);
            if (Result.Cell == INDEX_NONE || !InsideCell(Local,Result.Cell)) return false;
        }
        else if (!InsideSolid(Part,Local) || !InsideSolid(Part,Probe)) return false;
        Out = Result;
        return true;
    }

    bool RemapWinchPoint(const TArray<FPiece>& Parts, FGHWinchPoint& Point, TConstArrayView<int32> Changed)
    {
        if (Point.Id <= 0 || Point.GroupId < 0 || Point.Local.ContainsNaN()) return false;
        const int32 Previous = Parts.IndexOfByPredicate([&](const FPiece& Part) { return Part.Id == Point.Id; });
        if (Previous == INDEX_NONE) return false;
        const auto& Old = Parts[Previous];
        if (Point.GroupId && Point.GroupId != Old.GroupId) return false;
        if (Old.Kind != EPart::Wall)
        {
            if (Point.WallId || Point.Cell != INDEX_NONE || !CanAnchor(Old) ||
                !InsideSolid(Old,Point.Local)) return false;
            Point.GroupId = Old.GroupId;
            return true;
        }
        if (Point.WallId <= 0 || Point.WallId != Old.OriginalId() || Point.Cell < 0 ||
            Point.Cell >= Wall::Count || !InsideCell(Point.Local,Point.Cell)) return false;
        if (CanAnchor(Old) && OwnsCell(Old,Point.Cell) && (!Old.Drill.Edited() || InsideSolid(Old,Point.Local)))
        {
            Point.GroupId = Old.GroupId;
            return true;
        }
        // 旧动态片只认原成员。静态片合并时原件会被标为已拆，必须按原墙和格号找新归属。
        if (Point.GroupId) return false;
        const FPiece* Owner = nullptr;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& Part = Parts[I];
            if (Part.Kind != EPart::Wall || Part.OriginalId() != Point.WallId || !CanAnchor(Part) ||
                Part.FloorId != Old.FloorId || Part.Slot != Old.Slot) continue;
            // 旧动态片可以与后来补回的静态材料占同一格。它不能接收本次被切掉的挂点。
            if (Part.GroupId && !Changed.Contains(I)) continue;
            if (!OwnsCell(Part,Point.Cell) || (Part.Drill.Edited() && !InsideSolid(Part,Point.Local))) continue;
            if (Owner) return false;
            Owner = &Part;
        }
        if (!Owner) return false;
        Point.Id = Owner->Id;
        Point.GroupId = Owner->GroupId;
        return true;
    }
}
