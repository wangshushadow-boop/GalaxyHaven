#include "Building/GHModulePlacement.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"
#include "Planet/GHPlanetCharacter.h"
#include <algorithm>

namespace GH::Building::Module
{
    void AlignHeading(const FPiece& Anchor, FPiece& Part)
    {
        if (!Part.Twist.IsIdentity() || Anchor.Twist.IsIdentity()) return;
        // 吸附只借用绕竖直轴的旋转，不把邻件的倾角叠加到玩家选择的姿态上。
        const FQuat Relative = Orientation(Anchor)*Orientation(Anchor.Rotation).Inverse();
        if (!Relative.GetAxisZ().Equals(FVector::UpVector,1.e-6)) return;
        const FQuat Base = Orientation(Part.Rotation);
        Part.Twist = (Base.Inverse()*Relative*Base).GetNormalized();
    }

    EPlacement AlignFace(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FIntPoint FaceOffset, FQuat Twist, bool bFreeAlign, bool bManualRotation, FVector* Contact, FSnapGuide* Guide)
    {
        if (!Host.Fixed() || Host.Kind != EPart::Module || !ValidSpec(Part.Spec) || Turns < 0 || Turns >= 24 ||
            Point.ContainsNaN() || !Normal.IsNormalized() || !Twist.IsNormalized()) return EPlacement::Invalid;
        const auto HostPose = Host.Pose();
        const int32 Source = Solid::FaceOf(HostPose.InverseTransformVectorNoScale(Normal));
        if (!Source) return EPlacement::NeedSupport;
        // 射线来自物理引擎，用真实安装面的法线消除碰撞近似误差。
        Normal = HostPose.TransformVectorNoScale(Solid::FaceNormal(Source));
        FVector Seat;
        if (!SnapPoint(Host,Point,Normal,Seat,Guide)) return EPlacement::NeedSupport;
        Part.Kind = EPart::Module;
        Part.FloorId = Host.FloorId;
        Part.Floor = Host.Floor;
        Part.Rotation = EncodeRotation(Turns);
        Part.Twist = Twist.GetNormalized();
        const FQuat Base = Part.Floor.GetRotation();
        const auto N = Base.UnrotateVector(Normal);
        Part.GuideAxis = FMath::Abs(Solid::PrimarySide(N))-1;
        // 端对端复制目标的完整局部姿态，正反两端由下方的接点选择向外延伸。
        const bool bEnd = FMath::Abs(Source) == 3;
        if (bEnd && !bFreeAlign && !bManualRotation && !Turns && Twist.IsIdentity())
            Part.Twist = Orientation(Host).GetNormalized();
        else if (!bFreeAlign && !bManualRotation) AlignHeading(Host,Part);
        const auto Facing = Base*Orientation(Part);
        const FVector LocalNormal = Facing.UnrotateVector(-Normal);
        // 横放在端面上时，让新方材的侧面贴住端面。直线延伸仍用两端的面心。
        const int32 Side = FMath::Abs(LocalNormal.Z) < 1.e-6 ?
            Solid::PrimarySide(LocalNormal) : (LocalNormal.Z > 0. ? 3 : -3);
        Solid::FGrid Points;
        Solid::Anchors(Part.Spec,Side,Points);
        if (Points.IsEmpty()) return EPlacement::NeedSupport;
        // 只有目标格随鼠标移动。手持件侧面固定用第一格，端面只有一个面心。
        const FVector Pin = Points[0];

        // 整格和精细移动都沿目标自身的两条切轴，吸附后再叠加厘米偏移。
        const FQuat Grid = Orientation(Host)*Orientation(Host.Rotation).Inverse();
        const FVector GridNormal = Grid.UnrotateVector(N);
        const int32 Axis = FMath::Abs(Solid::PrimarySide(GridNormal))-1;
        FVector U = FVector::ZeroVector;
        U[Axis == 0 ? 1 : 0] = 1.;
        U = FVector::VectorPlaneProject(U,GridNormal).GetSafeNormal();
        FVector V = GridNormal.Cross(U);
        if (V[Axis == 2 ? 1 : 2] < 0.) V *= -1.;
        const FVector Delta = Grid.RotateVector(double(FaceOffset.X)*U+double(FaceOffset.Y)*V);
        const FVector Anchor = Seat + Base.RotateVector(Delta);
        if (Contact) *Contact = Anchor;
        if (Guide) Guide->Selected = Anchor;
        return SetCenter(Part,Part.Floor.InverseTransformPosition(Anchor-Facing.RotateVector(Pin)))
            ? EPlacement::Ready : EPlacement::Limit;
    }

    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FIntPoint FaceOffset, FQuat Twist, bool bFreeAlign, bool bManualRotation, FVector* Contact, FSnapGuide* Guide)
    {
        const auto Result = AlignFace(Host,Point,Normal,Turns,Part,FaceOffset,Twist,bFreeAlign,bManualRotation,Contact,Guide);
        if (Result != EPlacement::Ready) return Result;
        if (Validation::IsDuplicate(Host,Part)) return EPlacement::Occupied;
        Part.HostId = Host.Id;
        if (Supports(Host,Part)) return EPlacement::Ready;
        Part.HostId = 0;
        return EPlacement::NeedSupport;
    }

    // 主面由射线锁定，其他接面按编号排列，后补的地面件由原件记边。
    static void LinkNearby(FPiece& Part, TConstArrayView<const FPiece*> Nearby)
    {
        TArray<int32,TInlineAllocator<8>> Ids;
        for (const auto* P : Nearby)
        {
            if ((Part.GroundModule() && !P->GroundModule()) || P->Id == Part.HostId || P->Id == Part.Id) continue;
            if (ContactFace(*P,Part)) Ids.Add(P->Id);
        }
        Ids.Sort();
        Part.LinkId = 0;
        Part.ExtraSupports.Reset();
        for (const int32 Id : Ids)
        {
            if (!Part.HostId) Part.HostId = Id;
            else if (Id == Part.HostId) continue;
            else if (!Part.LinkId) Part.LinkId = Id;
            else if (Id != Part.LinkId && (Part.ExtraSupports.IsEmpty() || Id != Part.ExtraSupports.Last()))
                Part.ExtraSupports.Add(Id);
        }
    }

    void AutoLink(TConstArrayView<FPiece> Parts, FPiece& Part, TConstArrayView<FPiece> Pending,
        const FBuildingGrid* Grid)
    {
        if (Part.Kind != EPart::Module) return;
        const auto Bounds = Part.WorldBounds().ExpandBy(ContactToleranceCm);
        TArray<const FPiece*,TInlineAllocator<8>> Nearby;
        const auto Collect = [&](const FPiece& P)
        {
            if (P.Id > 0 && (!Part.GroundModule() || P.GroundModule()) && Bounds.Intersect(P.WorldBounds()))
                Nearby.Add(&P);
        };
        FBuildingGrid::Visit(Grid,Parts,Bounds,Collect);
        for (const auto& P : Pending)
            if (P.Kind == EPart::Module && P.Fixed()) Collect(P);
        LinkNearby(Part,Nearby);
    }

    void AutoLinkBatch(TConstArrayView<FPiece> Parts, TArrayView<FPiece> Added, const FBuildingGrid* Grid,
        const TMap<int32,int32>* Excluded, const FPendingParts* Accepted,
        const Blueprint::FNeighborhood* Cached, TConstArrayView<FBox> Bounds)
    {
        if (Added.IsEmpty()) return;
        if (Added.Num() == 1 && !Excluded && !Accepted) return AutoLink(Parts,Added[0],{},Grid);

        // 组合范围外的旧件无需进入索引。索引顺序保持旧件在前、新件在后，与逐根放置一致。
        FBox Region(ForceInit);
        std::vector<Aabb> Boxes;
        if (!Cached) Boxes.reserve(Added.Num());
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            // 索引超出预算时仍可用本次包围盒。部分复用压紧下标后须重新取盒。
            const auto Box = Bounds.Num() == Added.Num() ? Bounds[I] : Added[I].WorldBounds();
            if (!Cached) Boxes.push_back(ToAabb(Box));
            Region += Box;
        }
        Region = Region.ExpandBy(ContactToleranceCm);
        TArray<const FPiece*> Existing;
        FBuildingGrid::Visit(Grid,Parts,Region,[&](const FPiece& P)
        {
            if (P.Id <= 0 || (Excluded && Excluded->Contains(P.Id))) return;
            const auto Box = P.WorldBounds();
            if (!Region.Intersect(Box)) return;
            Existing.Add(&P);
            Boxes.push_back(ToAabb(Box));
        },Accepted);
        if (!Cached) std::rotate(Boxes.begin(),Boxes.begin()+Added.Num(),Boxes.end());
        const AabbIndex Index(MoveTemp(Boxes));
        std::vector<int32> Hits;
        TArray<const FPiece*,TInlineAllocator<8>> Nearby;
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            // 只查当前位置之前的件，包围盒只筛候选。实际连接和排序仍由同一接面规则决定。
            const int32 Before = Existing.Num()+(Cached ? 0 : I);
            const auto Query = (Cached ? ToAabb(Bounds[I]) : Index[Before]).expanded(ContactToleranceCm);
            Index.find(Query,Hits,Before);
            Nearby.Reset();
            for (int32 J : Hits)
                Nearby.Add(J < Existing.Num() ? Existing[J] : &Added[J-Existing.Num()]);
