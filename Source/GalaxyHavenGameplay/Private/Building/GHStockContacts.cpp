#include "Building/GHModulePlacement.h"
#include "Building/GHStockSolid.h"

namespace GH::Building::Module
{
    void Solid::Anchors(const FGHPartSpec& Spec, int32 Side, FGrid& Result)
    {
        Result.Reset();
        const double Half = SpanCm(Spec)*.5;
        if (FMath::Abs(Side) == 3)
        {
            Result.Add(FVector(0.,0.,Side > 0 ? Half : -Half));
            return;
        }
        if (!Side) return;
        const FVector P = FaceNormal(Spec,Side)*HalfWidth;
        // 侧面取原料每格的中心。截短只移除被切掉的格点，保留段不重新排格。
        const double Origin = Spec.StartCm+Half;
        const double First = FMath::FloorToInt(Spec.StartCm/PitchCm)*PitchCm+HalfWidth;
        const double End = EndCm(Spec);
        for (double Center = First; Center < End-UE_DOUBLE_SMALL_NUMBER; Center += PitchCm)
            if (Center > Spec.StartCm+UE_DOUBLE_SMALL_NUMBER)
                Result.Add(FVector(P.X,P.Y,Center-Origin));
        // 短料没有留下格心时，使用剩余侧面的中心。
        if (Result.IsEmpty()) Result.Add(P);
    }

    bool SnapPoint(const FPiece& Host, FVector WorldPoint, FVector WorldNormal, FVector& OutWorld, FSnapGuide* Guide)
    {
        if (Guide) Guide->Points.Reset();
        if (!Host.Fixed() || Host.Kind != EPart::Module || !ValidSpec(Host.Spec) ||
            WorldPoint.ContainsNaN() || !WorldNormal.IsNormalized()) return false;
        const auto Transform = Host.Pose();
        const auto Hit = Transform.InverseTransformPosition(WorldPoint);
        const int32 Face = Solid::FaceOf(Host.Spec,Transform.InverseTransformVectorNoScale(WorldNormal));
        Solid::FGrid Points;
        Solid::Anchors(Host.Spec,Face,Points);
        if (Guide) Guide->Points.Reserve(Points.Num());
        double Best = DBL_MAX;
        const FVector* Nearest = nullptr;
        for (const FVector& P : Points)
        {
            if (!Solid::Contains(Host,P)) continue;
            if (Guide) Guide->Points.Add(Transform.TransformPosition(P));
            // 端头优先级已在选面时处理，侧面只按实际距离选择最近的格点。
            const double Score = FVector::DistSquared(Hit,P);
            if (Score >= Best) continue;
            Best = Score;
            Nearest = &P;
        }
        if (!Nearest) return false;
        OutWorld = Transform.TransformPosition(*Nearest);
        if (Guide) Guide->Selected = OutWorld;
        return true;
    }

    static bool InFace(FVector P, const Solid::FFace& Face)
    {
        auto Prev = Face.Loop.Last();
        for (const auto& Next : Face.Loop)
        {
            const auto Out = (Next-Prev).Cross(Face.Normal);
            if ((P-Prev).Dot(Out) > ContactToleranceCm*Out.Size()) return false;
            Prev = Next;
        }
        return true;
    }

    static bool ContactPoint(const FGHPartSpec& A, const FGHPartSpec& B, const Solid::FFace& X,
        const Solid::FFace& Y, const FTransform& IntoA)
    {
        Solid::FGrid Left, Right;
        Solid::Anchors(A,X.Side,Left);
        Solid::Anchors(B,Y.Side,Right);
        for (auto& P : Right) P = IntoA.TransformPosition(P);
        for (const auto& P : Left)
        {
            if (!InFace(P,X) || !InFace(P,Y)) continue;
            if (Right.ContainsByPredicate([&](FVector Q){ return P.Equals(Q,ContactToleranceCm); })) return true;
        }
        return false;
    }

    static bool MakePatch(Solid::FOutline&& Polygon, FVector Normal, const FTransform& IntoFloor,
        FContactPatch& Out)
    {
        double Area = 0.;
        FVector Moment = FVector::ZeroVector;
        for (int32 I = 2; I < Polygon.Num(); ++I)
        {
            const auto Cross = (Polygon[I-1]-Polygon[0]).Cross(Polygon[I]-Polygon[0]);
            const double Weight = .5*Normal.Dot(Cross);
            Area += Weight;
            Moment += (Polygon[0]+Polygon[I-1]+Polygon[I])*(Weight/3.);
        }
        if (Area <= ContactToleranceCm*ContactToleranceCm) return false;
        Out.Normal = IntoFloor.TransformVectorNoScale(Normal);
        Out.Direction = Solid::PrimarySide(Out.Normal);
        Out.Area = Area;
        Out.Center = IntoFloor.TransformPosition(Moment/Area);
        for (auto& P : Polygon)
        {
            P = IntoFloor.TransformPosition(P);
            Out.Bounds += P;
        }
        Out.Outline = MoveTemp(Polygon);
        return true;
    }

