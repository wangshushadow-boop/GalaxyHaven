#include "Building/GHModulePlacement.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHModuleGround.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetFrame.h"
#include "Components/PrimitiveComponent.h"
#include <algorithm>

void GH::Building::FGripFrame::SetSupport(const FPiece& Host)
{
    const auto Pose = Host.Pose();
    const auto Bounds = Host.SolidBoundsIn(FTransform::Identity);
    const auto IntoHost = Pose.GetRotation().Inverse()*Rotation;
    const auto Offset = Pose.InverseTransformPosition(Point)-Bounds.GetCenter();
    for (int32 Axis=0; Axis<3; ++Axis)
    {
        FVector Unit = FVector::ZeroVector;
        Unit[Axis] = 1.;
        const int32 Side = Module::Solid::FaceOf(IntoHost.RotateVector(Unit));
        if (!Side) continue;
        const int32 I = FMath::Abs(Side)-1;
        Seat[Axis] = Side > 0 ? Offset[I] : -Offset[I];
        SupportHalf[Axis] = Bounds.GetExtent()[I];
    }
}

FVector GH::Building::FGripFrame::Slide(FVector Start, FVector WorldDelta) const
{
    return FromAxes(gametools::building::slide_grip({Axes(Start),Axes(Half)},
        Axes(Rotation.UnrotateVector(WorldDelta)),Axes(Rotation.UnrotateVector(Normal))));
}

namespace GH::Building::Module
{
    // 只换坐标系，不让邻件的朝向参与玩家的旋转。提交时仍传本地 Twist，专服按同一现场复算。
    static FQuat RebaseTwist(FQuat Reference, FQuat Floor, int32 Turns, FQuat Twist)
    {
        if (Reference.Equals(Floor,1.e-10)) return Twist;
        const auto Facing = SurfaceFrame(Floor.GetAxisZ(),Reference);
        const auto Base = Orientation(EncodeRotation(Turns));
        return (Base.Inverse()*Floor.Inverse()*Facing*Base*Twist).GetNormalized();
    }

    EPlacement FPlacementSurface::Resolve(TConstArrayView<FPiece> Scene, const FBuildingGrid* Grid,
        const FHitResult& Hit, FGHBuildRequest& Request, const FQuat* Heading)
    {
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            if (!Scene.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            Host = &Scene[Box->PieceIndex];
            if (!Host->Fixed() || !Host->Owns(Box)) return EPlacement::Stale;
            Request.TargetId = Host->Id;
            Floor = Host->Floor.GetRotation();
        }
        else
        {
            const auto* Body = Hit.GetComponent();
            if (!Body) return EPlacement::NeedFloor;
            Floor = SurfaceFrame(Planet::FrameFor(Body->GetWorld()).UpAt(Hit.ImpactPoint), FQuat::Identity);
            GroundBase = GroundAnchor(Scene,Hit.ImpactPoint,Floor.GetAxisZ(),Grid);
            if (GroundBase) Floor = GroundBase->Floor.GetRotation();
        }
        if (Heading) Request.Twist = RebaseTwist(*Heading,Floor,Request.Turns,Request.Twist);
        return EPlacement::Ready;
    }

    EPlacement FPlacementSeats::Select(FGHBuildRequest& Request, FConstructionPlan& Plan,
        TFunctionRef<EPlacement(const FPlacementSeat&,FConstructionPlan&)> Check) const
    {
        auto& Selected = Request.Grip.Seat;
        // 拖建只复算锁定的起点。单次放置由两端各自从首选开始判断。
        const bool bDrag = !Request.Drag.Aim.IsZero();
        if (!bDrag) Selected = 0;
        if (!Items.IsValidIndex(Selected)) return EPlacement::Stale;
        const auto First = Check(Items[Selected],Plan);
        if (bDrag || (First != EPlacement::Occupied && First != EPlacement::NeedSupport &&
            First != EPlacement::Buried)) return First;

        for (int32 I=1; I<Items.Num(); ++I)
        {
            // 只有曲面接地失败时才能退回原命中点，不能以微小偏移绕过重复占位。
            if (First == EPlacement::Occupied && Items[I].Match.Bias.SurfacePoint()) continue;
            FConstructionPlan Trial;
            const auto Status = Check(Items[I],Trial);
            // 未加载的近格无法判定，不能越过它选更远的格子。
            if (Status == EPlacement::Pending || Status == EPlacement::Stale) return Status;
            if (Status != EPlacement::Ready) continue;
            Selected = uint8(I);
            Plan = MoveTemp(Trial);
            return Status;
        }
        return First;
    }

