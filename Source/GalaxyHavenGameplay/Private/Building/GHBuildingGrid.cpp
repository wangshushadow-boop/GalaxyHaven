#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHStockSolid.h"

namespace GH::Building
{
    namespace
    {
        constexpr double CellSizeCm = 200.;

        FIntVector GridCell(const FVector& P)
        {
            const auto Cell = [](double V) { return FMath::FloorToInt32(V/CellSizeCm); };
            return {Cell(P.X),Cell(P.Y),Cell(P.Z)};
        }

        template<typename F>
        void VisitCells(FIntVector Min, FIntVector Max, F Visit)
        {
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
                for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
                    for (int32 X = Min.X; X <= Max.X; ++X)
                        Visit(FIntVector(X,Y,Z));
        }
    }

    void FBuildingGrid::Reset(TConstArrayView<FPiece> Parts)
    {
        Cells.Reset();
        Slots.Reset();
        Owners.Reset();
        FloorMembers.Reset();
        Uppers.Reset();
        Update(Parts,{});
    }

    void FBuildingGrid::Update(TConstArrayView<FPiece> Parts, TConstArrayView<int32> ChangedIndices)
    {
        const int32 Previous = Slots.Num();
        if (Parts.Num() < Previous) return Reset(Parts);
        Slots.SetNum(Parts.Num());
        const auto Refresh = [&](int32 I)
        {
            const auto& P = Parts[I];
            auto& Slot = Slots[I];
            // 已移除的下件仍标记原基准，断边两侧的固定件都要纳入结构复核。
            if (P.FloorId != Slot.Floor)
            {
                if (Slot.Floor != INDEX_NONE) FloorMembers.RemoveSingle(Slot.Floor,I);
                Slot.Floor = P.FloorId;
                FloorMembers.Add(Slot.Floor,I);
                Owners.Add(P.Id,Slot.Floor);
            }
            const int32 Count = P.Fixed() ? P.SupportCount() : 0;
            bool bChanged = Count != Slot.Supports.Num();
            for (int32 J = 0; !bChanged && J < Count; ++J)
                bChanged = P.SupportAt(J) != Slot.Supports[J];
            if (bChanged)
            {
                for (int32 Id : Slot.Supports) Uppers.RemoveSingle(Id,I);
                Slot.Supports.Empty(Count);
                for (int32 J = 0; J < Count; ++J)
                {
                    const int32 Id = P.SupportAt(J);
                    Slot.Supports.Add(Id);
                    Uppers.Add(Id,I);
                }
            }

            FRange Next;
            if (P.Fixed() && P.Kind == EPart::Module)
            {
                auto Box = Module::Solid::Bounds(P.Spec).TransformBy(P.Pose());
                // 斜放的方材在重力坐标系下的底面中心可能落在世界包围盒之外。
                if (P.GroundModule()) Box += Module::GroundOrigin(P);
                Next = {GridCell(Box.Min),GridCell(Box.Max)};
            }
            auto& Old = Slot.Region;
            if (Next == Old) return;
            VisitCells(Old.Min,Old.Max,[&](FIntVector Cell)
            {
                auto& Members = Cells.FindChecked(Cell);
                Members.RemoveSingleSwap(I,EAllowShrinking::No);
                if (Members.IsEmpty()) Cells.Remove(Cell);
            });
            VisitCells(Next.Min,Next.Max,[&](FIntVector Cell) { Cells.FindOrAdd(Cell).Add(I); });
            Old = Next;
        };
        for (int32 I : ChangedIndices)
            if (I >= 0 && I < Previous) Refresh(I);
        for (int32 I = Previous; I < Parts.Num(); ++I) Refresh(I);
    }

    // 按基准双向扩展。与通用路径相同，接面是否断开只影响传力，不影响复核范围。
    void FBuildingGrid::ExpandFloors(TConstArrayView<FPiece> Parts, TSet<int32>& Roots, TArray<int32>& Indices) const
    {
        Indices.Reset();
        auto Pending = Roots.Array();
        const auto Add = [&](int32 Floor)
        {
            bool bSeen;
            Roots.Add(Floor,&bSeen);
            if (!bSeen) Pending.Add(Floor);
        };
        for (int32 I = 0; I < Pending.Num(); ++I)
        {
            const int32 Root = Pending[I];
            for (auto It = FloorMembers.CreateConstKeyIterator(Root); It; ++It)
            {
                const int32 Slot = It.Value();
                const auto& P = Parts[Slot];
                if (P.Fixed()) Indices.Add(Slot);
                for (int32 Id : Slots[Slot].Supports)
                    if (const auto* Floor = Owners.Find(Id); Floor && *Floor != Root) Add(*Floor);
                for (auto Up = Uppers.CreateConstKeyIterator(P.Id); Up; ++Up)
                    if (const int32 Floor = Slots[Up.Value()].Floor; Floor != Root) Add(Floor);
            }
        }
    }

    void FBuildingGrid::Visit(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, const FBox& Region,
        TFunctionRef<void(const FPiece&)> Candidate)
    {
        if (Parts.IsEmpty() || !Region.IsValid) return;
        int32 Prefix = 0;
        // 稀疏组合可跨越极大空间，限制空格枚举成本，必要时退回逐件筛选。
        const auto Span = Region.GetSize()/CellSizeCm + FVector(2.);
        if (Grid && Grid->Slots.Num() <= Parts.Num() && Span.X*Span.Y*Span.Z <= 4096.)
        {
            Prefix = Grid->Slots.Num();
            TArray<int32,TInlineAllocator<64>> Hits;
            const auto Min = GridCell(Region.Min);
            VisitCells(Min,GridCell(Region.Max),[&](FIntVector Cell)
            {
                // 跨格的长杆只在两段网格范围的第一个公共格加入，避免反复排序同一件。
                if (const auto* Members = Grid->Cells.Find(Cell))
                    for (int32 I : *Members)
                        if (Grid->Slots[I].Region.Min.ComponentMax(Min) == Cell) Hits.Add(I);
            });
            Hits.Sort();
            for (int32 I : Hits) Candidate(Parts[I]);
        }
        // 同次拖建前面成功的组合尚未进入现场，必须参与后续组合的复用和支撑。
        for (int32 I = Prefix; I < Parts.Num(); ++I)
            if (Parts[I].Fixed() && Parts[I].Kind == EPart::Module) Candidate(Parts[I]);
    }
}
