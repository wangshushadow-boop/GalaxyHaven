#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHPartShape.h"
#include "Building/GHVoxelDrill.h"
#include "Serialization/Archive.h"
#include <bit>

namespace GH::Building::VoxelDrill
{
    namespace V = gametools::voxel;
    static_assert(Width*Geometry::DrillStepCm == Module::PitchCm);
    constexpr uint8 VoxelTag = MAX_uint8-1;
    static_assert(FGHDrillShape::MaxBoxes < VoxelTag && MaxLength <= MAX_uint8);

    // 单件只存一份占用位。每个合并区的六个格坐标是碰撞索引，不再常驻一份浮点盒。
    struct FRun
    {
        uint8 Start[3], Size[3];

        explicit FRun(const V::Region& Box)
        {
            for (int32 I = 0; I < 3; ++I)
            {
                Start[I] = uint8(Box.origin[I]);
                Size[I] = uint8(Box.extent[I]);
            }
        }

        FBox Bounds(FVector Origin) const
        {
            return Restore(Origin,{{Start[0],Start[1],Start[2]},{Size[0],Size[1],Size[2]}});
        }
    };

    static int32 WordCount(int32 Length) { return (Width*Width*Length+63)/64; }
}

namespace DrillGrid = GH::Building::VoxelDrill;

struct FGHVoxelSolid
{
    gametools::voxel::PackedSolid Solid;
    TArray<DrillGrid::FRun> Runs;

    static const FGHVoxelSolid* Read(const FGHDrillShape& Shape)
    {
        const auto* Grid = Shape.Storage.TryGet<FGHDrillShape::FGrid>();
        return Grid ? &Grid->Get() : nullptr;
    }

    int32 Length() const { return int32(Solid.region.extent[2]); }
    FVector Origin() const
    {
        return FVector(DrillGrid::Width,DrillGrid::Width,Length())*(-.5*GH::Building::Geometry::DrillStepCm);
    }

    float Fraction() const
    {
        int32 Count = 0;
        for (auto Word : Solid.words) Count += std::popcount(Word);
        return float(Count)/float(DrillGrid::Width*DrillGrid::Width*Length());
    }

    static bool Cheaper(int32 Count, int32 Length)
    {
        const size_t Bytes = sizeof(FGHVoxelSolid)+DrillGrid::WordCount(Length)*sizeof(uint64)+
            size_t(Count)*sizeof(DrillGrid::FRun);
        return gametools::voxel::prefer_voxels(Count,sizeof(FBox),Bytes);
    }

    // 从占用位重建一次确定性索引。编辑后若盒更便宜，直接交回简单表示。
    static bool Store(FGHDrillShape& Out, gametools::voxel::PackedSolid&& Data, bool bFromWire = false)
    {
        const auto Merged = gametools::voxel::unpack_solid(Data,DrillGrid::MaxCells);
        if (!Merged || Merged->size() > FGHDrillShape::MaxBoxes) return false;
        const int32 Count = int32(Merged->size());
        FGHVoxelSolid Next{MoveTemp(Data),{}};
        Out = {};
        Out.Remaining = Next.Fraction();
        if (!Count || !Out.Edited()) return true;
        // 接收端不能因平台内存布局不同而改写发送方选定的表示及其摘要。
        if (bFromWire || Cheaper(Count,Next.Length()))
        {
            Next.Runs.Reserve(Count);
            for (const auto& Box : *Merged) Next.Runs.Emplace(Box);
            Out.Storage.Emplace<FGHDrillShape::FGrid>(MakeShared<FGHVoxelSolid>(MoveTemp(Next)));
        }
        else
        {
            auto& Boxes = Out.Materialize();
            Boxes.Reserve(Count);
            for (const auto& Box : *Merged) Boxes.Add(DrillGrid::Restore(Next.Origin(),Box));
        }
        return true;
    }
};

int32 FGHDrillShape::NumBoxes() const
{
    if (const auto* Grid = FGHVoxelSolid::Read(*this)) return Grid->Runs.Num();
    return Storage.Get<TArray<FBox>>().Num();
}

