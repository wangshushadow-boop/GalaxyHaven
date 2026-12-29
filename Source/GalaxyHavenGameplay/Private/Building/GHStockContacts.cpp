#include "Building/GHModulePlacement.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"

namespace GH::Building::Module
{
    std::optional<gametools::building::AnchorRow> Solid::Anchors(const FGHPartSpec& Spec, int32 Side)
    {
        return gametools::building::face_anchors({HalfWidth,HalfWidth,SpanCm(Spec)*.5},
            Spec.StartCm,Side,PitchCm,UE_DOUBLE_SMALL_NUMBER);
    }

    FVector2D SideGrid(const FGHPartSpec& Spec)
    {
        const auto Row = Solid::Anchors(Spec,1);
        return Row ? FVector2D(Row->first[2],Row->at(Row->count-1)[2]) : FVector2D::ZeroVector;
    }

    std::optional<gametools::building::AnchorRow> Solid::HostAnchors(const FPiece& Host, int32 Side, FVector Hit)
    {
        if (!Side || Side < -3 || Side > 3 || !Host.Fixed() || Host.Kind != EPart::Module ||
            !ValidSpec(Host.Spec) || Hit.ContainsNaN()) return std::nullopt;
        const int32 Axis = FMath::Abs(Side)-1;
        if (!Host.Drill.Edited() || FMath::Abs(Hit[Axis]*FMath::Sign(Side)-Host.Extent()[Axis]) <= ContactToleranceCm)
            return Anchors(Host.Spec,Side);

        // 孔壁没有原材格心，单件、组合和跨距都以命中切面上的实际投影为接点。
        gametools::building::PoseMember Local{};
        const FPoseBoxes Boxes({&Host,1},{&Local,1});
        const auto Seat = gametools::building::exposed_face_point(Local.regions,Axes(Hit),Side,ContactToleranceCm);
        if (!Seat) return std::nullopt;
        return gametools::building::AnchorRow{*Seat,PitchCm,1};
    }

    std::optional<gametools::building::LocalPoint> Solid::NearestSeat(const FPiece& Host,
        const gametools::building::AnchorRow& Row, double Z)
    {
        return Row.nearest_if(Z,[&Host](const auto& P){ return Host.ContainsLocal(FromAxes(P)); });
    }

    bool SnapPoint(const FPiece& Host, FVector WorldPoint, FVector WorldNormal, FVector& OutWorld)
    {
        if (WorldPoint.ContainsNaN() || !WorldNormal.IsNormalized()) return false;
        const auto Transform = Host.Pose();
        const int32 Face = Solid::FaceOf(Transform.InverseTransformVectorNoScale(WorldNormal));
        const auto Hit = Transform.InverseTransformPosition(WorldPoint);
        const auto Row = Solid::HostAnchors(Host,Face,Hit);
        if (!Row) return false;
        const auto Seat = Solid::NearestSeat(Host,*Row,Hit.Z);
        if (!Seat) return false;
        OutWorld = Transform.TransformPosition(FromAxes(*Seat));
        return true;
    }

