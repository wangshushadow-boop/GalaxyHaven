#include "Building/GHModuleGround.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHStockSolid.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHHomeScene.h"

namespace GH::Building::Module
{
    namespace
    {
        // 仅给网格与碰撞计算留 1 mm 误差，悬空不能作为地锚。
        constexpr double TerrainSkinCm = .1;

        // 地表碰撞是空心三角网格。没有碰到表面时，用同一地形场分辨空气和完全埋入的方材。
        bool InsideTerrain(const UWorld& World, FVector Center)
        {
            const auto* State = World.GetGameState<AGHGalaxyGameState>();
            return State && State->Planet().IsSolidAt(Center);
        }

        // 单向投影以原材中心计，余料全部在中心一侧时支撑面可能落在负半轴。
        double SupportDepth(const FPiece& Part, FVector Inward)
        {
            const auto Axis = Inward.GetAbs();
            if (!Part.Drill.Edited()) return Axis.Dot(Part.Extent());
            double Depth = -DBL_MAX;
            for (const auto& Box : Part.Drill.Regions())
                Depth = FMath::Max(Depth,Inward.Dot(Box.GetCenter())+Axis.Dot(Box.GetExtent()));
            return Depth;
        }

        // 从底部开始找离光标最近的接触点。只沿仍可移动的局部轴修正嵌入量，
        // 每轮至少贴到一面或完成修正，竖直岩壁和洞顶都不需要单独处理。
        void SeatOnSurface(FPiece& Part, const FHitResult& Hit)
        {
            const FTransform Body = Part.Pose();
            const FVector Half = Part.Extent();
            const FVector Inward = Body.InverseTransformVectorNoScale(-Hit.ImpactNormal);
            const double Radius = SupportDepth(Part,Inward);
            if (Part.Drill.Edited())
            {
                // 切向偏移由抓点统一给出，法线方向让最靠近地表的余盒贴地。
                Part.Floor.AddToTranslation(Hit.ImpactNormal*(Radius-(Body.GetLocation()-Hit.ImpactPoint).Dot(Hit.ImpactNormal)));
                return;
            }
            const double Limit = FMath::Min(HalfWidth,Radius*.5);
            FVector Pin = Body.InverseTransformPosition(Part.Floor.GetLocation()).BoundToBox(-Half,Half);
            for (int32 I = 0; I < 3; ++I)
            {
                const double Excess = Radius-Limit-Inward.Dot(Pin);
                if (Excess <= ContactToleranceCm) break;
                FVector Move = Inward;
                for (int32 Axis = 0; Axis < 3; ++Axis)
                    if (Pin[Axis]*FMath::Sign(Move[Axis]) >= Half[Axis]) Move[Axis] = 0.;
                if (Move.IsNearlyZero()) break;
                Pin = (Pin+Move*(Excess/Move.SizeSquared())).BoundToBox(-Half,Half);
            }
            Part.Floor.AddToTranslation(Hit.ImpactPoint-Body.TransformPosition(Pin));
        }
    }

    FBox SolidBounds(const FPiece& Part)
    {
        return Part.SolidBoundsIn(FTransform(Orientation(Part)));
    }

    int32 GroundHeight(const FPiece& Part)
    {
        return FMath::RoundToInt(-SolidBounds(Part).Min.Z);
    }