FBox FGHDrillShape::Box(int32 Index) const
{
    if (const auto* Grid = FGHVoxelSolid::Read(*this)) return Grid->Runs[Index].Bounds(Grid->Origin());
    return Storage.Get<TArray<FBox>>()[Index];
}

SIZE_T FGHDrillShape::GetAllocatedSize() const
{
    if (const auto* Grid = FGHVoxelSolid::Read(*this))
        return sizeof(*Grid)+Grid->Runs.GetAllocatedSize()+Grid->Solid.words.capacity()*sizeof(uint64);
    return Storage.Get<TArray<FBox>>().GetAllocatedSize();
}

int32 FGHDrillShape::VoxelBytes() const
{
    const auto* Grid = FGHVoxelSolid::Read(*this);
    return Grid ? 2+int32(Grid->Solid.words.size()*sizeof(uint64)) : 0;
}

bool FGHDrillShape::operator==(const FGHDrillShape& Other) const
{
    if (Remaining != Other.Remaining || Storage.GetIndex() != Other.Storage.GetIndex()) return false;
    if (const auto* Grid = FGHVoxelSolid::Read(*this))
    {
        const auto* Right = FGHVoxelSolid::Read(Other);
        return Right && (Grid == Right || Grid->Solid == Right->Solid);
    }
    return Storage.Get<TArray<FBox>>() == Other.Storage.Get<TArray<FBox>>();
}

TArray<FBox>& FGHDrillShape::Materialize()
{
    if (const auto* Grid = FGHVoxelSolid::Read(*this))
    {
        TArray<FBox> Boxes;
        Boxes.Reserve(Grid->Runs.Num());
        for (const auto& Run : Grid->Runs) Boxes.Add(Run.Bounds(Grid->Origin()));
        Storage.Set<TArray<FBox>>(MoveTemp(Boxes));
    }
    return Storage.Get<TArray<FBox>>();
}

bool FGHDrillShape::Valid(const FBox* Stock) const
{
    if (!FMath::IsFinite(Remaining) || Remaining < 0.f || Remaining > 1.f || NumBoxes() > MaxBoxes) return false;
    if (Remaining == 1.f || Remaining == 0.f) return NumBoxes() == 0;
    if (const auto* Grid = FGHVoxelSolid::Read(*this))
        return (!Stock || (Stock->Min == Grid->Origin() && Stock->Max == -Grid->Origin())) &&
            Remaining == Grid->Fraction();
    for (const auto& Region : Storage.Get<TArray<FBox>>())
        if (!Region.IsValid || Region.ContainsNaN() || Region.GetExtent().GetMin() <= 0.) return false;
    return NumBoxes() > 0;
}

bool FGHDrillShape::Optimize(const FBox& Stock)
{
    if (Voxelized() || !FGHVoxelSolid::Cheaper(NumBoxes(),1)) return Valid(&Stock);
    gametools::voxel::Region Grid;
    if (!DrillGrid::Project(Stock.Min,Stock,Grid) || Stock.Min != -Stock.Max ||
        Grid.extent[0] != DrillGrid::Width || Grid.extent[1] != DrillGrid::Width ||
        Grid.extent[2] > DrillGrid::MaxLength || !FGHVoxelSolid::Cheaper(NumBoxes(),int32(Grid.extent[2])))
        return Valid(&Stock);

    TArray<gametools::voxel::Region,TInlineAllocator<8>> Cells;
    Cells.Reserve(NumBoxes());
    for (const auto& Region : Storage.Get<TArray<FBox>>())
        if (!DrillGrid::Project(Stock.Min,Region,Cells.AddDefaulted_GetRef())) return Valid(&Stock);
    auto Data = gametools::voxel::pack_solid(Grid,{Cells.GetData(),size_t(Cells.Num())},DrillGrid::MaxCells);
    if (!Data) return false;
    FGHDrillShape Candidate;
    // 同一占用形状的贪心分盒数可能增加。连同索引一起比原数组更小时才替换。
    if (FGHVoxelSolid::Store(Candidate,MoveTemp(*Data)) &&
        gametools::voxel::prefer_voxels(NumBoxes(),sizeof(FBox),Candidate.GetAllocatedSize()))
        *this = MoveTemp(Candidate);
    return Valid(&Stock);
}