#if WITH_DEV_AUTOMATION_TESTS
            auto* Sample = Baseline::FSample::Current;
            const int32 External = Sample ? int32(std::lower_bound(Hits.begin(),Hits.end(),Existing.Num())-Hits.begin()) : 0;
#endif
            if (Cached)
                for (int32 J : Cached->Previous(I,Hits))
                    if (Query.intersects(ToAabb(Bounds[J]))) Nearby.Add(&Added[J]);
#if WITH_DEV_AUTOMATION_TESTS
            if (Sample) Sample->LayoutPairs += Nearby.Num()-External;
#endif
            LinkNearby(Added[I],Nearby);
        }
    }

    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, int32 Turns, FPiece& Part, FGHBuildRequest& Request, FText* Hint,
        FQuat Twist, bool bFreeAlign, const FBuildingGrid* Grid, FSnapGuide* Guide)
    {
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        const int32 Last = Parts.IsEmpty() ? 0 : Parts.Last().Id;
        if (Last >= MAX_int32) return EPlacement::Limit;
        const auto& World = *Pawn.GetWorld();
        Part.Id = Last+1;
        Part.Kind = EPart::Module;
        Part.Spec = Spec;
        if (!ValidSpec(Spec)) return EPlacement::Invalid;
        EPlacement Result;
        FVector Contact = Hit.ImpactPoint;
        if (Box)
        {
            if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            const auto& Host = Parts[Box->PieceIndex];
            if (!Host.Owns(Box)) return EPlacement::Stale;
            Request.TargetId = Host.Id;
            // 射线选定对齐基准，错位后的实际支撑可以来自任意相邻方材。
            Result = Fit(Host,Hit.ImpactPoint,Hit.ImpactNormal,Turns,Part,Request.FaceOffset,Twist,
                bFreeAlign,Request.bManualRotation,&Contact,Guide);
            if (Result == EPlacement::NeedSupport && Part.FloorId > 0)
                Result = EPlacement::Ready; // 已定位的件由下方 AutoLink 和整批承重检查确定支撑。
        }
        else
        {
            Result = Ground(Hit,Turns,Part,Twist);
            if (Result == EPlacement::Ready)
            {
                if (!bFreeAlign) AlignGround(Parts,Part,&Hit,Grid);
                OffsetOnSurface(Part,Request.FaceOffset);
                Contact = Part.Floor.GetLocation();
            }
        }
        if ((Result == EPlacement::Ready || Result == EPlacement::Occupied) &&
            !Pawn.Construction().GetBuildArea().Contains(Contact)) return EPlacement::TooFar;
        if (Result != EPlacement::Ready) return Result;
        const auto Settings = Tuning(World);
        AutoLink(Parts,Part,{},Grid);
        Result = Validation::CheckSpace(World,Parts,Part,Settings,{},Hint);
        // 贴合网格后若悬在曲面上方，退回本次命中的真实落点。手动偏移和已连接的姿态不改。
        if (!Box && !bFreeAlign && Request.FaceOffset == FIntPoint::ZeroValue && !Part.SupportCount() &&
            (Result == EPlacement::Buried || (Result == EPlacement::Ready && !Part.Contacts)))
        {
            Result = Ground(Hit,Turns,Part,Twist);
            if (Result != EPlacement::Ready) return Result;
            AutoLink(Parts,Part,{},Grid);
            Result = Validation::CheckSpace(World,Parts,Part,Settings,{},Hint);
        }
        return Result;
    }
}