    EPlacement Ground(const FHitResult& Hit, int32 Turns, FPiece& Part, FQuat Frame, FQuat Twist)
    {
        if (Part.Id <= 0 || !Part.BoxCount() || !ValidSpec(Part.Spec) || Turns < 0 || Turns >= 24 ||
            Hit.ImpactPoint.ContainsNaN() || !Hit.ImpactNormal.IsNormalized() ||
            !Frame.IsNormalized() || !Twist.IsNormalized()) return EPlacement::Invalid;
        if (!Hit.bBlockingHit || Hit.bStartPenetrating || !Hit.GetComponent() ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::NeedFloor;
        if (Planet::FrameFor(Hit.GetComponent()->GetWorld()).UpAt(Hit.ImpactPoint).IsZero()) return EPlacement::Invalid;
        // 局部 Z 始终朝重力反方向。接触面确定落点与面内偏移，拖铺另行选面。
        Part.Floor = FTransform(Frame,Hit.ImpactPoint);
        Part.FloorId = Part.Id;
        Part.HostId = Part.LinkId = 0;
        Part.Rotation = EncodeRotation(Turns);
        Part.Twist = Twist.GetNormalized();
        const double HalfHeight = -SolidBounds(Part).Min.Z;
        if (!SetCenter(Part,FVector(0.,0.,HalfHeight))) return EPlacement::Invalid;
        Part.GuideAxis = FMath::Abs(Solid::PrimarySide(Frame.UnrotateVector(Hit.ImpactNormal)))-1;
        SeatOnSurface(Part,Hit);
        return EPlacement::Ready;
    }

    // 组合成员共用坐标系，吸附使用每根方材自己的落地点。
    FVector GroundOrigin(const FPiece& P)
    {
        FVector Local = FVector(P.LocalCm)+P.SubCm;
        Local.Z += SolidBounds(P).Min.Z;
        return P.Floor.TransformPosition(Local);
    }

    const FPiece* GroundAnchor(TConstArrayView<FPiece> Parts, FVector Point, FVector Up,
        const FBuildingGrid* Index, int32 IgnoreId)
    {
        constexpr double Radius = 600.;
        const FPiece* Anchor = nullptr;
        double Best = Radius*Radius;
        FBuildingGrid::Visit(Index,Parts,FBox::BuildAABB(Point,FVector(Radius)),[&](const FPiece& P)
        {
            if (!P.GroundModule() || P.Id == IgnoreId) return;
            const auto Delta = Point-GroundOrigin(P);
            const double D = Delta.SizeSquared();
            if (D > Best || (Anchor && D == Best && P.Id > Anchor->Id)) return;
            if (FMath::Abs(P.Floor.GetUnitAxis(EAxis::Z).Dot(Delta)) > 40. ||
                Up.Dot(P.Floor.GetUnitAxis(EAxis::Z)) < .9986) return;
            Best = D;
            Anchor = &P;
        });
        return Anchor;
    }

    // 首选来自地基网格，无地基时沿命中切面铺格。成员姿态在整个搜索期间固定。
    static void GroundSeats(const FPiece* Anchor, FPiece& Part, const FHitResult* Surface,
        FGHSeatBias Bias, int32 Count, TFunctionRef<void(FVector,FGHSeatBias)> Add)
    {
        const auto Raw = Part.Floor.GetLocation();
        const int32 BaseId = Anchor ? Anchor->Id : 0;
        if (Bias.Side || Bias.HostId != BaseId) Bias = {};
        if (Bias.SurfacePoint()) return Add(Raw,Bias);

        const auto Frame = Anchor ? Anchor->Floor.GetRotation() : Part.Floor.GetRotation();
        const FVector Z = Frame.GetAxisZ();
        const FVector Normal = Surface ? FVector(Surface->ImpactNormal) : Z;
        FTransform Grid;
        FVector Phase = FVector::ZeroVector;
        if (Anchor)
        {
            // 邻件的轴向只决定格点位置，构件朝向仍由玩家指定。
            FVector X = Frame.GetAxisX();
            const auto Rotation = Anchor->Pose().GetRotation();
            if (FMath::Abs(Rotation.GetAxisZ().Dot(Z)) < 1.e-6) X = Rotation.GetAxisZ();
            else if (FMath::Abs(Rotation.GetAxisX().Dot(Z)) < 1.e-6) X = Rotation.GetAxisX();
            Grid = FTransform(FRotationMatrix::MakeFromZX(Z,X).ToQuat(),GroundOrigin(*Anchor));
            const auto InGrid = [&](const FPiece& P)
            {
                return P.StockBounds().TransformBy(FTransform(Grid.GetRotation().Inverse()*Frame*Orientation(P)));
            };
            Phase = InGrid(*Anchor).Min-InGrid(Part).Min;
        }
        else Grid = FTransform(SurfaceFrame(Normal,Frame),Raw);

        const auto Local = Grid.InverseTransformPosition(Raw);
        const auto Cells = gametools::building::grid_seats({Local.X,Local.Y},{Phase.X,Phase.Y},PitchCm);
        if (!Cells) return;
        const auto& First = Cells->center;
        const auto Locate = [&](int8 U, int8 V)
        {
            auto Point = Grid.TransformPosition(FVector(First[0]+U*PitchCm,First[1]+V*PitchCm,0.));
            if (!Anchor) return Point;
            Part.Floor = FTransform(Frame,Point);
            const auto Body = Part.Pose();
            const double Radius = SupportDepth(Part,Body.InverseTransformVectorNoScale(-Normal));
            const double Depth = Surface ? Radius-(Body.GetLocation()-Surface->ImpactPoint).Dot(Normal) : Local.Z;
            if ((Depth < -TerrainSkinCm || Depth > FMath::Clamp(Radius,0.,double(HalfWidth))) &&
                !(Depth < 0. && ContactFace(*Anchor,Part))) Point += Normal*Depth;
            return Point;
        };
        const auto Primary = Locate(Bias.U,Bias.V);
        Add(Primary,Bias);
        if (Count > 1)
        {
            // 球面上网格悬空时可回到真实命中点，保留相同的整组朝向。
            const bool bSurface = Anchor && FMath::Abs((Raw-Primary).Dot(Normal)) > TerrainSkinCm &&
                FVector::DistSquared(Raw,Primary) <= 2.*PitchCm*PitchCm;
            if (bSurface)
            {
                Add(Raw,{BaseId});
                --Count;
            }
            for (auto [U,V] : Cells->neighbors)
            {
                if (Count <= 1) break;
                const auto Point = Locate(U,V);
                if (FVector::DistSquared(Point,Primary) > FMath::Square(FMath::Sqrt(2.)*PitchCm+ContactToleranceCm) ||
                    Point.Equals(Primary,ContactToleranceCm) || (bSurface && Point.Equals(Raw,ContactToleranceCm))) continue;
                Add(Point,{BaseId,0,U,V});
                --Count;
            }
        }
        Part.Floor = FTransform(Frame,Primary);
    }

    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part, const FHitResult* Surface,
        const FBuildingGrid* Index)
    {
        if (!Part.GroundModule()) return;
        if (const auto* Anchor = GroundAnchor(Parts,Part.Floor.GetLocation(),Part.Floor.GetUnitAxis(EAxis::Z),Index,Part.Id))
        {
            SetCenter(Part,FVector(0.,0.,-SolidBounds(Part).Min.Z));
            GroundSeats(Anchor,Part,Surface,{},1,[](FVector,FGHSeatBias){});
        }
    }