std::optional<GH::Building::EPlacement> GH::Building::VoxelDrill::Cut(
    const FPartGeometry& Source, std::span<const Aabb> Cutters, FGHDrillShape& Out)
{
    const auto* Grid = FGHVoxelSolid::Read(Source.Drill);
    if (!Grid) return std::nullopt;
    const auto Stock = ToAabb(Source.StockBounds());
    TArray<V::Region,TInlineAllocator<8>> Cells;
    for (const auto& Cutter : Cutters)
    {
        const auto Hit = Stock.volume_intersection(Cutter,UE_SMALL_NUMBER);
        if (Hit && !Project(Grid->Origin(),ToBox(Hit),Cells.AddDefaulted_GetRef())) return std::nullopt;
    }
    // 快照与设计层可能共享旧位图，只在本次试算的副本上清除。
    auto Data = Grid->Solid;
    const auto Changed = V::erase_solid(Data,{Cells.GetData(),size_t(Cells.Num())},MaxCells);
    if (!Changed) return EPlacement::Invalid;
    if (!*Changed) return EPlacement::NoChange;
    if (!FGHVoxelSolid::Store(Out,MoveTemp(Data))) return std::nullopt;
    return EPlacement::Ready;
}

bool FGHDrillShape::Serialize(FArchive& Ar)
{
    // 0 为完整毛坯，255 为空，254 为体素。先验长度和填充位，再替换现有几何。
    if (Ar.IsSaving() && !Valid()) return false;
    uint8 Tag = Remaining == 0.f ? MAX_uint8 : Voxelized() ? DrillGrid::VoxelTag : uint8(NumBoxes());
    Ar << Tag;
    if (Ar.IsError()) return false;
    FGHDrillShape Loaded;
    auto& Shape = Ar.IsLoading() ? Loaded : *this;
    if (Tag == DrillGrid::VoxelTag)
    {
        const auto* Grid = FGHVoxelSolid::Read(Shape);
        uint8 Length = Grid ? uint8(Grid->Length()) : 0;
        Ar << Length;
        if (Ar.IsError() || !Length || Length > DrillGrid::MaxLength) return false;
        if (Ar.IsLoading())
        {
            const int32 Count = DrillGrid::WordCount(Length);
            if (int64(Count)*int64(sizeof(uint64)) > Ar.TotalSize()-Ar.Tell()) return false;
            gametools::voxel::PackedSolid Data;
            Data.region.extent = {DrillGrid::Width,DrillGrid::Width,Length};
            Data.words.resize(Count);
            for (auto& Word : Data.words)
            {
                uint64 Value = 0;
                Ar << Value;
                Word = Value;
            }
            if (Ar.IsError() || !FGHVoxelSolid::Store(Loaded,MoveTemp(Data),true) || !Loaded.Voxelized()) return false;
        }
        else
        {
            for (uint64 Word : Grid->Solid.words) Ar << Word;
        }
    }
    else if (!Tag || Tag == MAX_uint8) Shape.Remaining = Tag ? 0.f : 1.f;
    else
    {
        if (Tag > MaxBoxes) return false;
        Ar << Shape.Remaining;
        if (Ar.IsError() || !(Shape.Remaining > 0.f && Shape.Remaining < 1.f)) return false;
        auto& Boxes = Shape.Materialize();
        if (Ar.IsLoading())
        {
            if (int64(Tag)*6*int64(sizeof(double)) > Ar.TotalSize()-Ar.Tell()) return false;
            Boxes.SetNum(Tag);
        }
        for (auto& Region : Boxes) Ar << Region;
    }
    if (Ar.IsError() || (Ar.IsLoading() && !Loaded.Valid())) return false;
    if (Ar.IsLoading()) *this = MoveTemp(Loaded);
    return true;
}
