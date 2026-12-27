#include "Building/GHVoxelDrill.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildGeometry.h"
#include "Building/GHConstruction.h"
#include "Building/GHStockSolid.h"
#include "HAL/PlatformMisc.h"
#include <gametools/voxel/boxes.hpp>
#include <gametools/voxel/components.hpp>

namespace GH::Building::VoxelDrill
{
    namespace V = gametools::voxel;
    constexpr double Step = Geometry::DrillStepCm;
    constexpr size_t MaxCells = 4*4*80; // 当前最大方材 20 × 20 × 400 cm。

    bool Enabled()
    {
        static const bool bEnabled = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_VOXEL_COMPARE")) == TEXT("1");
        return bEnabled;
    }

    // 以单件原材最小角为格原点。两端必须能按相同坐标精确还原，禁止吸附到最近格。
    static bool Project(const FVector& Origin, const FBox& Box, V::Region& Out)
    {
        if (!Box.IsValid || Box.ContainsNaN()) return false;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            const double Low = (Box.Min[Axis]-Origin[Axis])/Step;
            const double High = (Box.Max[Axis]-Origin[Axis])/Step;
            if (!FMath::IsFinite(Low) || !FMath::IsFinite(High) || Low < 0. || High > double(MaxCells) || Low >= High ||
                Low != double(int64(Low)) || High != double(int64(High)) ||
                Origin[Axis]+Low*Step != Box.Min[Axis] || Origin[Axis]+High*Step != Box.Max[Axis]) return false;
            Out.origin[Axis] = int64(Low);
            Out.extent[Axis] = int64(High-Low);
        }
        return true;
    }

    static FBox Restore(const FVector& Origin, const V::Region& Box)
    {
        FVector Low, High;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            Low[Axis] = Origin[Axis]+double(Box.origin[Axis])*Step;
            High[Axis] = Origin[Axis]+double(Box.origin[Axis]+Box.extent[Axis])*Step;
        }
        return FBox(Low,High);
    }

    static bool ProjectPart(const FPartGeometry& Part, const FVector& Origin, std::vector<V::MaterialBox>& Boxes)
    {
        Boxes.clear();
        Boxes.reserve(Part.BoxCount());
        for (int32 I = 0; I < Part.BoxCount(); ++I)
        {
            // 碰撞按中心和半尺寸重建，边界变化时不能仅凭材料占据判等。
            const FBox Local = Part.LocalBox(I);
            V::Region Box;
            if (!Project(Origin,Local,Box) || Geometry::CollisionBounds(Local) != Local) return false;
            Boxes.push_back({Box,Part.Spec.Material});
        }
        return true;
    }

    static bool RestorePart(const FVector& Origin, std::span<const V::MaterialBox> Boxes, FPartGeometry& Shape)
    {
        if (Boxes.size() > FGHDrillShape::MaxBoxes) return false;
        Shape.Drill.Boxes.Reserve(int32(Boxes.size()));
        for (const auto& Box : Boxes)
        {
            if (Box.material != Shape.Spec.Material) return false;
            Shape.Drill.Boxes.Add(Restore(Origin,Box.cells));
        }
        return Module::Solid::RestrictDrill(Shape);
    }

    std::optional<FGHDrillShape> Repack(const FPartGeometry& Part)
    {
        const FBox Stock = Part.StockBounds();
        V::Region Grid;
        std::vector<V::MaterialBox> Input;
        if (!Project(Stock.Min,Stock,Grid) || !ProjectPart(Part,Stock.Min,Input)) return std::nullopt;
        const auto Materials = V::rasterize_boxes(Grid,Input,MaxCells);
        if (!Materials) return std::nullopt;
        const auto Output = V::merge_material_boxes(Grid,*Materials);
        FPartGeometry Shape{Part.Kind,Part.Spec,{}};
        if (!Output || !RestorePart(Stock.Min,*Output,Shape)) return std::nullopt;
        return MoveTemp(Shape.Drill);
    }

    template<class T>
    static size_t Bytes(const std::vector<T>& Items) { return Items.capacity()*sizeof(T); }

    struct FSample
    {
        int32 Cells = 0, Boxes = 0, Components = 0, Changed = 0;
        int32 Ordered = -1, First = -1, Scene = -1;
        size_t WorkBytes = 0;
        double Encode = 0., Edit = 0., Label = 0., Merge = 0.;

        const TCHAR* Run(const FPiece& Source, const Aabb& Cutter, const FPartGeometry& Candidate, bool bAccepted)
        {
            if (!Source.ValidGeometry()) return TEXT("invalid");
            const double Start = FPlatformTime::Seconds();
            const FBox Stock = Source.StockBounds();
            const FVector Origin = Stock.Min;
            V::Region Grid, Cut{};
            std::vector<V::MaterialBox> Input;
            if (!Project(Origin,Stock,Grid) || !ProjectPart(Source,Origin,Input)) return TEXT("offgrid");
            // 先裁到本件，避免将刀盒超出构件的部分转为整数格。
            const auto Overlap = ToAabb(Stock).volume_intersection(Cutter,UE_SMALL_NUMBER);
            if (Overlap && !Project(Origin,ToBox(Overlap),Cut)) return TEXT("offgrid");
            auto Materials = V::rasterize_boxes(Grid,Input,MaxCells);
            if (!Materials) return TEXT("invalid");
            Cells = int32(Materials->size());
            const double Encoded = FPlatformTime::Seconds();
            Encode = (Encoded-Start)*1000.;
            const size_t Base = Bytes(Input)+Bytes(*Materials);
            {
                std::vector<V::CellEdit> Edits;
                Edits.reserve(size_t(Cut.extent[0]*Cut.extent[1]*Cut.extent[2]));
                for (int64 Z = 0; Z < Cut.extent[2]; ++Z)
                for (int64 Y = 0; Y < Cut.extent[1]; ++Y)
                for (int64 X = 0; X < Cut.extent[0]; ++X)
                    Edits.push_back({{Cut.origin[0]+X,Cut.origin[1]+Y,Cut.origin[2]+Z},0});
                // 一件单独编辑，块长取本件最长轴，刷新信息不向场景发布。
                const auto Side = FMath::Max3(Grid.extent[0],Grid.extent[1],Grid.extent[2]);
                const auto Result = V::apply_edits(Grid,*Materials,Edits,Side);
                if (Result.status != V::EditStatus::Success) return TEXT("invalid");
                Changed = int32(Result.changes.size());
                WorkBytes = Base+Bytes(Edits)+Bytes(Result.changes)+Bytes(Result.chunks.changed)+Bytes(Result.chunks.refresh);
            }
            const double Edited = FPlatformTime::Seconds();
            Edit = (Edited-Encoded)*1000.;
            if (!bAccepted && Candidate.Drill.Boxes.Num() > FGHDrillShape::MaxBoxes) return TEXT("limit");
            if (bAccepted != (Changed != 0)) return TEXT("mismatch");
            if (!bAccepted) return TEXT("rejected");
            {
                const auto Labels = V::label_components(Grid,*Materials,V::RegionCoverage::Complete);
                if (Labels.status != V::ComponentStatus::Success) return TEXT("invalid");
                Components = int32(Labels.sizes.size());
                WorkBytes = FMath::Max(WorkBytes,Base+Bytes(Labels.labels)+Bytes(Labels.sizes));
            }
            const double Labeled = FPlatformTime::Seconds();
            Label = (Labeled-Edited)*1000.;
            const auto Output = V::merge_material_boxes(Grid,*Materials);
            if (!Output) return TEXT("invalid");
            Boxes = int32(Output->size());
            FPartGeometry Shape{Source.Kind,Source.Spec,{}};
            if (Boxes <= FGHDrillShape::MaxBoxes && !RestorePart(Origin,*Output,Shape)) return TEXT("invalid");
            Merge = (FPlatformTime::Seconds()-Labeled)*1000.;
            const size_t RebuiltBytes = Bytes(*Materials)+Bytes(*Output)+Shape.Drill.Boxes.GetAllocatedSize();
            // 分别回填体素合并结果和正式余盒，逐格核对材料、重叠、漏格与越界。
            const auto Matches = [&](const auto& List)
            {
                const auto Filled = V::rasterize_boxes(Grid,List,MaxCells);
                if (!Filled) return false;
                WorkBytes = FMath::Max(WorkBytes,RebuiltBytes+Bytes(Input)+Bytes(*Filled));
                return *Filled == *Materials;
            };
            if (!Matches(*Output) || !ProjectPart(Candidate,Origin,Input) || !Matches(Input)) return TEXT("mismatch");
            if (Boxes > FGHDrillShape::MaxBoxes) return TEXT("limit");
            if (!Shape.ValidGeometry() || !ProjectPart(Shape,Origin,Input) || !Matches(Input)) return TEXT("mismatch");

            return CompareResult(Source,Candidate,MoveTemp(Shape.Drill));
        }

        const TCHAR* CompareResult(const FPiece& Source, const FPartGeometry& Candidate, FGHDrillShape&& Shape)
        {
            FPiece Reference = Source, Rebuilt = Source;
            Reference.Drill = Candidate.Drill;
            Rebuilt.Drill = MoveTemp(Shape);
            // 同一组有序余盒才能保持碰撞分盒、首盒采样和同步摘要的输入完全一致。
            Ordered = Reference.Drill == Rebuilt.Drill;
            First = Reference.LocalBurialSample() == Rebuilt.LocalBurialSample();
            FConstructionCost Left, Right;
            if (Reference.Connected() != (Components == 1) || Rebuilt.Connected() != (Components == 1) ||
                Reference.VolumeCm3() != Rebuilt.VolumeCm3() || Reference.MassKg() != Rebuilt.MassKg() ||
                !Reference.LocalCentroid().Equals(Rebuilt.LocalCentroid(),UE_DOUBLE_SMALL_NUMBER) ||
                Module::CapacityKN(Reference) != Module::CapacityKN(Rebuilt) ||
                !Left.Refund(Reference) || !Right.Refund(Rebuilt) || Left.Returns != Right.Returns) return TEXT("mismatch");
            Scene = CompareScene(Source,Reference,Rebuilt);
            if (Scene > 0) return TEXT("mismatch");
            return Ordered ? TEXT("exact") : TEXT("layout");
        }
    };

    void Compare(const FPiece& Source, const Aabb& Cutter, const FPartGeometry& Candidate,
        bool bAccepted, double BoxMs)
    {
        FSample Sample;
        const double Start = FPlatformTime::Seconds();
        const TCHAR* Status = Sample.Run(Source,Cutter,Candidate,bAccepted);
        const double Elapsed = Sample.Encode+Sample.Edit+Sample.Label+Sample.Merge;
        const double Verify = (FPlatformTime::Seconds()-Start)*1000.-Elapsed;
        UE_LOG(LogTemp,Display,TEXT("StockPerf voxel status=%s before=%d after=%d cells=%d boxes=%d components=%d ")
            TEXT("changed=%d elapsed_ms=%.6f box_ms=%.6f encode_ms=%.6f edit_ms=%.6f label_ms=%.6f merge_ms=%.6f ")
            TEXT("verify_ms=%.6f work_bytes=%lld ordered=%d first=%d scene=%d id=%d"),
            Status,Source.BoxCount(),bAccepted ? Candidate.BoxCount() : Source.BoxCount(),Sample.Cells,Sample.Boxes,
            Sample.Components,Sample.Changed,Elapsed,BoxMs,Sample.Encode,Sample.Edit,Sample.Label,Sample.Merge,
            Verify,int64(Sample.WorkBytes),Sample.Ordered,Sample.First,Sample.Scene,Source.Id);
    }
}
#endif
