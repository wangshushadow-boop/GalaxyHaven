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
        const FVector P = FaceNormal(Side)*HalfWidth;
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
        const int32 Face = Solid::FaceOf(Transform.InverseTransformVectorNoScale(WorldNormal));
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
        FVector Center;
        const double Area = gametools::math::signed_area(Polygon,Normal,&Center);
        if (Area <= ContactToleranceCm*ContactToleranceCm) return false;
        Out.Normal = IntoFloor.TransformVectorNoScale(Normal);
        Out.Direction = Solid::PrimarySide(Out.Normal);
        Out.Area = Area;
        Out.Center = IntoFloor.TransformPosition(Center);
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
        FBox Bounds;
        const Solid::FCell* Right;
    };

    // 一对穿插件只建立一个接头。取最大交叠区最薄方向的中截面，所有钻孔余块共用该平面，
    // 避免沿厚度拆成多层后重复计入承载面积。截面与贴面共用同一套面积、力臂和断裂计算。
    static void OverlapContact(TConstArrayView<FStockOverlap> Cells, const FTransform& IntoA,
        const FTransform& IntoFloor, bool bReverse, FContactGroups& Out)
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
            ClipToCell(Polygon,*Cell.Right);
            FContactPatch Patch;
            if (MakePatch(MoveTemp(Polygon),Normal,IntoFloor,Patch)) Joint.Add(MoveTemp(Patch));
        }
        if (!Joint.IsEmpty()) Out.Add(MoveTemp(Joint));
    }

    static void BuildGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out, bool bUndrilled)
    {
        Out.Reset();
        if (Lower.Kind != EPart::Module || Upper.Kind != EPart::Module ||
            !ValidSpec(Lower.Spec) || !ValidSpec(Upper.Spec)) return;
        // 固定交集的计算基准。反查邻接时只反转法线，接头的位置和范围保持不变。
        const bool bReverse = Lower.Id > Upper.Id;
        const auto& A = bReverse ? Upper : Lower;
        const auto& B = bReverse ? Lower : Upper;
        const auto PoseA = A.Pose();
        const auto IntoA = B.Pose().GetRelativeTransform(PoseA);
        const auto FullA = Solid::Bounds(A.Spec), FullB = Solid::Bounds(B.Spec);
        if (!FullA.ExpandBy(ContactToleranceCm).Intersect(FullB.TransformBy(IntoA))) return;
        const auto IntoFloor = PoseA.GetRelativeTransform(Upper.Floor);
        const auto Regions = [bUndrilled](const FPiece& P, const FBox& Full) -> TConstArrayView<FBox>
        {
            if (!bUndrilled && P.Drill.Edited()) return P.Drill.Boxes;
            return MakeArrayView(&Full,1);
        };
        const auto LeftBoxes = Regions(A,FullA), RightBoxes = Regions(B,FullB);
        if (LeftBoxes.IsEmpty() || RightBoxes.IsEmpty()) return;

        // 每个右盒只变换一次。遍历时数组不再扩容，穿插截面可直接复用对应的六个面。
        TArray<Solid::FCell,TInlineAllocator<1>> RightCells;
        RightCells.Reserve(RightBoxes.Num());
        for (const auto& Box : RightBoxes)
            Solid::Transform(RightCells.Add_GetRef(Solid::Cell(B.Spec,Box)),IntoA);
        TArray<FStockOverlap,TInlineAllocator<1>> Overlaps;
        TArray<bool,TInlineAllocator<2>> HasPoint;
        const auto TestCells = [&](const Solid::FCell& Left, const Solid::FCell& Right)
        {
            if (Solid::CellOverlap(Left,Right))
            {
                const FBox Bounds = OverlapBounds(Left,Right);
                if (Bounds.IsValid) Overlaps.Add({Bounds,&Right});
                return;
            }
            if (!Overlaps.IsEmpty()) return;
            for (const auto& X : Left)
            for (const auto& Y : Right)
            {
                if (!X.Side || !Y.Side) continue;
                FContactPatch Face;
                if (!IntersectFaces(bReverse ? Y : X,bReverse ? X : Y,IntoFloor,Face)) continue;
                int32 Group = INDEX_NONE;
                for (int32 I = 0; I < Out.Num(); ++I)
                {
                    if (!Out[I].ContainsByPredicate([&](const auto& P){ return ShareEdge(P,Face); })) continue;
                    if (Group == INDEX_NONE) Group = I;
                    else
                    {
                        HasPoint[Group] |= HasPoint[I];
                        HasPoint.RemoveAt(I);
                        Out[Group].Append(MoveTemp(Out[I]));
                        Out.RemoveAt(I--,1,EAllowShrinking::No);
                    }
                }
                if (Group == INDEX_NONE)
                {
                    Group = Out.AddDefaulted();
                    HasPoint.Add(false);
                }
                HasPoint[Group] = HasPoint[Group] || ContactPoint(A.Spec,B.Spec,X,Y,IntoA);
                Out[Group].Add(MoveTemp(Face));
            }
        };
        for (const auto& Box : LeftBoxes)
        {
            const auto Left = Solid::Cell(A.Spec,Box);
            for (const auto& Right : RightCells) TestCells(Left,Right);
        }
        if (!Overlaps.IsEmpty())
        {
            Out.Reset();
            OverlapContact(Overlaps,IntoA,IntoFloor,bReverse,Out);
            return;
        }
        for (int32 I = HasPoint.Num()-1; I >= 0; --I)
            if (!HasPoint[I]) Out.RemoveAt(I,1,EAllowShrinking::No);
    }

    bool HasContactGeometry(const FPiece& Lower, const FPiece& Upper, bool bUndrilled)
    {
        FContactGroups Groups;
        BuildGroups(Lower,Upper,Groups,bUndrilled);
        return !Groups.IsEmpty();
    }

    bool ClipBrokenFace(const FPiece& Lower, const FPiece& Upper, FGHBrokenFace& Face)
    {
        if (Face.LowerId != Lower.Id || !Face.Direction || Face.Direction < -3 || Face.Direction > 3 ||
            Face.Min.ContainsNaN() || Face.Max.ContainsNaN() || (Face.Max-Face.Min).GetMin() < 0.) return false;
        // 钻孔不会修复断口。只按双方截短后仍然存在的原接面裁剪，坐标始终沿用上件的基准。
        FContactGroups Groups;
        BuildGroups(Lower,Upper,Groups,true);
        for (auto& Group : Groups)
        for (auto& P : Group)
        {
            if (P.Direction != Face.Direction) continue;
            auto& Loop = P.Outline;
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                FVector N = FVector::ZeroVector;
                N[Axis] = 1.;
                Solid::Clip(Loop,N,Face.Max[Axis]);
                Solid::Clip(Loop,-N,-Face.Min[Axis]);
            }
            if (gametools::math::signed_area(Loop,P.Normal) <= ContactToleranceCm*ContactToleranceCm) continue;
            const FBox Bounds(Loop.GetData(),Loop.Num());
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
                (Bounds.Min-Cut.Min).GetMin() >= -ContactToleranceCm &&
                (Cut.Max-Bounds.Max).GetMin() >= -ContactToleranceCm) return true;
        return false;
    }

    void ContactGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out)
    {
        BuildGroups(Lower,Upper,Out,false);
        if (Out.IsEmpty()) return;
        // 断边和余料连通性属于整对构件。断口逐片判定，保留原分组与选中序号。
        const bool bBroken = Upper.BrokenSupports.Contains(Lower.Id) || Lower.BrokenSupports.Contains(Upper.Id) ||
            !Lower.Drill.Connected() || !Upper.Drill.Connected();
        const bool bReverse = !bBroken && !Lower.BrokenFaces.IsEmpty();
        const auto Into = bReverse ? Upper.Floor.GetRelativeTransform(Lower.Floor) : FTransform::Identity;
        for (auto& Group : Out)
        for (auto& Face : Group)
        {
            Face.bBroken = bBroken || CutAt(Upper,Lower.Id,Face.Bounds,Face.Direction);
            if (Face.bBroken || !bReverse) continue;
            FBox Bounds(ForceInit);
            for (const auto& P : Face.Outline) Bounds += Into.TransformPosition(P);
            Face.bBroken = CutAt(Lower,Upper.Id,Bounds,Solid::PrimarySide(Into.TransformVectorNoScale(-Face.Normal)));
        }
    }

    bool ContactFace(const FPiece& Lower, const FPiece& Upper)
    {
        FContactGroups Groups;
        ContactGroups(Lower,Upper,Groups);
        for (const auto& Group : Groups)
        for (const auto& Face : Group)
            if (!Face.bBroken) return true;
        return false;
    }

    bool Supports(const FPiece& Lower, const FPiece& Upper)
    {
        return Upper.ReferencesSupport(Lower.Id) && ContactFace(Lower,Upper);
    }
}
