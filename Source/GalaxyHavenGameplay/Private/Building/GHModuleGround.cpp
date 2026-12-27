#include "Building/GHModuleGround.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHStockSolid.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeTerrain.h"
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
            if (!State) return false;
            const auto Terrain = State->Home().Terrain();
            if (!Terrain) return false;
            const FVector P = (Center-Planet::HomeCenter)*.01;
            if (P.Size() > Terrain->OuterRadius() + 2.) return false;
            const FIntVector Base(FMath::FloorToInt(P.X),FMath::FloorToInt(P.Y),FMath::FloorToInt(P.Z));
            const FVector T = P-FVector(Base);
            double Density = 0.;
            for (int32 Z = 0; Z <= 1; ++Z)
            for (int32 Y = 0; Y <= 1; ++Y)
            for (int32 X = 0; X <= 1; ++X)
                Density += Terrain->Density(Base+FIntVector(X,Y,Z)) *
                    (X ? T.X : 1.-T.X)*(Y ? T.Y : 1.-T.Y)*(Z ? T.Z : 1.-T.Z);
            return Density < 0.;
        }

        // 从底部开始找离光标最近的接触点。只沿仍可移动的局部轴修正嵌入量，
        // 每轮至少贴到一面或完成修正，竖直岩壁和洞顶都不需要单独处理。
        void SeatOnSurface(FPiece& Part, const FHitResult& Hit)
        {
            const FTransform Body = Part.Pose();
            const FVector Half = Part.Extent();
            const FVector Inward = Body.InverseTransformVectorNoScale(-Hit.ImpactNormal);
            const double Radius = Inward.GetAbs().Dot(Half);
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
        return Part.StockBounds().TransformBy(FTransform(Orientation(Part)));
    }

    int32 GroundHeight(const FPiece& Part)
    {
        return FMath::RoundToInt(-SolidBounds(Part).Min.Z);
    }

    FQuat GravityFrame(FVector Point)
    {
        const auto Up = (Point-Planet::HomeCenter).GetSafeNormal();
        if (Up.IsNearlyZero()) return FQuat::Identity;
        return FRotationMatrix::MakeFromZX(Up,
            FMath::Abs(Up.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
    }

    EPlacement Ground(const FHitResult& Hit, int32 Turns, FPiece& Part, FQuat Twist)
    {
        if (Part.Id <= 0 || Part.Kind != EPart::Module || !ValidSpec(Part.Spec) || Turns < 0 || Turns >= 24 ||
            Hit.ImpactPoint.ContainsNaN() || !Hit.ImpactNormal.IsNormalized() ||
            !Twist.IsNormalized()) return EPlacement::Invalid;
        if (!Hit.bBlockingHit || Hit.bStartPenetrating || !Hit.GetComponent() ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::NeedFloor;
        if (Hit.ImpactPoint.Equals(Planet::HomeCenter)) return EPlacement::Invalid;
        // 局部 Z 始终朝重力反方向。接触面确定落点与面内偏移，拖铺另行选面。
        const auto Frame = GravityFrame(Hit.ImpactPoint);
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

    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part, const FHitResult* Surface,
        const FBuildingGrid* Index)
    {
        if (!Part.GroundModule()) return;
        constexpr double Radius = 600.;
        const FVector Point = Part.Floor.GetLocation();
        const FVector Up = Part.Floor.GetUnitAxis(EAxis::Z);
        const FPiece* Anchor = nullptr;
        double Best = Radius*Radius;
        FBuildingGrid::Visit(Index,Parts,FBox::BuildAABB(Point,FVector(Radius)),[&](const FPiece& P)
        {
            if (!P.GroundModule() || P.Id == Part.Id) return;
            const auto Delta = Point-GroundOrigin(P);
            const double D = Delta.SizeSquared();
            if (D > Best || (Anchor && D == Best && P.Id > Anchor->Id)) return;
            if (FMath::Abs(P.Floor.GetUnitAxis(EAxis::Z).Dot(Delta)) > 40. ||
                Up.Dot(P.Floor.GetUnitAxis(EAxis::Z)) < .9986) return;
            Best = D;
            Anchor = &P;
        });
        if (!Anchor) return;

        // 同一建筑共用起点的重力基准，避免水平拼接时每根各自沿球面偏转。
        const auto Frame = FTransform(Anchor->Floor.GetRotation(),GroundOrigin(*Anchor));
        AlignHeading(*Anchor,Part);
        FVector GridX = Frame.GetUnitAxis(EAxis::X);
        const FVector Z = Frame.GetUnitAxis(EAxis::Z);
        const FQuat Rotation = Anchor->Pose().GetRotation();
        if (FMath::Abs(Rotation.GetAxisZ().Dot(Z)) < 1.e-6) GridX = Rotation.GetAxisZ();
        else if (FMath::Abs(Rotation.GetAxisX().Dot(Z)) < 1.e-6) GridX = Rotation.GetAxisX();
        const auto GridRotation = FRotationMatrix::MakeFromZX(Z,GridX).ToQuat();
        const auto Grid = FTransform(GridRotation,Frame.GetLocation());
        const auto InGrid = [&](const FPiece& P)
        {
            return P.StockBounds().TransformBy(FTransform(GridRotation.Inverse()*Frame.GetRotation()*Orientation(P)));
        };
        const auto Bias = InGrid(*Anchor).Min-InGrid(Part).Min;
        const auto Local = Grid.InverseTransformPosition(Point);
        const auto Snap = [](double V, double Offset) { return FMath::RoundToDouble((V-Offset)/PitchCm)*PitchCm+Offset; };
        FVector Center(Snap(Local.X,Bias.X),Snap(Local.Y,Bias.Y),0.);
        Part.Floor = FTransform(Frame.GetRotation(),Grid.TransformPosition(Center));
        const double HalfHeight = -SolidBounds(Part).Min.Z;
        SetCenter(Part,FVector(0.,0.,HalfHeight));
        // 已经贴合或有邻件承托时保持网格。其余位置沿命中面法线修正，竖直岩壁也不会除零。
        const FVector Normal = Surface ? FVector(Surface->ImpactNormal) : Z;
        const auto Body = Part.Pose();
        const double RadiusOnNormal = Body.InverseTransformVectorNoScale(Normal).GetAbs().Dot(Part.Extent());
        const double Depth = Surface ? RadiusOnNormal-(Body.GetLocation()-Surface->ImpactPoint).Dot(Normal) : Local.Z;
        if (Depth >= -TerrainSkinCm && Depth <= FMath::Min(HalfWidth,RadiusOnNormal)) return;
        if (Depth < 0. && ContactFace(*Anchor,Part)) return;
        Part.Floor.AddToTranslation(Normal*Depth);
    }

    void OffsetOnSurface(FPiece& Part, FIntPoint OffsetCm)
    {
        FVector Delta = FVector::ZeroVector;
        Delta[Part.GuideAxis == 0 ? 1 : 0] = OffsetCm.X;
        Delta[Part.GuideAxis == 2 ? 1 : 2] = OffsetCm.Y;
        Part.Floor.AddToTranslation(Part.Floor.TransformVectorNoScale(Delta));
    }

    static bool GroundChanged(const FPiece& Part, FVector Center, const TSet<FIntVector>& Points)
    {
        // 一个采样点只改变共享它的八个一米单元。同块远处的编辑不能恢复已被冲击撤掉的地锚。
        const auto Pose = Part.Pose();
        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            const auto Bounds = Part.LocalBox(I).ExpandBy(TerrainSkinCm).TransformBy(Pose).ExpandBy(100.);
            const FVector Low = (Bounds.Min-Center)*.01;
            const FVector High = (Bounds.Max-Center)*.01;
            for (int32 Z = FMath::CeilToInt32(Low.Z); Z <= High.Z; ++Z)
            for (int32 Y = FMath::CeilToInt32(Low.Y); Y <= High.Y; ++Y)
            for (int32 X = FMath::CeilToInt32(Low.X); X <= High.X; ++X)
                if (Points.Contains(FIntVector(X,Y,Z))) return true;
        }
        return false;
    }

    TSet<int32> AffectedFootings(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, FVector Center,
        const TSet<FIntVector>& Points)
    {
        TSet<int32> Slots;
        if (Points.IsEmpty() || Parts.IsEmpty()) return Slots;
        // 每个建筑网格只访问一次。粗筛留出接触盒旋转后在世界轴上的误差。
        if (Grid)
        {
            TSet<FIntVector> Visited;
            const FVector Extent(100. + 2.*TerrainSkinCm);
            for (const auto& Point : Points)
                Grid->CollectCells(FBox::BuildAABB(Center+FVector(Point)*100.,Extent),Visited,Slots);
        }
        else
            for (int32 I = 0; I < Parts.Num(); ++I)
                if (Parts[I].Fixed() && Parts[I].Kind == EPart::Module) Slots.Add(I);
        for (auto It = Slots.CreateIterator(); It; ++It)
            if (!GroundChanged(Parts[*It],Center,Points)) It.RemoveCurrent();
        return Slots;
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
