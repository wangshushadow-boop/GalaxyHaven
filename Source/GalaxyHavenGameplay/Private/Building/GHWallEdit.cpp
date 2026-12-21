#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building
{
    static bool MergeCells(const FPiece& Part, TArray<uint8>& Before, TArray<uint16>& Damage, uint64& Cuts)
    {
        if (!Part.Cells.IsEmpty() && Part.Cells.Num() != Wall::Count) return false;
        for (int32 Cell = 0; Cell < Wall::Count; ++Cell)
        {
            const uint8 Value = Part.Cells.IsEmpty() ? Wall::Original(Cell) : Part.Cells[Cell];
            if (Value > 1 || (Value && Before[Cell])) return false;
            Before[Cell] |= Value;
        }
        Cuts |= Part.WallCoverCuts;
        if (Part.WallDamage.IsEmpty()) return true;
        if (Damage.IsEmpty()) Damage.Init(0, Wall::Count);
        for (const auto& Hit : Part.WallDamage)
        {
            if (Hit.Cell >= Wall::Count || Damage[Hit.Cell] || !Hit.Damage || Hit.Damage >= Part.WallProfile().MaxHP ||
                !(Part.Cells.IsEmpty() ? Wall::Original(Hit.Cell) : Part.Cells[Hit.Cell])) return false;
            Damage[Hit.Cell] = Hit.Damage;
        }
        return true;
    }

    // 稀疏记录属于当前实心片段。切掉的格子丢弃伤痕，补回时自动满耐久。
    static void AssignDamage(FPiece& Part, const TArray<uint16>& Damage)
    {
        Part.WallDamage.Reset();
        for (int32 I = 0; I < Damage.Num(); ++I)
        {
            if (!Damage[I] || !(Part.Cells.IsEmpty() ? Wall::Original(I) : Part.Cells[I])) continue;
            auto& Hit = Part.WallDamage.AddDefaulted_GetRef();
            Hit.Cell = uint16(I);
            Hit.Damage = Damage[I];
        }
    }

    // 仅耐久变化时保留原编号、整墙表示和碰撞，不运行连通片分配。
    static void UpdateDamage(const TArray<FPiece>& Pieces, const TArray<int32>& Sources,
        const TArray<uint16>& Damage, FWallEdit& Next)
    {
        for (int32 I : Sources)
        {
            AssignDamage(Next.Pending[I], Damage);
            if (Next.Pending[I].WallDamage != Pieces[I].WallDamage) Next.Changed.Add(I);
        }
    }

    // 单墙施工和多墙爆破共用编号分配、片段归属与断边迁移。原件始终来自只读数组。
    static EPlacement SplitWall(const TArray<FPiece>& Pieces, const FPiece& Original, int32 WallId,
        const TArray<int32>& Sources, const TSet<int32>& WallParts, TArray<TArray<uint8>>& Islands,
        const TArray<uint16>& Damage, int32& LastId, FWallEdit& Next)
    {
        auto& Pending = Next.Pending;
        // 保留上扩实格被钻掉、擦除或脱离后的缺口。补回实格或失去所属顶格时清除。
        uint64 Reserved = 0;
        for (int32 Index : Sources)
        {
            const auto& Part = Pieces[Index];
            Reserved |= Part.WallCoverCuts | Wall::RealCover(Part.Cells);
            Pending[Index].bRemoved = true;
        }

        // 延伸到地基外的底格不受力。分裂时落地一侧优先继承旧 ID，同类按最小格号排序。
        Islands.StableSort([](const auto& A, const auto& B) { return Wall::Base(A) && !Wall::Base(B); });
        int32 NewTop = WallId;
        for (auto& Cells : Islands)
        {
            const int32 Match = Sources.IndexOfByPredicate([&](int32 Index)
            {
                if (!Pending[Index].bRemoved) return false;
                const auto& Old = Pieces[Index].Cells;
                for (int32 Cell = 0; Cell < Wall::Count; ++Cell)
                    if (Cells[Cell] && (Old.IsEmpty() ? Wall::Original(Cell) : Old[Cell])) return true;
                return false;
            });
            int32 Index;
            if (Match != INDEX_NONE) Index = Sources[Match];
            else
            {
                if (LastId == MAX_int32) return EPlacement::Invalid;
                Index = Pending.Add(Original);
                Pending[Index].Id = ++LastId;
                Pending[Index].Body.Reset();
                Next.Changed.Add(Index);
            }
            auto& Part = Pending[Index];
            Part.bRemoved = false;
            Part.WallId = WallId;
            Part.Cells = MoveTemp(Cells);
            Part.WallCoverCuts = Reserved ? Reserved & Wall::CuttableCover(Part.Cells) : 0;
            Part.WallCover |= Part.WallCoverCuts;
            AssignDamage(Part, Damage);
            if (Wall::Top(Part.Cells)) NewTop = Part.Id;
        }
        for (int32 Index : Sources)
            if (Pending[Index].bRemoved || Pending[Index].Cells != Pieces[Index].Cells ||
                Pending[Index].WallCoverCuts != Pieces[Index].WallCoverCuts ||
                Pending[Index].WallDamage != Pieces[Index].WallDamage)
                Next.Changed.Add(Index);

        // 断边跟随当前顶格。顶格不存在时暂记在原墙编号上。
        if (!Sources.IsEmpty())
        {
            for (int32 I = 0; I < Pending.Num(); ++I)
            {
                auto& Beam = Pending[I];
                if (!Beam.Fixed() || Beam.Kind != EPart::Beam || Beam.FloorId != Original.FloorId ||
                    Beam.HostId != Original.HostId || Beam.Slot != Original.Slot) continue;
                const int32 Removed = Beam.BrokenSupports.RemoveAll([&](int32 Id)
                {
                    return Id != NewTop && WallParts.Contains(Id);
                });
                if (!Removed) continue;
                Beam.BrokenSupports.AddUnique(NewTop);
                Next.Changed.AddUnique(I);
            }
        }
        return EPlacement::Ready;
    }

    EPlacement PlanWall(const TArray<FPiece>& Pieces, int32 TargetId, FVector From, FVector To,
        Wall::EStroke Stroke, FPiece& Preview, FWallEdit* Edit, int32 NewSlot, Wall::EOpening Opening, FLoadRules Rules)
    {
        const bool bCreate = NewSlot != INDEX_NONE;
        if (bCreate && (NewSlot < 0 || NewSlot >= 4 ||
            (Stroke != Wall::EStroke::Line && Stroke != Wall::EStroke::Fill))) return EPlacement::Invalid;
        FPiece First;
        int32 WallId = TargetId;
        // 只合并仍在原地的片段。已经掉落的材料只由动态组持有。
        TArray<int32> Sources;
        TArray<uint8> Before;
        TArray<uint16> Damage;
        uint64 Cuts = 0;
        Before.Init(0, Wall::Count);
        int32 LastId = 0;
        // 梁上的断边可能仍指向已掉落或已清理的顶片。保留同一原墙的编号集合，
        // 只有静态片段参与材料合并，原槽中后来新建的墙不继承旧断边。
        TSet<int32> WallParts;
        for (int32 I = 0; I < Pieces.Num(); ++I)
        {
            const auto& Part = Pieces[I];
            LastId = FMath::Max(LastId, Part.Id);
            if (bCreate)
            {
                if (!Part.Fixed()) continue;
                if (Part.Kind == EPart::Wall && Part.Slot == NewSlot &&
                    (Part.HostId ? Part.HostId : Part.FloorId) == TargetId) return EPlacement::Occupied;
                if (Part.Id == TargetId && (Part.Kind == EPart::Foundation || IsDeck(Part.Kind)))
                {
                    First.Kind = EPart::Wall;
                    First.Floor = Part.Floor;
                    First.FloorId = Part.FloorId;
                    First.HostId = IsDeck(Part.Kind) ? Part.Id : 0;
                    First.Level = First.HostId ? Part.Level + 1 : 0;
                    if (!ValidLevel(EPart::Wall,First.Level)) return EPlacement::Invalid;
                    First.Slot = NewSlot;
                }
                continue;
            }
            if (Part.Kind != EPart::Wall || Part.OriginalId() != WallId) continue;
            WallParts.Add(Part.Id);
            if (!Part.Fixed()) continue;
            if (!MergeCells(Part, Before, Damage, Cuts)) return EPlacement::Invalid;
            Sources.Add(I);
        }
        if (bCreate)
        {
            if (!First.FloorId) return EPlacement::NeedFloor;
            if (LastId == MAX_int32) return EPlacement::Invalid;
            WallId = First.Id = LastId + 1;
        }
        else if (Sources.IsEmpty()) return EPlacement::Miss;
        const auto& Original = bCreate ? First : Pieces[Sources[0]];
        Preview = Original;
        Preview.WallCoverCuts = Cuts;
        Preview.WallCover = Wall::CoverMask(Pieces, Preview);
        Preview.Cells.Reset();
        Preview.WallDamage.Reset();
        TArray<TArray<uint8>> Islands;
        const bool bReshape = Wall::Edit(Before, From, To, Stroke, Preview.Cells, Islands, Opening, Preview.WallCover);
        if (Stroke == Wall::EStroke::Patch && Opening == Wall::EOpening::Free && !Damage.IsEmpty() &&
            Wall::InBounds(From) && Wall::InBounds(To))
        {
            for (int32 I = 0; I < Wall::Count; ++I)
            {
                const bool bMissing = !bReshape && !Before[I] && Wall::Original(I);
                if ((!Damage[I] && !bMissing) || !Wall::InBrush(Before, Preview.WallCover, I, From, To)) continue;
                // 如补洞被拒绝，不得单独提交同一笔中的修复。
                if (!Before[I]) return EPlacement::Miss;
                if (Preview.Cells.IsEmpty()) Preview.Cells.Init(0, Wall::Count);
                Preview.Cells[I] = 1;
                Damage[I] = 0;
            }
        }
        if (!bReshape && Preview.Cells.IsEmpty()) return EPlacement::Miss;
        if (!Wall::Adds(Stroke) && !Edit) return EPlacement::Ready;
        if (bReshape && Wall::Adds(Stroke))
            for (const auto& Part : Pieces)
                if (Part.Fixed() && !Geometry::StairClearance(Preview,Part)) return EPlacement::Clearance;

        FWallEdit Next;
        Next.Pending = Pieces;
        if (!bReshape)
        {
            UpdateDamage(Pieces, Sources, Damage, Next);
            if (Edit) *Edit = MoveTemp(Next);
            return EPlacement::Ready;
        }
        const auto Result = SplitWall(Pieces, Original, WallId, Sources, WallParts, Islands, Damage, LastId, Next);
        if (Result != EPlacement::Ready) return Result;
        if (Wall::Adds(Stroke) && !DetachedGroups(Next.Pending, Original.FloorId, {}, Rules).IsEmpty())
            return EPlacement::Overload;
        if (Edit) *Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }

    // 只检查直接命中的实体，不为预览构造整份暂存场景或求解坍塌。
    bool Geometry::BlastHits(const FPiece& Part, FVector Center, double Radius)
    {
        if (!Part.Fixed() || Part.Kind == EPart::Foundation || Part.Kind == EPart::Block) return false;
        const FVector Local = Part.Pose().InverseTransformPosition(Center);
        const double Limit = Radius * Radius;
        for (const auto& Shape : Part.CollisionBoxes())
            if (FBox::BuildAABB(Shape.Center, Shape.Extent).ComputeSquaredDistanceToPoint(Local) <= Limit) return true;
        return false;
    }

    EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center, double Radius, FWallEdit& Edit, int32 OnlyWallId)
    {
        const double Limit = Radius * Radius;
        if (Center.ContainsNaN() || Radius <= 0 || !FMath::IsFinite(Limit)) return EPlacement::Invalid;

        struct FTarget
        {
            TArray<int32> Sources;
            TSet<int32> WallParts;
        };
        TMap<int32, FTarget> Walls;
        TSet<int32> Ids;
        int32 LastId = 0;
        FWallEdit Next;
        // 遍历稳定构件记录，与同一构件对应多少碰撞盒无关。先标出主动删除的整件，
        // 后续重映射墙顶接头时不再处理这批梁。
        for (int32 I = 0; I < Pieces.Num(); ++I)
        {
            const auto& Part = Pieces[I];
            if (Part.Id <= 0 || Ids.Contains(Part.Id)) return EPlacement::Invalid;
            Ids.Add(Part.Id);
            LastId = FMath::Max(LastId, Part.Id);
            if (!Part.Fixed() || Part.Kind == EPart::Foundation) continue;
            if (OnlyWallId && (Part.Kind != EPart::Wall || Part.OriginalId() != OnlyWallId)) continue;
            // 积木伤害由专用命中工具结算。旧爆破只处理原有构件。
            if (Part.Kind == EPart::Block) continue;
            if (!Part.Floor.IsValid() || Part.Kind > EPart::Module) return EPlacement::Invalid;
            const FTransform Pose = Part.Pose();
            if (Part.Kind != EPart::Wall)
            {
                if (Geometry::BlastHits(Part, Center, Radius)) Next.Changed.Add(I);
                continue;
            }
            // 按原墙可编辑包络粗筛。不逐盒收集，避免同一原墙重复切割或漏掉远端支撑。
            const FVector Local = Pose.InverseTransformPosition(Center);
            if (FMath::Abs(Local.X) > Radius + Wall::Thickness * .5 ||
                FMath::Abs(Local.Y) > Radius + Wall::Columns * Wall::CellWidth * .5 ||
                Local.Z < -Radius - Wall::OriginalRows * Wall::CellHeight * .5 ||
                Local.Z > Radius + (Wall::Rows - Wall::OriginalRows * .5) * Wall::CellHeight) continue;
            if (Part.OriginalId() <= 0 || Part.OriginalId() > Part.Id) return EPlacement::Invalid;
            auto& Target = Walls.FindOrAdd(Part.OriginalId());
            Target.Sources.Add(I);
            Target.WallParts.Add(Part.Id);
        }
        if (!Next.Changed.IsEmpty())
        {
            Next.Pending = Pieces;
            for (int32 I : Next.Changed) Next.Pending[I].bRemoved = true;
        }
        // 历史片段只用于查找梁上的断边，不把其材料带回静态墙。
        if (!Walls.IsEmpty())
            for (const auto& Part : Pieces)
                if (Part.Kind == EPart::Wall && !Part.Fixed())
                    if (auto* Target = Walls.Find(Part.OriginalId())) Target->WallParts.Add(Part.Id);

        Walls.KeySort([](int32 A, int32 B) { return A < B; });
        for (const auto& Pair : Walls)
        {
            const auto& Target = Pair.Value;
            const auto& Original = Pieces[Target.Sources[0]];
            TArray<uint8> Before;
            TArray<uint16> Damage;
            uint64 Cuts = 0;
            Before.Init(0, Wall::Count);
            for (int32 I : Target.Sources)
            {
                const auto& Part = Pieces[I];
                if (Part.Slot != Original.Slot || Part.FloorId != Original.FloorId || Part.Level != Original.Level ||
                    Part.HostId != Original.HostId || Part.Rotation != Original.Rotation ||
                    Part.bStone != Original.bStone || Part.Surface != Original.Surface ||
                    Part.WallDefinitionId != Original.WallDefinitionId ||
                    !ValidSurface(Part.Surface, Part.bStone) || !Part.Floor.Equals(Original.Floor) ||
                    !MergeCells(Part, Before, Damage, Cuts)) return EPlacement::Invalid;
            }
            TArray<TArray<uint8>> Islands;
            const FVector Local = Original.Pose().InverseTransformPosition(Center);
            bool bCut = false;
            if (!Wall::Blast(Before, Local, Radius, Original.WallProfile(), Damage, bCut, Islands, Original.WallCover | Cuts)) continue;
            if (Next.Pending.IsEmpty()) Next.Pending = Pieces;
            if (!bCut)
            {
                UpdateDamage(Pieces, Target.Sources, Damage, Next);
                continue;
            }
            const auto Result = SplitWall(Pieces, Original, Pair.Key, Target.Sources, Target.WallParts,
                Islands, Damage, LastId, Next);
            if (Result != EPlacement::Ready) return Result;
        }
        if (Next.Changed.IsEmpty()) return EPlacement::Miss;
        Next.Changed.Sort();
        Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }
}