    static bool IntersectFaces(const Solid::FFace& X, const Solid::FFace& Y, const FTransform& IntoFloor,
        FContactPatch& Out)
    {
        if (X.Normal.Dot(Y.Normal) > -1.+1.e-8) return false;
        const double Plane = X.Normal.Dot(X.Loop[0]);
        for (const auto& P : Y.Loop)
            if (FMath::Abs(X.Normal.Dot(P)-Plane) > ContactToleranceCm) return false;

        auto Polygon = X.Loop;
        auto Prev = Y.Loop.Last();
        for (const auto& P : Y.Loop)
        {
            const auto Outside = (P-Prev).Cross(Y.Normal).GetSafeNormal();
            Solid::Clip(Polygon,Outside,Outside.Dot(P));
            if (Polygon.Num() < 3) return false;
            Prev = P;
        }

        return MakePatch(MoveTemp(Polygon),X.Normal,IntoFloor,Out);
    }

    static bool ShareEdge(const FContactPatch& A, const FContactPatch& B)
    {
        if (!A.Normal.Equals(B.Normal,1.e-5)) return false;
        // 钻孔产生的相邻残面仅在共享一段线时属于同一接面，角点相遇不合组。
        FVector X = A.Outline.Last();
        for (const auto& Y : A.Outline)
        {
            const FVector Axis = (Y-X).GetSafeNormal();
            const double Length = (Y-X).Size();
            FVector U = B.Outline.Last();
            for (const auto& V : B.Outline)
            {
                if ((U-X).Cross(Axis).Size() <= ContactToleranceCm && (V-X).Cross(Axis).Size() <= ContactToleranceCm)
                {
                    const double P = (U-X).Dot(Axis), Q = (V-X).Dot(Axis);
                    if (FMath::Min(Length,FMath::Max(P,Q))-FMath::Max(0.,FMath::Min(P,Q)) > ContactToleranceCm)
                        return true;
                }
                U = V;
            }
            X = Y;
        }
        return false;
    }

    static void ClipToCell(Solid::FOutline& Polygon, const Solid::FCell& Cell)
    {
        for (const auto& Plane : Cell)
        {
            Solid::Clip(Polygon,Plane.Normal,Plane.Normal.Dot(Plane.Loop[0]));
            if (Polygon.IsEmpty()) return;
        }
    }

    // 先由分离轴排除共面、共边和分离的盒。裁出交集的真实顶点，斜穿时不能用两个外包盒的交集代替。
    static FBox OverlapBounds(const Solid::FCell& A, const Solid::FCell& B)
    {
        FBox Bounds(ForceInit);
        const auto Include = [&](const Solid::FCell& From, const Solid::FCell& Other)
        {
            for (const auto& Face : From)
            {
                auto Polygon = Face.Loop;
                ClipToCell(Polygon,Other);
                for (const auto& P : Polygon) Bounds += P;
            }
        };
        Include(A,B);
        Include(B,A);
        return Bounds;
    }

    struct FStockOverlap
    {
        FBox Bounds, RegionB;
    };

