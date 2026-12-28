#include "Building/GHModulePlacement.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"
#include "Planet/GHPlanetCharacter.h"
#include <algorithm>

FVector GH::Building::FGripFrame::Slide(FVector Start, FVector WorldDelta) const
{
    return FromAxes(gametools::building::slide_grip({Axes(Start),Axes(Half)},
        Axes(Rotation.UnrotateVector(WorldDelta)),Axes(Rotation.UnrotateVector(Normal))));
}

namespace GH::Building::Module
{
    static std::optional<gametools::building::LocalPoint> RequestedGrip(const FGHGrip& Grip)
    {
        if (Grip.bManual) return Axes(Grip.Local);
        return std::nullopt;
    }

    EPlacement FRigidPlacement::OnFace(const FPiece& Host, FVector Point, FVector Normal,
        FVector& Offset, FGripFrame& Match) const
    {
        if (Point.ContainsNaN() || !Normal.IsNormalized() || Held.empty()) return EPlacement::Invalid;
        const auto Frame = Host.Pose();
        const int32 Side = Solid::FaceOf(Frame.InverseTransformVectorNoScale(Normal));
        const auto Hit = Frame.InverseTransformPosition(Point);
        gametools::building::MountFace Face{
            ReadPose(FVector(Host.LocalCm)+Host.SubCm,Orientation(Host)),Axes(Host.Extent()),Side,Axes(Hit),{}};
        const auto Row = Solid::HostAnchors(Host,Side);
        if (!Row) return EPlacement::NeedSupport;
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
        if (!Scene.IsEmpty())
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
        gametools::building::LocalPoint ContactLocal;
        gametools::building::Grip Pin;
        const auto Shift = gametools::building::align_face(Held,Face,
            {PitchCm,HalfWidth*1.25,ContactToleranceCm,UE_DOUBLE_SMALL_NUMBER,Solid::Epsilon,
                ReadRotation(Rotation),RequestedGrip(Grip)},&ContactLocal,&Pin);
        if (!Shift) return EPlacement::NeedSupport;
        Offset = FromAxes(*Shift);
        Match = {Frame.TransformPosition(FromAxes(ContactLocal)),Normal,Host.Floor.GetRotation()*Rotation,
            FromAxes(Pin.point),FromAxes(Pin.half)};
        return EPlacement::Ready;
    }

    EPlacement FRigidPlacement::OnGround(const FHitResult& Hit, TConstArrayView<FPiece> Parts, int32 Turns,
        FPiece& Pivot, FVector& Offset, FGripFrame& Match) const
    {
        if (!Scene.IsEmpty() && Scene.Last().Id == MAX_int32) return EPlacement::Limit;
        const auto Normal = GravityFrame(Hit.ImpactPoint).UnrotateVector(Hit.ImpactNormal).GetSafeNormal();
        const auto Seat = gametools::building::ground_grip(Held,Axes(Normal),ContactToleranceCm,
            ReadRotation(Rotation),RequestedGrip(Grip));
        if (!Seat || Held.size() != size_t(Parts.Num())) return EPlacement::Invalid;
        const auto& Source = Parts[int32(Seat->member)];
        Pivot.Kind = EPart::Module;
        Pivot.Id = Scene.IsEmpty() ? 1 : Scene.Last().Id+1;
        Pivot.Spec = Source.Spec;
        const auto Result = Ground(Hit,Turns,Pivot,Source.Twist);
        if (Result != EPlacement::Ready) return Result;
        AlignGround(Scene,Pivot,&Hit,Grid);
        Match = {Pivot.Floor.GetLocation(),Hit.ImpactNormal,Pivot.Floor.GetRotation()*Rotation,
            FromAxes(Seat->grip.point),FromAxes(Seat->grip.half)};
        // 先对齐落点，再沿真实地表滑动。附近建筑的网格基准可能与当前重力方向略有差异。
        Pivot.Floor.AddToTranslation(-FVector::VectorPlaneProject(
            Pivot.Floor.TransformVectorNoScale(FromAxes(Seat->offset)),Hit.ImpactNormal));
        Offset = FVector(Pivot.LocalCm)+Pivot.SubCm-FromAxes(Held[Seat->member].pose.center);
        return EPlacement::Ready;
    }

