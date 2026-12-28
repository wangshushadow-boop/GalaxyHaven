#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHModuleGround.h"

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
        FixedBounds.Init();
        Cells.Reset();
        Slots.Reset();
        ById.Reset();
        FloorMembers.Reset();
        Uppers.Reset();
        FormerUppers.Reset();
        LoadMembers.Reset();
        Update(Parts,{});
    }

    void FBuildingGrid::Update(TConstArrayView<FPiece> Parts, TConstArrayView<int32> ChangedIndices)
    {
        const int32 Previous = Slots.Num();
        if (Parts.Num() < Previous) return Reset(Parts);
        Slots.SetNum(Parts.Num());
        const auto Unlink = [&](int32 Floor, int32 I)
        {
            if (auto* Members = LoadMembers.Find(Floor))
            {
                Members->Remove(I);
                if (Members->IsEmpty()) LoadMembers.Remove(Floor);
            }
        };
        const auto IndexMember = [&](int32 I)
        {
            const auto& Slot = Slots[I];
            if (Slot.bFixed || Uppers.Contains(Parts[I].Id)) LoadMembers.FindOrAdd(Slot.Floor).Add(I);
            else Unlink(Slot.Floor,I);
        };
        // 引用可先于下件加入。同批尚未入表的下件在自身刷新时读取最新的反向引用。
        const auto RefreshLower = [&](int32 Id)
        {
            const int32 I = FindSlot(Id);
            if (I != INDEX_NONE && !Slots[I].bFixed) IndexMember(I);
        };
        const auto Refresh = [&](int32 I)
        {
            const auto& P = Parts[I];
            auto& Slot = Slots[I];
            // 已移除的下件仍标记原基准，断边两侧的固定件都要纳入结构复核。
            const bool bFloorChanged = P.FloorId != Slot.Floor;
            const bool bFixed = P.Fixed();
            const bool bFixedChanged = bFixed != Slot.bFixed;
            if (bFloorChanged)
            {
                if (Slot.Floor != INDEX_NONE)
                {
                    FloorMembers.RemoveSingle(Slot.Floor,I);
                    Unlink(Slot.Floor,I);
                }
                Slot.Floor = P.FloorId;
                FloorMembers.Add(Slot.Floor,I);
                ById.Add(P.Id,I);
            }
            // 脱落或已拆的上件也可能持有断口。只有扩展传力范围时才排除这些上件。
            const int32 Count = P.SupportCount();
            bool bChanged = bFixedChanged || Count != Slot.Supports.Num();
            for (int32 J = 0; !bChanged && J < Count; ++J)
                bChanged = P.SupportAt(J) != Slot.Supports[J];
            if (bChanged)
            {
                for (int32 Id : Slot.Supports)
                {
                    (Slot.bFixed ? Uppers : FormerUppers).RemoveSingle(Id,I);
                    if (Slot.bFixed) RefreshLower(Id);
                }
                Slot.bFixed = bFixed;
                Slot.Supports.Empty(Count);
                for (int32 J = 0; J < Count; ++J)
                {
                    const int32 Id = P.SupportAt(J);
                    Slot.Supports.Add(Id);
                    (Slot.bFixed ? Uppers : FormerUppers).Add(Id,I);
                    if (Slot.bFixed) RefreshLower(Id);
                }
            }
            if (bFloorChanged || bFixedChanged) IndexMember(I);

            FRange Next;
            if (bFixed && P.Kind == EPart::Module)
            {
                auto Box = P.WorldBounds();
                FixedBounds += Box;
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

    void FBuildingGrid::CollectUppers(int32 Id, TSet<int32>& Indices) const
    {
        for (auto It = Uppers.CreateConstKeyIterator(Id); It; ++It) Indices.Add(It.Value());
        for (auto It = FormerUppers.CreateConstKeyIterator(Id); It; ++It) Indices.Add(It.Value());
    }

    // 同批方材常落在相同的格子里。每格只取一次，精确包围盒和接面交给接头重建。
    void FBuildingGrid::CollectCells(const FBox& Region, TSet<FIntVector>& Visited, TSet<int32>& Indices) const
    {
        if (Cells.IsEmpty()) return;
        VisitCells(GridCell(Region.Min),GridCell(Region.Max),[&](FIntVector Cell)
        {
            bool bSeen;
            Visited.Add(Cell,&bSeen);
            if (bSeen) return;
            if (const auto* Members = Cells.Find(Cell))
                for (int32 Index : *Members) Indices.Add(Index);
        });
    }

    bool FBuildingGrid::AllOnFloor(int32 Floor, TFunctionRef<bool(int32)> Accept) const
    {
        for (auto It = FloorMembers.CreateConstKeyIterator(Floor); It; ++It)
            if (!Accept(It.Value())) return false;
        return true;
    }

    // 按基准双向扩展。与通用路径相同，接面是否断开只影响传力，不影响复核范围。
    void FBuildingGrid::ExpandFloors(TConstArrayView<FPiece> Parts, TSet<int32>& Roots, TArray<int32>& Indices,
        const FPendingParts* Accepted) const
    {
        Indices.Reset();
#if WITH_DEV_AUTOMATION_TESTS
        auto* Sample = Baseline::FSample::Current;
#endif
        auto Pending = Roots.Array();
        const auto Add = [&](int32 Floor)
        {
            bool bSeen;
            Roots.Add(Floor,&bSeen);
            if (!bSeen) Pending.Add(Floor);
        };
        const auto Collect = [&](int32 Root, const FBuildingGrid& Source, TConstArrayView<FPiece> Scene, int32 Base)
        {
            const auto* Selected = Source.LoadMembers.Find(Root);
            if (!Selected) return;
            for (int32 Slot : *Selected)
            {
                const auto& P = Scene[Slot];
#if WITH_DEV_AUTOMATION_TESTS
                if (Sample)
                {
                    ++Sample->FloorVisits;
                    Sample->FloorRemoved += P.bRemoved;
                }
#endif
                if (P.Fixed()) Indices.Add(Base+Slot);
                // 上件须固定，下件即使已拆也保留原基准。两侧都可能通过本批的接头跨基准相连。
                const auto Follow = [&](const FBuildingGrid& Other, TConstArrayView<FPiece> Members)
                {
                    if (P.Fixed())
                        for (int32 Id : Source.Slots[Slot].Supports)
                            if (const int32 I = Other.FindSlot(Id); I != INDEX_NONE && Members[I].FloorId != Root)
                                Add(Members[I].FloorId);
                    for (auto Up = Other.Uppers.CreateConstKeyIterator(P.Id); Up; ++Up)
                    {
                        const auto& Upper = Members[Up.Value()];
                        if (Upper.FloorId != Root) Add(Upper.FloorId);
                    }
                };
                Follow(*this,Parts);
                if (Accepted) Follow(Accepted->Grid,Accepted->Parts);
            }
        };
        for (int32 I = 0; I < Pending.Num(); ++I)
        {
            Collect(Pending[I],*this,Parts,0);
            if (Accepted) Collect(Pending[I],Accepted->Grid,Accepted->Parts,Parts.Num());
        }
    }

    bool FBuildingGrid::OccupiedAt(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, FVector Point, int32 IgnoreId)
    {
        const auto Covers = [&](const FPiece& Part)
        {
            return Part.Id != IgnoreId && Part.Fixed() && Part.Kind == EPart::Module &&
                Part.ContainsLocal(Part.Pose().InverseTransformPosition(Point));
        };
        if (!Grid || Grid->Num() != Parts.Num()) return Parts.ContainsByPredicate(Covers);
        // 单点只落在一个网格中。只问是否有实体，无需收集、去重或排序。
        if (const auto* Members = Grid->Cells.Find(GridCell(Point)))
            for (int32 I : *Members)
                if (Covers(Parts[I])) return true;
        return false;
    }

    void FBuildingGrid::Visit(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, const FBox& Region,
        TFunctionRef<void(const FPiece&)> Candidate, const FPendingParts* Accepted)
    {
        if (!Region.IsValid || (Parts.IsEmpty() && !Accepted)) return;
        if (Grid && Grid->Num() == Parts.Num())
        {
            TArray<int32,TInlineAllocator<64>> Hits;
            const auto Min = GridCell(Region.Min), Max = GridCell(Region.Max);
            const auto Collect = [&](FIntVector Cell, const TArray<int32>& Members)
            {
                // 跨格的长杆只在两段网格范围的第一个公共格加入，避免反复排序同一件。
                for (int32 I : Members)
                    if (Grid->Slots[I].Region.Min.ComponentMax(Min) == Cell) Hits.Add(I);
            };
            // 跨越大量空格的组合按已占用格筛选，无须退回遍历全部历史记录。
            const auto Span = Region.GetSize()/CellSizeCm + FVector(2.);
            if (Span.X*Span.Y*Span.Z <= Grid->Cells.Num())
                VisitCells(Min,Max,[&](FIntVector Cell)
                {
                    if (const auto* Members = Grid->Cells.Find(Cell)) Collect(Cell,*Members);
                });
            else
                for (const auto& [Cell,Members] : Grid->Cells)
                    if (Cell.ComponentMax(Min) == Cell && Cell.ComponentMin(Max) == Cell)
                        Collect(Cell,Members);
            Hits.Sort();
            for (int32 I : Hits) Candidate(Parts[I]);
        }
        else
            for (const auto& Part : Parts)
                if (Part.Fixed() && Part.Kind == EPart::Module) Candidate(Part);
        if (Accepted) Visit(&Accepted->Grid,Accepted->Parts,Region,Candidate);
    }
}