    // 一对穿插件只建立一个接头。取最大交叠区最薄方向的中截面，所有钻孔余块共用该平面，
    // 避免沿厚度拆成多层后重复计入承载面积。截面与贴面共用同一套面积、力臂和断裂计算。
    static void OverlapContact(TConstArrayView<FStockOverlap> Cells, const FGHPartSpec& SpecB,
        const FTransform& IntoA, const FTransform& IntoFloor, bool bReverse, FContactGroups& Out)
    {
        const FBox* Main = &Cells[0].Bounds;
        for (const auto& Cell : Cells)
            if (Cell.Bounds.GetVolume() > Main->GetVolume()) Main = &Cell.Bounds;
        const FVector Size = Main->GetSize();
        int32 Axis = Size.X <= Size.Y ? 0 : 1;
        if (Size.Z < Size[Axis]) Axis = 2;
        const double Level = Main->GetCenter()[Axis];
        const int32 Sign = (IntoA.GetLocation()[Axis] < 0.) != bReverse ? -1 : 1;
        FVector Normal = FVector::ZeroVector;
        Normal[Axis] = Sign;
        FContactPatches Joint;
        for (const auto& Cell : Cells)
        {
            // 半开区间让正好落在相邻余块分界的截面只算一次。
            if (Level < Cell.Bounds.Min[Axis] || Level >= Cell.Bounds.Max[Axis]) continue;
            auto Polygon = Solid::Rectangle(Cell.Bounds,Sign*(Axis+1));
            for (auto& P : Polygon) P[Axis] = Level;
            auto Right = Solid::Cell(SpecB,Cell.RegionB);
            Solid::Transform(Right,IntoA);
            ClipToCell(Polygon,Right);
            FContactPatch Patch;
            if (MakePatch(MoveTemp(Polygon),Normal,IntoFloor,Patch)) Joint.Add(MoveTemp(Patch));
        }
        if (!Joint.IsEmpty()) Out.Add(MoveTemp(Joint));
    }

