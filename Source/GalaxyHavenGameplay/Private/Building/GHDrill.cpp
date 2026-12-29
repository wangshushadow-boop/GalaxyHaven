#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHConstruction.h"
#include "Building/GHStockSolid.h"
#include "Building/GHVoxelDrill.h"
#include "GameToolsSpace.h"
#include <gametools/math/grid.hpp>
#include <span>

namespace GH::Building::Geometry
{
    static EPlacement CutBoxes(const FPartGeometry& Part, std::span<const Aabb> Cutters, FPartGeometry& Candidate)
    {
        if (const auto Status = VoxelDrill::Cut(Part,Cutters,Candidate.Drill)) return *Status;
        TArray<Aabb,TInlineAllocator<8>> Boxes;
        for (int32 I = 0; I < Part.BoxCount(); ++I)
            Boxes.Add(ToAabb(CollisionBounds(Part.LocalBox(I))));
        const auto Result = gametools::math::subtract_solid({Boxes.GetData(),size_t(Boxes.Num())},
            Cutters,FGHDrillShape::MaxBoxes*2,UE_SMALL_NUMBER,.1);
        if (!Result) return EPlacement::Limit;
        if (!Result->cut) return EPlacement::NoChange;
        auto& Remaining = Candidate.Drill.Materialize();
        Remaining.Reserve(int32(Result->pieces.size()));
        for (const auto& Box : Result->pieces) Remaining.Add(ToBox(Box));
        if (!Module::Solid::RestrictDrill(Candidate.Drill,Candidate.StockBounds()))
            return Candidate.Drill.NumBoxes() > FGHDrillShape::MaxBoxes ? EPlacement::Limit : EPlacement::Invalid;
        if (Candidate.VolumeCm3() >= Part.VolumeCm3()-UE_DOUBLE_SMALL_NUMBER) return EPlacement::Invalid;
        return EPlacement::Ready;
    }

    // 设计扣掉本次加工或转给其他片的材料，其他缺损不进入设计。
    static EPlacement CutDesign(const FPartGeometry& Part, std::span<const Aabb> Cutters,
        const FGHDrillShape& Actual, TOptional<FGHDrillShape>& Out)
    {
        FPartGeometry Design{Part.Kind,Part.Spec,Part.DesignShape()}, Result{Part.Kind,Part.Spec,{}};
        const auto Status = CutBoxes(Design,Cutters,Result);
        if (Status != EPlacement::Ready) return Status == EPlacement::NoChange ? EPlacement::Invalid : Status;
        if (!Result.Drill.Covers(Actual)) return EPlacement::Invalid;
        if (Actual.Covers(Result.Drill)) Out.Reset();
        else Out = MoveTemp(Result.Drill);
        return EPlacement::Ready;
    }

    static constexpr size_t MaxCutCells = 2048;

    static EPlacement Cut(FPiece& Part, std::span<const Aabb> Cutters, EGeometryEdit Edit)
    {
        if (Cutters.empty()) return EPlacement::NoChange;
        FPartGeometry Candidate{Part.Kind,Part.Spec,{}};
#if WITH_DEV_AUTOMATION_TESTS
        const bool bCompare = Cutters.size() == 1 && VoxelDrill::Enabled();
        const double Start = bCompare ? FPlatformTime::Seconds() : 0.;
#endif
        const auto Status = CutBoxes(Part,Cutters,Candidate);
#if WITH_DEV_AUTOMATION_TESTS
        if (bCompare)
            VoxelDrill::Compare(Part,Cutters.front(),Candidate,Status == EPlacement::Ready,
                1000.*(FPlatformTime::Seconds()-Start));
#endif
        if (Status != EPlacement::Ready) return Status;
        if (Edit == EGeometryEdit::Damage) Candidate.Undamaged = Part.DesignShape();
        else if (Part.Undamaged.IsSet())
        {
            const auto DesignStatus = CutDesign(Part,Cutters,Candidate.Drill,Candidate.Undamaged);
            if (DesignStatus != EPlacement::Ready) return DesignStatus;
        }
        if (!Candidate.ValidGeometry()) return EPlacement::Invalid;
        static_cast<FPartGeometry&>(Part) = MoveTemp(Candidate);
        Part.Contacts = 0;
        return EPlacement::Ready;
    }