    static gametools::building::PoseMember Single(const FPiece& Part, FQuat Rotation)
    {
        return {ReadPose(FVector::ZeroVector,Rotation),Axes(Part.StockBounds().GetExtent()),Part.Spec.StartCm};
    }

    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part,
        FGHGrip Grip, FQuat Twist, FGripFrame* Match,
        TConstArrayView<FPiece> Scene, const FBuildingGrid* Grid)
    {
        if (!Host.Fixed() || Host.Kind != EPart::Module || !ValidSpec(Part.Spec) || Turns < 0 || Turns >= 24 ||
            !Twist.IsNormalized() || !Grip.Valid()) return EPlacement::Invalid;
        Twist.Normalize();
        const auto Rotation = PlacementRotation(Turns,Twist);
        const auto Local = Single(Part,Rotation);
        const FRigidPlacement Placement{{&Local,1},Rotation,Grip,Scene,Grid};
        FVector Offset;
        FGripFrame Seat;
        const auto Result = Placement.OnFace(Host,Point,Normal,Offset,Seat);
        if (Result != EPlacement::Ready) return Result;
        if (!SetCenter(Part,Offset)) return EPlacement::Limit;
        if (Match) *Match = Seat;
        Part.Kind = EPart::Module;
        Part.FloorId = Host.FloorId;
        Part.Floor = Host.Floor;
        Part.Rotation = EncodeRotation(Turns);
        Part.Twist = Twist;
        Part.GuideAxis = FMath::Abs(Solid::PrimarySide(Host.Floor.InverseTransformVectorNoScale(Normal)))-1;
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
        FGHPartSpec Spec, FPiece& Part, FGHBuildRequest& Request, FText* Hint,
        const FBuildingGrid* Grid, FConstructionPlan& Plan)
    {
        const int32 Turns = Request.Turns;
        const auto Twist = Request.Twist;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        const int32 Last = Parts.IsEmpty() ? 0 : Parts.Last().Id;
        if (Last >= MAX_int32) return EPlacement::Limit;
        const auto& World = *Pawn.GetWorld();
        Part.Id = Last+1;
        Part.Kind = EPart::Module;
        Part.Spec = Spec;
        if (!ValidSpec(Spec)) return EPlacement::Invalid;
        EPlacement Result;
        FGripFrame Match;
        if (Box)
        {
            if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            const auto& Host = Parts[Box->PieceIndex];
            if (!Host.Owns(Box)) return EPlacement::Stale;
            Request.TargetId = Host.Id;
            // 射线选定对齐基准，错位后的实际支撑可以来自任意相邻方材。
            Result = Fit(Host,Hit.ImpactPoint,Hit.ImpactNormal,Turns,Part,Request.Grip,Twist,&Match,Parts,Grid);
            if (Result == EPlacement::NeedSupport && Part.FloorId > 0)
                Result = EPlacement::Ready; // 已定位的件由下方 AutoLink 和整批承重检查确定支撑。
        }
        else
        {
            Part.Twist = Twist;
            const auto Rotation = PlacementRotation(Turns,Twist.GetNormalized());
            const auto Local = Single(Part,Rotation);
            const FRigidPlacement Placement{{&Local,1},Rotation,Request.Grip,Parts,Grid};
            FVector Offset;
            Result = Placement.OnGround(Hit,{&Part,1},Turns,Part,Offset,Match);
        }
        if (Result != EPlacement::Ready && Result != EPlacement::Occupied) return Result;
        Plan.SetGrip(Match,Request);
        if (!Pawn.Construction().GetBuildArea().Contains(Match.Point)) return EPlacement::TooFar;
        if (Result != EPlacement::Ready) return Result;
        const auto Settings = Tuning(World);
        AutoLink(Parts,Part,{},Grid);
        Result = Validation::CheckSpace(World,Parts,Part,Settings,{},Hint);
        // 贴合网格后若悬在曲面上方，退回本次命中的真实落点。手动偏移和已连接的姿态不改。
        if (!Box && !Request.Grip.bManual && !Part.SupportCount() &&
            (Result == EPlacement::Buried || (Result == EPlacement::Ready && !Part.Contacts)))
        {
            Result = Ground(Hit,Turns,Part,Twist);
            if (Result != EPlacement::Ready) return Result;
            Plan.Grip->Point = Part.Floor.GetLocation();
            Plan.Grip->Rotation = Part.Floor.GetRotation()*Orientation(Part);
            AutoLink(Parts,Part,{},Grid);
            Result = Validation::CheckSpace(World,Parts,Part,Settings,{},Hint);
        }
        return Result;
    }
}