    // 只对齐整组的首个落点。拖建从同一落点按原尺寸展开，不逐件吸向现场。
    void FRigidPlacement::AlignNearby(FPlacementSeats& Seats, int32 HostId, FVector GripPoint) const
    {
        if (Grip.bManual || Scene.IsEmpty()) return;
        auto Pick = Seats.Items[0];
        auto& Frame = Pick.Match;
        const int32 Side = Solid::FaceOf(Frame.Rotation.UnrotateVector(Frame.Normal));
        if (!Side) return;
        const int32 Depth = FMath::Abs(Side)-1;
        const FVector Half = Frame.Half;
        const FTransform Space(Frame.Rotation,GripPoint-Frame.Rotation.RotateVector(Frame.Local*Half));
        const auto Region = FBox(-Half,Half).ExpandBy(EdgeSnapCm).TransformBy(Space);
        FVector Shift = FVector::ZeroVector;
        double Best = DBL_MAX, BestEnd = DBL_MAX;
        FBuildingGrid::Visit(Grid,Scene,Region,[&](const FPiece& P)
        {
            if (P.Id == HostId) return;
            const auto Local = P.Pose().GetRelativeTransform(Space);
            // 仅平行边可作为基准，斜件的包围盒外沿不是真实接面。
            if (!Solid::FaceOf(Local.GetUnitAxis(EAxis::X)) || !Solid::FaceOf(Local.GetUnitAxis(EAxis::Y))) return;
            for (int32 I = 0; I < P.BoxCount(); ++I)
            {
                const FBox Box = P.LocalBox(I).TransformBy(Local);
                const auto Gap = Box.GetCenter().GetAbs()-Box.GetExtent()-Half;
                if (Gap[Depth] >= -ContactToleranceCm) continue;
                for (int32 Axis : {(Depth+1)%3,(Depth+2)%3})
                {
                    const int32 Along = 3-Depth-Axis;
                    const double Distance = FMath::Abs(Gap[Axis]);
                    if (Distance > EdgeSnapCm || Distance > Best || Gap[Along] >= -ContactToleranceCm) continue;
                    // 先消除相邻面的小缝或轻微重叠，再沿同一邻件找齐端头或高度。
                    const double Low = Box.Min[Along]+Half[Along], High = Box.Max[Along]-Half[Along];
                    const double Flush = FMath::Abs(Low) <= FMath::Abs(High) ? Low : High;
                    const double End = FMath::Abs(Flush);
                    if (Distance == Best && End >= BestEnd) continue;
                    Best = Distance;
                    BestEnd = End;
                    Shift[Axis] = FMath::Sign(Box.GetCenter()[Axis])*Gap[Axis];
                    Shift[Along] = End <= EdgeSnapCm ? Flush : 0.;
                }
            }
        });
        if (Shift.IsNearlyZero(ContactToleranceCm)) return;
        const auto Delta = Frame.Rotation.RotateVector(Shift);
        if (HostId)
        {
            Frame.Local -= Shift/Half;
            if (Frame.Local.GetAbsMax() > 1.+UE_DOUBLE_SMALL_NUMBER) return;
            Pick.Offset += Pick.Floor.InverseTransformVectorNoScale(Delta);
        }
        else
        {
            Pick.Floor.AddToTranslation(Delta);
            Frame.Point += Delta;
            Frame.Seat += Shift;
        }
        // 原位仍可参与占位与支撑复核，拖建按同样的候选序号恢复。
        if (Seats.Items.Num() == Seats.Count) Seats.Items.Pop(EAllowShrinking::No);
        Seats.Items.Insert(MoveTemp(Pick),0);
    }