    EPlacement Separate(const TArray<FPiece>& Parts, FPiece& Part, TArray<FPiece>& Added)
    {
        const int32 Count = Part.Drill.NumBoxes();
        if (Count < 2) return EPlacement::Ready;
        if (Count > FGHDrillShape::MaxBoxes) return EPlacement::Invalid;
        TArray<Aabb,TInlineAllocator<8>> Boxes;
        for (const auto& Box : Part.Drill.Regions()) Boxes.Add(ToAabb(Box));
        // 标签从第一个未访问的盒开始。按实体角点排序，保证重分盒不改变同体积片的编号归属。
        Boxes.Sort([](const Aabb& A, const Aabb& B) { return A.min < B.min; });
        size_t Labels[FGHDrillShape::MaxBoxes];
        const auto Components = gametools::math::label_face_components({Boxes.GetData(),size_t(Count)},
            Labels,UE_KINDA_SMALL_NUMBER);
        if (!Components) return EPlacement::Invalid;
        if (*Components == 1) return EPlacement::Ready;
        const int32 Total = int32(*Components);
        if (Parts.IsEmpty() || Added.Num() > Construction::MaxPieces-(Total-1) ||
            Parts.Last().Id > MAX_int32-Added.Num()-(Total-1)) return EPlacement::Limit;

        // 最大体积片继承原编号，各片仍使用原材局部坐标。
        TArray<FGHDrillShape> Shapes;
        Shapes.SetNum(Total);
        TArray<double,TInlineAllocator<8>> Volumes;
        Volumes.SetNumZeroed(Total);
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 K = int32(Labels[I]);
            Shapes[K].Materialize().Add(ToBox(Boxes[I]));
            Volumes[K] += Boxes[I].volume();
        }
        int32 Main = 0;
        for (int32 K = 0; K < Total; ++K)
        {
            if (!Module::Solid::RestrictDrill(Shapes[K],Part.StockBounds())) return EPlacement::Invalid;
            if (Volumes[K] > Volumes[Main]) Main = K;
        }
        // 固定件的设计也要扣除已分给新片的实体，保留原有缺损。动态件沿用脱落前的设计记录。
        if (Part.Undamaged.IsSet() && !Part.GroupId)
        {
            int32 N = 0;
            for (int32 I = 0; I < Count; ++I)
                if (int32(Labels[I]) != Main) Boxes[N++] = Boxes[I];
            const auto Status = CutDesign(Part,{Boxes.GetData(),size_t(N)},Shapes[Main],Part.Undamaged);
            if (Status != EPlacement::Ready) return Status;
        }
        Part.Contacts = 0;
        Part.Drill = MoveTemp(Shapes[Main]);
        for (int32 K = 0; K < Total; ++K)
        {
            if (K == Main) continue;
            auto& Piece = Added.Add_GetRef(PlacedShape(Part,MoveTemp(Shapes[K])));
            Piece.Id = Parts.Last().Id+Added.Num();
            if (Part.GroundModule()) Piece.FloorId = Piece.Id;
            Piece.ModuleDamage = Part.ModuleDamage;
            Piece.AssemblyPath = Part.AssemblyPath;
            Piece.GroupId = Part.GroupId;
        }
        return EPlacement::Ready;
    }

    // 钻切、爆破共用分片和编号分配。所有旧槽位登记后才追加新片，避免打乱原件映射。
    static EPlacement ApplyCut(const TArray<FPiece>& Parts, int32 I, std::span<const Aabb> Cutters,
        EGeometryEdit Mode, FStructureEdit& Edit, TArray<FPiece>& Added)
    {
        auto& Next = Edit.Add(I,Parts[I]);
        const auto Status = Cut(Next,Cutters,Mode);
        if (Status != EPlacement::Ready) return Status;
        const int32 First = Added.Num();
        const auto Result = Separate(Parts,Next,Added);
        if (Result != EPlacement::Ready) return Result;
        for (int32 K = First; K < Added.Num(); ++K) Edit.FragmentSources.Add(Added[K].Id,Next.Id);
        if (!Next.BoxCount())
        {
            Next.bRemoved = true;
            Next.GroupId = 0;
        }
        if (!Parts[I].GroupId) Edit.ContactIds.Add(Next.Id);
        return EPlacement::Ready;
    }

    static void AppendFragments(int32 Base, TArray<FPiece>& Added, FStructureEdit& Edit)
    {
        for (const auto& P : Added)
        {
            Edit.Changed.Add(Base++);
            if (!P.GroupId) Edit.ContactIds.Add(P.Id);
        }
        Edit.Pending.Append(MoveTemp(Added));
    }

    EPlacement BlastParts(const TArray<FPiece>& Parts, TConstArrayView<int32> Targets,
        FVector Center, double Radius, FStructureEdit& Edit)
    {
        if (Targets.Num() > Construction::MaxPieces) return EPlacement::Limit;
        TArray<FPiece> Added;
        for (int32 I : Targets)
        {
            const auto& Part = Parts[I];
            const auto Local = Part.Pose().InverseTransformPosition(Center);
            const auto Boxes = gametools::math::sphere_grid_boxes(ToAabb(Part.StockBounds()),Axes(Local),
                Radius,DrillStepCm,MaxCutCells);
            if (!Boxes) return EPlacement::Limit;
            const auto Status = ApplyCut(Parts,I,*Boxes,EGeometryEdit::Damage,Edit,Added);
            if (Status != EPlacement::Ready) return Status;
            if (Targets.Num() > Construction::MaxPieces-Added.Num()) return EPlacement::Limit;
        }
        AppendFragments(Parts.Num(),Added,Edit);
        return EPlacement::Ready;
    }

    static gametools::math::CylinderSweep Sweep(const FOpening& Path)
    {
        return {Axes(Path.Start),Axes(Path.End),Axes(Path.Inward),Path.Radius,Path.Depth};
    }

    EPlacement PlanCut(const TArray<FPiece>& Parts, const FBuildingGrid* Grid, TConstArrayView<int32> Members,
        const FOpening& Path, FStructureEdit* Out, TFunctionRef<EPlacement(const FPiece&)> Check)
    {
        const auto Bounds = ToBox(Sweep(Path).bounds());
        if (!Bounds.IsValid) return EPlacement::Invalid;
        const bool bMoving = !Members.IsEmpty();
        TArray<int32,TInlineAllocator<16>> Targets;
        if (!bMoving)
        {
            FBuildingGrid::Visit(Grid,Parts,Bounds,[&](const FPiece& P)
            {
                if (P.Fixed() && Bounds.Intersect(P.WorldBounds())) Targets.Add(int32(&P-Parts.GetData()));
            });
            Members = MakeArrayView(Targets);
        }

        FStructureEdit Edit;
        TArray<FPiece> Added;
        int32 Cuts = 0;
        for (int32 I : Members)
        {
            if (!Parts.IsValidIndex(I)) return EPlacement::Stale;
            const auto& Old = Parts[I];
            if (Old.bRemoved || (bMoving && (!Old.GroupId || Old.GroupId != Parts[Members[0]].GroupId)))
                return EPlacement::Stale;

            // 所有构件共用入钻面及轨迹。只把刀具转到原材局部坐标，切口不随接缝换向。
            const auto Tool = Sweep(Path.TransformBy(Old.Pose().Inverse()));
            const auto Cutters = gametools::math::sweep_grid_boxes(ToAabb(Old.StockBounds()),Tool,
                DrillStepCm,MaxCutCells);
            if (!Cutters) return EPlacement::Limit;
            bool bHit = false;
            const int32 Count = Cutters->empty() ? 0 : Old.BoxCount();
            for (int32 K = 0; !bHit && K < Count; ++K)
            {
                const auto Box = ToAabb(CollisionBounds(Old.LocalBox(K)));
                for (const auto& ToolBox : *Cutters)
                    if (Box.volume_intersection(ToolBox,UE_SMALL_NUMBER)) { bHit = true; break; }
            }
            if (!bHit)
            {
                // 动态组在切削后重新分组，未切到的成员也要进入连通图。
                if (bMoving && Out) Edit.Add(I,Old);
                continue;
            }
            const auto Allowed = Check(Old);
            if (Allowed != EPlacement::Ready) return Allowed;
            if (++Cuts > Construction::MaxPieces) return EPlacement::Limit;
            if (!Out) continue;

            const auto Status = ApplyCut(Parts,I,*Cutters,bMoving ? EGeometryEdit::Damage : EGeometryEdit::Design,Edit,Added);
            if (Status != EPlacement::Ready) return Status;
            if (Cuts > Construction::MaxPieces-Added.Num()) return EPlacement::Limit;
        }
        if (!Cuts) return EPlacement::NoChange;
        if (!Out) return EPlacement::Ready;
        AppendFragments(Parts.Num(),Added,Edit);
        *Out = MoveTemp(Edit);
        return EPlacement::Ready;
    }
}

bool GH::Building::FPiece::CutLocal(FVector Point, double Radius, EGeometryEdit Edit)
{
    if (Kind != EPart::Module || Point.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0.) return false;
    const auto Tool = ToAabb(FBox::BuildAABB(Point,FVector(Radius/FMath::Sqrt(3.))));
    const auto Boxes = gametools::math::enclosed_grid_boxes(ToAabb(StockBounds()),Tool,{},
        Geometry::DrillStepCm,Geometry::MaxCutCells);
    return Boxes && Geometry::Cut(*this,*Boxes,Edit) == EPlacement::Ready;
}