    EPlacement FRigidPlacement::OnGround(const FPlacementSurface& Surface, const FHitResult& Hit,
        TConstArrayView<FPiece> Parts, int32 Turns, FPiece& Pivot, FPlacementSeats& Seats) const
    {
        if (!Scene.IsEmpty() && Scene.Last().Id == MAX_int32) return EPlacement::Limit;
        const auto Normal = Surface.Floor.UnrotateVector(Hit.ImpactNormal).GetSafeNormal();
        const auto Seat = gametools::building::ground_grip(Held,Axes(Normal),ContactToleranceCm,
            ReadRotation(Rotation),RequestedGrip());
        if (!Seat || Held.size() != size_t(Parts.Num())) return EPlacement::Invalid;
        const auto& Source = Parts[int32(Seat->member)];
        Pivot.Kind = EPart::Module;
        Pivot.Id = Scene.IsEmpty() ? 1 : Scene.Last().Id+1;
        if (&Pivot != &Source) static_cast<FPartGeometry&>(Pivot) = Source;
        const auto Result = Ground(Hit,Turns,Pivot,Surface.Floor,Source.Twist);
        if (Result != EPlacement::Ready) return Result;
        const auto Shift = Surface.Floor.RotateVector(FromAxes(Seat->offset));
        const auto Offset = FVector(Pivot.LocalCm)+Pivot.SubCm-FromAxes(Held[Seat->member].pose.center);
        GroundSeats(Surface.GroundBase,Pivot,&Hit,Grip.Bias,Seats.Count,[&](FVector Point, FGHSeatBias Bias)
        {
            FGripFrame Match{Point,Hit.ImpactNormal,Surface.Floor*Rotation,
                FromAxes(Seat->grip.point),FromAxes(Seat->grip.half),Bias};
            if (Surface.GroundBase) Match.SetSupport(*Surface.GroundBase);
            Seats.Items.Add({FTransform(Surface.Floor,Point-Shift),Offset,Match});
        });
        if (Seats.Items.IsEmpty()) return EPlacement::Invalid;
        const auto& First = Seats.Items[0];
        const auto PivotCenter = First.Floor.TransformPosition(Offset+FromAxes(Held[Seat->member].pose.center));
        AlignNearby(Seats,0,PivotCenter+Shift);
        return EPlacement::Ready;
    }