    EPlacement FRigidPlacement::OnFace(const FPiece& Host, FVector Point, FVector Normal, FPlacementSeats& Seats) const
    {
        if (Point.ContainsNaN() || !Normal.IsNormalized() || Held.empty()) return EPlacement::Invalid;
        const auto Frame = Host.Pose();
        const int32 Side = Solid::FaceOf(Frame.InverseTransformVectorNoScale(Normal));
        const auto Hit = Frame.InverseTransformPosition(Point);
        gametools::building::MountFace Face{
            ReadPose(FVector(Host.LocalCm)+Host.SubCm,Orientation(Host)),Axes(Host.Extent()),Side,Axes(Hit),{}};
        const auto Row = Solid::HostAnchors(Host,Side,Hit);
        if (!Row) return EPlacement::NeedSupport;
        const bool bKeepSeat = Row->count > 1 && Grip.Bias.HostId == Host.Id && Grip.Bias.Side == Side;
        if (bKeepSeat)
        {
            if (FMath::Abs(int32(Grip.Bias.U)) >= Row->count) return EPlacement::Invalid;
            Face.hit[2] = Row->nearest(Hit.Z)[2] + Grip.Bias.U * Row->pitch;
        }
        TArray<gametools::building::LocalPoint,TInlineAllocator<20>> Remaining;
        if (!Host.Drill.Edited()) Face.row = &*Row;
        else
        {
            // 只在钻损时枚举剩余格，完整侧面由等距格列直接投影。
            for (int32 I=0; I<Row->count; ++I)
            {
                const auto P = Row->at(I);
                if (Host.ContainsLocal(FromAxes(P))) Remaining.Add(P);
            }
            if (Remaining.IsEmpty()) return EPlacement::NeedSupport;
            Face.seats = {Remaining.GetData(),size_t(Remaining.Num())};
        }
        // 只在可能向外展开时查询棱边，相邻构件的内部接缝保持连续。
        if (!Grip.bManual && !Scene.IsEmpty())
        {
            constexpr double Step = 2.*ContactToleranceCm;
            for (int32 I=0; I<3; ++I)
            {
                if (I == FMath::Abs(Side)-1 ||
                    FMath::Abs(Hit[I]) <= gametools::building::slide_start(Face.half[I],PitchCm)) continue;
                FVector Across = Hit-Solid::FaceNormal(Side)*Step;
                Across[I] = FMath::Sign(Hit[I])*(Face.half[I]+Step);
                Face.joined[I] = FBuildingGrid::OccupiedAt(Grid,Scene,Frame.TransformPosition(Across),Host.Id);
            }
        }
        std::array<gametools::building::FaceMatch,FGHGrip::MaxSeats> Matches;
        const double Snap = Grip.bManual ? FGripFrame::SnapCm : HalfWidth*1.25;
        const auto Count = gametools::building::face_matches(Held,Face,
            {PitchCm,Snap,ContactToleranceCm,UE_DOUBLE_SMALL_NUMBER,Solid::Epsilon,
                ReadRotation(Rotation),RequestedGrip()},std::span(Matches).first(Seats.Count));
        if (!Count) return EPlacement::NeedSupport;
        for (size_t I=0; I<Count; ++I)
        {
            const auto& Pick = Matches[I];
            FGripFrame Match{Frame.TransformPosition(FromAxes(Pick.seat)),Normal,Host.Floor.GetRotation()*Rotation,
                FromAxes(Pick.grip.point),FromAxes(Pick.grip.half)};
            // 再次按住 G 时仍从同一个宿主接点起步，包括自动避让到相邻格的情况。
            if (Row->count > 1)
            {
                const int32 Steps = Row->nearest_index(Pick.seat[2])-Row->nearest_index(Hit.Z);
                if (Steps) Match.Bias = {Host.Id,int8(Side),int8(Steps)};
            }
            if (Pick.anchor) Match.Anchor = FromAxes(*Pick.anchor);
            Seats.Items.Add({Host.Floor,FromAxes(Pick.offset),Match});
        }
        AlignNearby(Seats,Host.Id,Seats.Items[0].Match.Point);
        return EPlacement::Ready;
    }

    static gametools::building::PoseMember Single(const FPiece& Part, FQuat Rotation)
    {
        return {ReadPose(FVector::ZeroVector,Rotation),Axes(Part.StockBounds().GetExtent()),Part.Spec.StartCm};
    }