    void ContactGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out)
    {
        Out.Reset();
        if (Lower.Kind != EPart::Module || Upper.Kind != EPart::Module ||
            !ValidSpec(Lower.Spec) || !ValidSpec(Upper.Spec)) return;
        // 固定交集的计算基准。反查邻接时只反转法线，接头的位置和范围保持不变。
        const bool bReverse = Lower.Id > Upper.Id;
        const auto& A = bReverse ? Upper : Lower;
        const auto& B = bReverse ? Lower : Upper;
        const auto IntoA = B.Pose().GetRelativeTransform(A.Pose());
        const auto IntoFloor = A.Pose().GetRelativeTransform(Upper.Floor);
        if (!Solid::Bounds(A.Spec).ExpandBy(ContactToleranceCm).Intersect(
            Solid::Bounds(B.Spec).TransformBy(IntoA))) return;

        TArray<FStockOverlap,TInlineAllocator<1>> Overlaps;
        TArray<bool,TInlineAllocator<2>> HasPoint;
        const auto TestCells = [&](const Solid::FCell& Left, const FBox& Region)
        {
            auto Right = Solid::Cell(B.Spec,Region);
            Solid::Transform(Right,IntoA);
            if (Solid::CellOverlap(Left,Right))
            {
                const FBox Bounds = OverlapBounds(Left,Right);
                if (Bounds.IsValid) Overlaps.Add({Bounds,Region});
                return;
            }
            for (const auto& X : Left)
            for (const auto& Y : Right)
            {
                FContactPatch Face;
                if (!X.Side || !Y.Side) continue;
                if (!IntersectFaces(bReverse ? Y : X,bReverse ? X : Y,IntoFloor,Face)) continue;
                const bool bAligned = ContactPoint(A.Spec,B.Spec,X,Y,IntoA);
                int32 Group = INDEX_NONE;
                for (int32 I = 0; I < Out.Num(); ++I)
                {
                    if (!Out[I].ContainsByPredicate([&](const auto& P){ return ShareEdge(P,Face); })) continue;
                    if (Group == INDEX_NONE) Group = I;
                    else
                    {
                        HasPoint[Group] |= HasPoint[I];
                        HasPoint.RemoveAt(I);
                        Out[Group].Append(Out[I]);
                        Out.RemoveAt(I--,1,EAllowShrinking::No);
                    }
                }
                if (Group == INDEX_NONE)
                {
                    Group = Out.AddDefaulted();
                    HasPoint.Add(false);
                }
                HasPoint[Group] |= bAligned;
                Out[Group].Add(MoveTemp(Face));
            }
        };
        const auto Check = [&](const FBox& Region)
        {
            const auto Left = Solid::Cell(A.Spec,Region);
            if (B.Drill.Edited())
                for (const auto& Box : B.Drill.Boxes) TestCells(Left,Box);
            else TestCells(Left,Solid::Bounds(B.Spec));
        };
        if (A.Drill.Edited())
            for (const auto& Box : A.Drill.Boxes) Check(Box);
        else Check(Solid::Bounds(A.Spec));
        if (!Overlaps.IsEmpty())
        {
            Out.Reset();
            OverlapContact(Overlaps,B.Spec,IntoA,IntoFloor,bReverse,Out);
            return;
        }
        for (int32 I = HasPoint.Num()-1; I >= 0; --I)
            if (!HasPoint[I]) Out.RemoveAt(I,1,EAllowShrinking::No);
    }

    static bool Covered(FVector Min, FVector Max, FVector From, FVector To)
    {
        return (From-Min).GetMin() >= -ContactToleranceCm && (Max-To).GetMin() >= -ContactToleranceCm;
    }

    bool ClipBrokenFace(const FPiece& Lower, const FPiece& Upper, FGHBrokenFace& Face)
    {
        if (Face.LowerId != Lower.Id || !Face.Direction || Face.Direction < -3 || Face.Direction > 3 ||
            Face.Min.ContainsNaN() || Face.Max.ContainsNaN() || (Face.Max-Face.Min).GetMin() < 0.) return false;
        // 钻孔不会修复断口。只按双方截短后仍然存在的原接面裁剪，坐标始终沿用上件的基准。
        auto Original = Lower, Owner = Upper;
        Original.Drill = Owner.Drill = {};
        FContactGroups Groups;
        ContactGroups(Original,Owner,Groups);
        for (const auto& Group : Groups)
        for (const auto& P : Group)
        {
            if (P.Direction != Face.Direction) continue;
            auto Loop = P.Outline;
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                FVector N = FVector::ZeroVector;
                N[Axis] = 1.;
                Solid::Clip(Loop,N,Face.Max[Axis]);
                Solid::Clip(Loop,-N,-Face.Min[Axis]);
            }
            double Area = 0.;
            for (int32 I = 2; I < Loop.Num(); ++I)
                Area += .5*P.Normal.Dot((Loop[I-1]-Loop[0]).Cross(Loop[I]-Loop[0]));
            if (Area <= ContactToleranceCm*ContactToleranceCm) continue;
            FBox Bounds(ForceInit);
            for (const FVector& V : Loop) Bounds += V;
            // 避免坐标往返舍入让未变断口在每次重建时产生不同记录。
            if (!Face.Min.Equals(Bounds.Min,ContactToleranceCm)) Face.Min = Bounds.Min;
            if (!Face.Max.Equals(Bounds.Max,ContactToleranceCm)) Face.Max = Bounds.Max;
            return true;
        }
        return false;
    }

    bool ValidBrokenFace(const FPiece& Lower, const FPiece& Upper, const FGHBrokenFace& Face)
    {
        auto Cut = Face;
        return ClipBrokenFace(Lower,Upper,Cut) && Cut == Face;
    }

    static bool CutAt(const FPiece& Owner, int32 Other, const FBox& Bounds, int32 Direction)
    {
        for (const auto& Cut : Owner.BrokenFaces)
            if (Cut.LowerId == Other && Cut.Direction == Direction &&
                Covered(Cut.Min,Cut.Max,Bounds.Min,Bounds.Max)) return true;
        return false;
    }

    bool IsBroken(const FPiece& Lower, const FPiece& Upper, const FContactPatch& Face)
    {
        if (!Lower.Drill.Connected() || !Upper.Drill.Connected() ||
            Upper.BrokenSupports.Contains(Lower.Id) || Lower.BrokenSupports.Contains(Upper.Id) ||
            CutAt(Upper,Lower.Id,Face.Bounds,Face.Direction)) return true;
        if (Lower.BrokenFaces.IsEmpty()) return false;
        const auto Into = Upper.Floor.GetRelativeTransform(Lower.Floor);
        FBox Bounds(ForceInit);
        for (const auto& P : Face.Outline) Bounds += Into.TransformPosition(P);
        return CutAt(Lower,Upper.Id,Bounds,Solid::PrimarySide(Into.TransformVectorNoScale(-Face.Normal)));
    }

    bool ContactFace(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction)
    {
        FContactGroups Groups;
        ContactGroups(Lower,Upper,Groups);
        for (const auto& Group : Groups)
        for (const auto& Face : Group)
        {
            if (IsBroken(Lower,Upper,Face)) continue;
            Local = Face.Center;
            Direction = Face.Direction;
            return true;
        }
        return false;
    }

    void ContactFaces(const FPiece& Lower, const FPiece& Upper, FContactPatches& Out)
    {
        Out.Reset();
        FContactGroups Groups;
        ContactGroups(Lower,Upper,Groups);
        for (auto& Group : Groups)
        for (auto& Face : Group)
            if (!IsBroken(Lower,Upper,Face)) Out.Add(MoveTemp(Face));
    }

    bool Contact(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction)
    {
        return Upper.ReferencesSupport(Lower.Id) && ContactFace(Lower,Upper,Local,Direction);
    }

    bool Supports(const FPiece& Lower, const FPiece& Upper)
    {
        FVector Local;
        int32 Direction;
        return Contact(Lower,Upper,Local,Direction);
    }
}