    static bool ContactPoint(const FGHPartSpec& A, const FGHPartSpec& B,
        const Solid::FFace& X, int32 SideX, const Solid::FFace& Y, int32 SideY, const FTransform& IntoA)
    {
        const auto Left = Solid::Anchors(A,SideX), Right = Solid::Anchors(B,SideY);
        if (!Left || !Right) return false;
        for (int32 I=0; I<Left->count; ++I)
        {
            const auto P = FromAxes(Left->at(I));
            if (!X.contains_projection(P,ContactToleranceCm) || !Y.contains_projection(P,ContactToleranceCm)) continue;
            const auto Q = FromAxes(Right->nearest(IntoA.InverseTransformPosition(P).Z));
            if (P.Equals(IntoA.TransformPosition(Q),ContactToleranceCm)) return true;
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

    struct FStockOverlap
    {
        FBox Bounds;
        const Solid::FObb* Right;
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
            auto Polygon = gametools::math::axis_rectangle<Solid::FOutline>(
                Cell.Bounds.Min,Cell.Bounds.Max,Axis,Level,Sign > 0);
            Cell.Right->clip(Polygon,Solid::Epsilon);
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
        FBox FullA, FullB;
        const auto LeftBoxes = A.Regions(FullA,bUndrilled), RightBoxes = B.Regions(FullB,bUndrilled);
        if (!FullA.ExpandBy(ContactToleranceCm).Intersect(FullB.TransformBy(IntoA))) return;
        const auto IntoFloor = PoseA.GetRelativeTransform(Upper.Floor);
        if (LeftBoxes.IsEmpty() || RightBoxes.IsEmpty()) return;

        // 每个右盒只变换一次。遍历时数组不再扩容，穿插截面可直接复用对应的六个面。
        TArray<Solid::FCell,TInlineAllocator<1>> RightCells;
        TArray<FBox,TInlineAllocator<8>> RightBounds;
        RightCells.Reserve(RightBoxes.Num());
        const bool bFilter = RightBoxes.Num() > 1 || LeftBoxes.Num() > 1;
        for (const auto& Box : RightBoxes)
        {
            RightCells.Add(Solid::Cell(FullB,Box,&IntoA));
            if (bFilter) RightBounds.Add(Box.TransformBy(IntoA).ExpandBy(ContactToleranceCm));
        }
        TArray<FStockOverlap,TInlineAllocator<1>> Overlaps;
        FContactPatches CutJoint;
        TArray<bool,TInlineAllocator<2>> HasPoint;
        const auto TestCells = [&](const Solid::FCell& Left, const Solid::FCell& Right)
        {
            if (Left.Box.penetrates(Right.Box,ContactToleranceCm,Solid::MinAxisSquared))
            {
                const FBox Bounds = ToBox(Left.Box.intersection_bounds(Right.Box,Solid::Epsilon));
                if (Bounds.IsValid) Overlaps.Add({Bounds,&Right.Box});
                return;
            }
            if (!Overlaps.IsEmpty()) return;
            for (int32 L = 0; L < 6; ++L)
            for (int32 R = 0; R < 6; ++R)
            {
                const auto& X = Left.Box.faces()[L];
                const auto& Y = Right.Box.faces()[R];
                const auto& First = bReverse ? Y : X;
                auto Polygon = gametools::math::intersect_opposed_faces(
                    First,bReverse ? X : Y,1.e-8,ContactToleranceCm,Solid::Epsilon,UE_SMALL_NUMBER);
                if (Polygon.IsEmpty()) continue;
                FContactPatch Face;
                if (!MakePatch(MoveTemp(Polygon),First.normal,IntoFloor,Face)) continue;
                if (!Left.Sides[L] || !Right.Sides[R])
                {
                    // 余盒不重叠。内部拼缝若有正面积贴合，另一侧必然穿插，最终由统一穿插截面取代。
                    CutJoint.Add(MoveTemp(Face));
                    continue;
                }
                int32 Group = INDEX_NONE;
                for (int32 I = 0; I < Out.Num(); ++I)
                {
                    // 钻孔残面在楼层坐标中同向且共用一段边才合组，角点相遇不合组。
                    if (!Out[I].ContainsByPredicate([&](const auto& P)
                    {
                        return P.Normal.Equals(Face.Normal,1.e-5) &&
                            gametools::math::share_edge(P.Outline,Face.Outline,ContactToleranceCm,UE_SMALL_NUMBER);
                    })) continue;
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
                HasPoint[Group] = HasPoint[Group] ||
                    ContactPoint(A.Spec,B.Spec,X,Left.Sides[L],Y,Right.Sides[R],IntoA);
                Out[Group].Add(MoveTemp(Face));
            }
        };
        for (const auto& Box : LeftBoxes)
        {
            const auto Left = Solid::Cell(FullA,Box);
            for (int32 I = 0; I < RightCells.Num(); ++I)
                if (!bFilter || Box.Intersect(RightBounds[I])) TestCells(Left,RightCells[I]);
        }
        if (!Overlaps.IsEmpty())
        {
            Out.Reset();
            OverlapContact(Overlaps,IntoA,IntoFloor,bReverse,Out);
            return;
        }
        for (int32 I = HasPoint.Num()-1; I >= 0; --I)
            if (!HasPoint[I]) Out.RemoveAt(I,1,EAllowShrinking::No);
        // 洞壁位于双方原材交体内，与穿插一样按一对构件记断边，保留每片实际接触的面积和力臂。
        if (!CutJoint.IsEmpty())
        {
            Out.Reset();
            Out.Add(MoveTemp(CutJoint));
        }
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

    static bool CutAt(const FGHBrokenFace& Cut, const FBox& Bounds, int32 Direction)
    {
        return Cut.Direction == Direction && (Bounds.Min-Cut.Min).GetMin() >= -ContactToleranceCm &&
            (Cut.Max-Bounds.Max).GetMin() >= -ContactToleranceCm;
    }

    static bool CutAt(const FPiece& Owner, int32 Other, const FBox& Bounds, int32 Direction)
    {
        return Owner.BrokenFaces.ContainsByPredicate([&](const auto& Cut)
            { return Cut.LowerId == Other && CutAt(Cut,Bounds,Direction); });
    }

    bool SplitContact(const FPiece& Lower, const FPiece& Upper, const FPiece& Source, int32 SourceLower,
        TArray<FGHBrokenFace>& Cuts)
    {
        Cuts.Reset();
        FContactGroups Groups;
        BuildGroups(Lower,Upper,Groups,false);
        if (Groups.IsEmpty()) return false;
        for (auto Cut : Source.BrokenFaces)
        {
            if (Cut.LowerId != SourceLower) continue;
            for (const auto& Group : Groups)
            {
                if (!Group.ContainsByPredicate([&](const auto& P){ return CutAt(Cut,P.Bounds,P.Direction); })) continue;
                Cut.LowerId = Lower.Id;
                if (ClipBrokenFace(Lower,Upper,Cut)) Cuts.AddUnique(Cut);
                break;
            }
        }
        return true;
    }

    static void CollectContacts(FContactEnd Bottom, FContactEnd Top, FContactGroups& Out)
    {
        const auto& Lower = Bottom.Part;
        const auto& Upper = Top.Part;
        BuildGroups(Lower,Upper,Out,false);
        if (Out.IsEmpty()) return;
        // 断边和余料连通性属于整对构件。断口逐片判定，保留原分组与选中序号。
        const bool bBroken = JointBroken(Upper,Lower) || !Bottom.Connected() || !Top.Connected();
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

    void ContactGroups(const FPiece& Lower, const FPiece& Upper, FContactGroups& Out)
    {
        TOptional<bool> Bottom, Top;
        CollectContacts({Lower,Bottom},{Upper,Top},Out);
    }

    double ContactArea(FContactEnd Lower, FContactEnd Upper, FVector& Center)
    {
        FContactGroups Groups;
        CollectContacts(Lower,Upper,Groups);
        double Area = 0.;
        Center = FVector::ZeroVector;
        for (const auto& Group : Groups)
        for (const auto& Face : Group)
        {
            if (Face.bBroken) continue;
            Area += Face.Area;
            Center += Face.Center*Face.Area;
        }
        if (Area > 0.) Center /= Area;
        return Area;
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