    static EPlacement Attach(const FPiece& Host, const FPlacementSeat& Seat, int32 Turns, FQuat Twist, FPiece& Part)
    {
        if (!SetCenter(Part,Seat.Offset)) return EPlacement::Limit;
        Part.Kind = EPart::Module;
        Part.FloorId = Host.FloorId;
        Part.Floor = Seat.Floor;
        Part.Rotation = EncodeRotation(Turns);
        Part.Twist = Twist;
        Part.GuideAxis = FMath::Abs(Solid::PrimarySide(Host.Floor.InverseTransformVectorNoScale(Seat.Match.Normal)))-1;
        if (Validation::IsDuplicate(Host,Part)) return EPlacement::Occupied;
        Part.HostId = Host.Id;
        if (Supports(Host,Part)) return EPlacement::Ready;
        Part.HostId = 0;
        return EPlacement::NeedSupport;
    }

    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FGHGrip Grip, FQuat Twist, FGripFrame* Match,
        TConstArrayView<FPiece> Scene, const FBuildingGrid* Grid)
    {
        if (!Host.Fixed() || Host.Kind != EPart::Module || !ValidSpec(Part.Spec) || Turns < 0 || Turns >= 24 ||
            !Twist.IsNormalized() || !Grip.Valid()) return EPlacement::Invalid;
        Twist.Normalize();
        const auto Rotation = PlacementRotation(Turns,Twist);
        auto Local = Single(Part,Rotation);
        const FPoseBoxes Boxes({&Part,1},{&Local,1});
        const FRigidPlacement Placement{{&Local,1},Rotation,Grip,Scene,Grid};
        FPlacementSeats Seats(Grip);
        const auto Result = Placement.OnFace(Host,Point,Normal,Seats);
        if (Result != EPlacement::Ready) return Result;
        if (!Seats.Items.IsValidIndex(Grip.Seat)) return EPlacement::Invalid;
        const auto& Seat = Seats.Items[Grip.Seat];
        if (Match) *Match = Seat.Match;
        return Attach(Host,Seat,Turns,Twist,Part);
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
        FGHPartSpec Spec, FPiece& Part, FGHBuildRequest& Request, EPlacement Prerequisite,
        const FBuildingGrid* Grid, FConstructionPlan& Plan, const FQuat* Heading)
    {
        const int32 Turns = Request.Turns;
        const int32 Last = Parts.IsEmpty() ? 0 : Parts.Last().Id;
        if (Last >= MAX_int32) return EPlacement::Limit;
        const auto& World = *Pawn.GetWorld();
        Part.Id = Last+1;
        Part.Kind = EPart::Module;
        Part.Spec = Spec;
        if (!ValidSpec(Spec)) return EPlacement::Invalid;
        FPlacementSurface Surface;
        auto Result = Surface.Resolve(Parts,Grid,Hit,Request,Heading);
        if (Result != EPlacement::Ready) return Result;
        const auto Twist = Request.Twist.GetNormalized();
        const auto Rotation = PlacementRotation(Turns,Twist);
        auto Local = Single(Part,Rotation);
        const FPoseBoxes Boxes({&Part,1},{&Local,1});
        const FRigidPlacement Placement{{&Local,1},Rotation,Request.Grip,Parts,Grid};
        Part.Twist = Twist;
        FPlacementSeats Seats(Request);
        Result = Surface.Host ? Placement.OnFace(*Surface.Host,Hit.ImpactPoint,Hit.ImpactNormal,Seats) :
            Placement.OnGround(Surface,Hit,{&Part,1},Turns,Part,Seats);
        if (Result != EPlacement::Ready) return Result;
        const auto Area = Pawn.Construction().GetBuildArea();
        const auto Settings = Tuning(World);
        const auto Base = Part;
        return Seats.Select(Request,Plan,[&](const FPlacementSeat& Seat, FConstructionPlan& Trial)
        {
            // 保留首选供失败红框和占用起拖使用，试探邻位不继承上一件的接头。
            FPiece Alternate;
            auto& P = &Trial == &Plan ? Part : Alternate;
            P = Base;
            P.Floor = Seat.Floor;
            Trial.SetGrip(Seat.Match,Request);
            auto Status = Surface.Host ? Attach(*Surface.Host,Seat,Turns,Twist,P) : EPlacement::Ready;
            if (Prerequisite != EPlacement::Ready) return Prerequisite;
            if (!Area.Contains(Seat.Match.Point)) return EPlacement::TooFar;
            // 射线只确定接面，实际支撑可以来自相邻件。
            if (Status != EPlacement::Ready && Status != EPlacement::NeedSupport) return Status;
            auto* Hint = Pawn.HasAuthority() ? nullptr : &Trial.OccupiedHint;
            AutoLink(Parts,P,{},Grid);
            Status = Validation::CheckSpace(World,Parts,P,Settings,{},Hint);
            if (Status != EPlacement::Ready || Request.Pattern != EGHBuildPattern::One) return Status;
            if (!Area.Contains(P.Pose().GetLocation())) return EPlacement::TooFar;
            Trial.Added.Add(P);
            return Construction::CheckStructure(Parts,Trial,LoadRules(World));
        });
    }
}