    static bool GroundChanged(const FPiece& Part, const Planet::FPlanetFrame& Frame, const TSet<FIntVector>& Points)
    {
        // 一个采样点只改变共享它的八个一米单元。同块远处的编辑不能恢复已被冲击撤掉的地锚。
        const auto Pose = Part.Pose();
        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            const auto Bounds = Frame.ToLocal(Part.LocalBox(I).ExpandBy(TerrainSkinCm).TransformBy(Pose)).ExpandBy(1.);
            for (int32 Z = FMath::CeilToInt32(Bounds.Min.Z); Z <= Bounds.Max.Z; ++Z)
            for (int32 Y = FMath::CeilToInt32(Bounds.Min.Y); Y <= Bounds.Max.Y; ++Y)
            for (int32 X = FMath::CeilToInt32(Bounds.Min.X); X <= Bounds.Max.X; ++X)
                if (Points.Contains(FIntVector(X,Y,Z))) return true;
        }
        return false;
    }

    TSet<int32> AffectedFootings(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
        const Planet::FPlanetFrame& Frame, const TSet<FIntVector>& Points)
    {
        TSet<int32> Slots;
        if (Points.IsEmpty() || Parts.IsEmpty()) return Slots;
        // 每个建筑网格只访问一次。粗筛留出接触盒旋转后在世界轴上的误差。
        if (Grid)
        {
            TSet<FIntVector> Visited;
            const FVector Extent(100. + 2.*TerrainSkinCm);
            for (const auto& Point : Points)
                Grid->CollectCells(FBox::BuildAABB(Frame.ToWorld(FVector(Point)), Extent), Visited, Slots);
        }
        else
            for (int32 I = 0; I < Parts.Num(); ++I)
                if (Parts[I].Fixed() && Parts[I].Kind == EPart::Module) Slots.Add(I);
        for (auto It = Slots.CreateIterator(); It; ++It)
            if (!GroundChanged(Parts[*It], Frame, Points)) It.RemoveCurrent();
        return Slots;
    }

    bool EnsurePart(AGHHomeScene* Scene, const FPiece& Part)
    {
        // 长杆另一端也可能接地，余量覆盖接触盒旋转后的外扩。
        return Scene && Scene->EnsureArea(Part.WorldBounds(), 2.*TerrainSkinCm);
    }

    bool EnsureFootingAreas(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, const TSet<int32>& Slots)
    {
        // 一次申请所有缺区。
        bool bReady = true;
        for (int32 Index : Slots)
            if (!EnsurePart(&Scene, Parts[Index])) bReady = false;
        return bReady;
    }

    uint16 GroundContacts(const UWorld& World, const FPiece& Part)
    {
        // 任一剩余实体接触地形就能提供支撑。只认地形组件，不把其他静态物体当作岩壁。
        const auto Body = Part.Pose();
        TArray<FOverlapResult> Matches;
        uint16 Count = 0;
        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            const FBox Box = Part.LocalBox(I);
            Matches.Reset();
            World.OverlapMultiByObjectType(Matches,Body.TransformPosition(Box.GetCenter()),Body.GetRotation(),
                FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionShape::MakeBox(Box.GetExtent()+FVector(TerrainSkinCm)),
                FCollisionQueryParams(SCENE_QUERY_STAT(ModuleGround),true));
            for (const auto& Match : Matches)
            {
                const auto* Component = Match.GetComponent();
                if (!Component || !Component->ComponentHasTag(TEXT("HomeSurface"))) continue;
                ++Count;
                break;
            }
        }
        return Count;
    }

    EPlacement CheckGround(const UWorld& World, FPiece& Part)
    {
        if (Part.Kind != EPart::Module || Part.Id <= 0 || Part.FloorId <= 0 ||
            !ValidSpec(Part.Spec) || Part.Rotation >= 24 || !Part.Twist.IsNormalized() ||
            !Part.Floor.IsValid() || !Part.Floor.GetScale3D().Equals(FVector::OneVector) ||
            Part.SubCm.ContainsNaN() || Part.SubCm.GetAbsMax() > .5+UE_DOUBLE_SMALL_NUMBER)
            return EPlacement::Invalid;
        // 每件重新取样，不能继承拖建起点或组合模板的地形接触状态。
        Part.Contacts = GroundContacts(World,Part);
        if (Part.Contacts) return EPlacement::Ready;
        const auto Sample = Part.Pose().TransformPosition(Part.LocalBurialSample());
        return InsideTerrain(World,Sample) ? EPlacement::Buried : EPlacement::NeedSupport;
    }
}
