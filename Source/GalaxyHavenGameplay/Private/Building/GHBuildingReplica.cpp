#include "Building/GHBuildingReplica.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildGeometry.h"
#include "Misc/Crc.h"
#include "Building/GHBlockGrid.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlockReplica.h"
#include "Building/GHBlockGeometry.h"

namespace GH::Building
{
    namespace
    {
        constexpr int32 Side = Wall::ChunkSize;
        constexpr int32 BlocksPerRow = (Wall::Columns + Side - 1) / Side;
        constexpr int32 BlockCount = BlocksPerRow * ((Wall::Rows + Side - 1) / Side);
        static_assert(Side == 8 && BlockCount <= 256);

        int32 CellIndex(int32 Block, int32 Bit)
        {
            const int32 X = Block % BlocksPerRow * Side + Bit % Side;
            const int32 Y = Block / BlocksPerRow * Side + Bit / Side;
            return X < Wall::Columns && Y < Wall::Rows ? Y * Wall::Columns + X : INDEX_NONE;
        }

        uint32 ShapeCRC(const FGHPlacedPart& Part)
        {
            const int32 Owner[] = {Part.WallId, Part.Id, Part.FloorId, Part.Kind, Part.Slot, Part.GroupId, Part.bRemoved};
            const uint32 CRC = FCrc::MemCrc32(Part.Cells.GetData(), Part.Cells.Num(), FCrc::MemCrc32(Owner, sizeof(Owner)));
            return Part.WallCoverCuts ? FCrc::MemCrc32(&Part.WallCoverCuts,sizeof(uint64),CRC) : CRC;
        }

        // 第一次编辑整墙时，旧记录尚未分配格表，只有原墙的 20×13 格为实心。
        bool WasSolid(const FGHPlacedPart* Old, int32 Cell)
        {
            return Old && (Old->Cells.IsEmpty() ? Wall::Original(Cell) : Old->Cells[Cell] != 0);
        }

        bool UnpackWall(FGHPlacedPart& Part, const FGHPlacedPart* Old)
        {
            if (!Part.Cells.IsEmpty()) return false;
            if (Part.Kind == uint8(EPart::Block))
            {
                if (Part.WallId || !Part.Blocks.IsEmpty() || (Old && Old->Kind != Part.Kind)) return false;
                const TConstArrayView<uint8> Before = Old ? MakeConstArrayView(Old->Cells) : TConstArrayView<uint8>();
                if (!Block::Unpack(Before, Part.BlockWords, Part.Cells) || ShapeCRC(Part) != Part.ShapeCRC) return false;
                Part.BlockWords.Empty();
                Part.ShapeCRC = 0;
                return true;
            }
            if (!Part.BlockWords.IsEmpty()) return false;
            if (!Part.WallId) return Part.Blocks.IsEmpty() && !Part.ShapeCRC;
            if (Part.Blocks.Num() > BlockCount || (Old && Old->Kind != uint8(EPart::Wall))) return false;
            Part.Cells.SetNumUninitialized(Wall::Count);
            for (int32 I = 0; I < Wall::Count; ++I) Part.Cells[I] = WasSolid(Old, I);
            int32 Last = INDEX_NONE;
            for (const auto& Block : Part.Blocks)
            {
                if (Block.Index >= BlockCount || Block.Index <= Last) return false;
                Last = Block.Index;
                for (int32 Bit = 0; Bit < Side * Side; ++Bit)
                {
                    const int32 I = CellIndex(Block.Index, Bit);
                    const bool Value = (Block.Solid >> Bit) & 1;
                    if (I != INDEX_NONE) Part.Cells[I] = Value;
                    else if (Value) return false;
                }
            }
            if (ShapeCRC(Part) != Part.ShapeCRC) return false;
            Part.Blocks.Empty();
            Part.ShapeCRC = 0;
            return true;
        }

        bool ValidRecord(const FGHPlacedPart& Part)
        {
            if (!Blueprint::ValidPath(Part.AssemblyPath)) return false;
            if (!ValidSurface(Part.Surface, Part.bStone) ||
                (Part.bStone ? Part.WallDefinitionId <= 0 : Part.WallDefinitionId != 0)) return false;
            if (Part.bLeftStairs && Part.Kind != uint8(EPart::Stairs)) return false;
            if ((Part.bStone || Part.bDoorFrame) && (Part.Kind != uint8(EPart::Wall) ||
                (Part.bDoorFrame && (Part.bStone || !Part.WallId)))) return false;
            if (Part.JointDamageA || Part.JointDamageB)
            {
                if (Part.Kind != uint8(EPart::Post) || Part.JointDamageA > JointHealth ||
                    Part.JointDamageB > JointHealth) return false;
                if (!Part.bRemoved && !Part.GroupId && Part.JointDamageA == JointHealth &&
                    Part.JointDamageB == JointHealth) return false;
            }
            const auto Kind = EPart(Part.Kind);
            if (!Part.Drill.Valid() || (!Part.bRemoved && !Part.GroupId && Part.Drill.Edited() &&
                (Kind == EPart::Wall || Kind == EPart::Block || Part.Drill.Boxes.IsEmpty()))) return false;
            const bool bBase = IsRoot(Kind);
            const bool bGround = Kind == EPart::Module && Part.FloorId == Part.Id;
            if (bGround)
            {
                const auto* Def = Module::Find(Part.Spec.Shape);
                if (!Def || Part.HostId || Part.LinkId || Part.LocalCm != FIntVector(0,0,Def->Size.Z/2)) return false;
            }
            const bool bEdge = Kind == EPart::Wall || Kind == EPart::Beam;
            const bool bBridge = Part.LinkId && Kind == EPart::Deck;
            if (Part.LinkId < 0 || Part.LinkId >= Part.Id || (Part.LinkId && !bBridge && Kind != EPart::Module)) return false;
            if (!Part.ExtraSupports.IsEmpty())
            {
                if (Kind != EPart::Module || bGround || !Part.LinkId) return false;
                TSet<int32> Used{Part.HostId,Part.LinkId};
                for (const int32 Lower : Part.ExtraSupports)
                {
                    if (Lower <= 0 || Lower >= Part.Id || Used.Contains(Lower)) return false;
                    Used.Add(Lower);
                }
            }
            if (Kind == EPart::Module)
            {
                if (Part.HostId && Part.HostId == Part.LinkId) return false;
                if (!Module::Cost(Part.Spec) || Part.Level || Part.LocalCm.GetMin() < MIN_int32+1024 ||
                    Part.LocalCm.GetMax() > MAX_int32-1024) return false;
            }
            else if (Part.Spec != FGHPartSpec{} || Part.LocalCm != FIntVector::ZeroValue) return false;
            const int32 Slots = Kind == EPart::Post ? 8 : (bEdge || bBridge ? 4 : 1);
            if (Kind > EPart::Module || Part.Slot >= Slots || !ValidLevel(Kind, Part.Level) ||
                !Part.Floor.GetScale3D().Equals(FVector::OneVector) || Part.Rotation >= 24) return false;
            if (Part.Level || Kind == EPart::Stairs || (Kind == EPart::Module && !bGround))
            {
                if (Part.HostId <= 0 || Part.HostId >= Part.Id) return false;
            }
            else if (Part.HostId) return false;
            if (Kind == EPart::Decor)
            {
                constexpr double Limit = Geometry::Half - Geometry::DecorHalf;
                if (Part.Offset.X < -Limit || Part.Offset.X > Limit || Part.Offset.Y < -Limit || Part.Offset.Y > Limit)
                    return false;
            }
            else if (Part.Offset != FIntPoint::ZeroValue || Part.Rotation % (bEdge ? 12 : 6) ||
                ((bBase || Kind == EPart::Block) && Part.Rotation)) return false;
            if (Part.Kind == uint8(EPart::Block))
            {
                if (Part.WallId ||
                    (Part.bRemoved ? !Part.Cells.IsEmpty() : !Block::Valid(Part.Cells))) return false;
            }
            else if (Part.WallId || !Part.Cells.IsEmpty())
            {
                if (Part.Kind != uint8(EPart::Wall) || Part.WallId <= 0 || Part.WallId > Part.Id ||
                    Part.Cells.IsEmpty() || !Wall::Valid(Part.Cells)) return false;
            }
            if (Part.WallCoverCuts && (Kind != EPart::Wall || !Part.WallId ||
                (Part.WallCoverCuts & ~Wall::CuttableCover(Part.Cells)))) return false;
            if (!Part.WallDamage.IsEmpty())
            {
                if (Kind != EPart::Wall || Part.WallDamage.Num() > Wall::Count) return false;
                const auto& Profile = WallMaterial(Part.bStone ? Part.Surface : EGHWallSurface::Wood);
                int32 Last = INDEX_NONE;
                for (const auto& Hit : Part.WallDamage)
                {
                    if (Hit.Cell <= Last || Hit.Cell >= Wall::Count || !WasSolid(&Part, Hit.Cell) ||
                        !Hit.Damage || Hit.Damage >= Profile.MaxHP) return false;
                    Last = Hit.Cell;
                }
            }
            return Part.Id > 0 && Part.FloorId > 0 && (!bBase || Part.FloorId == Part.Id) &&
                Part.GroupId >= 0 && Part.GroupId <= Part.Id && !(Part.bRemoved && Part.GroupId) &&
                Part.Contacts <= 0x1ff && Part.Floor.IsValid() && FMath::IsFinite(Part.FoundationDepth) &&
                (bBase ? Part.FoundationDepth > 0 : Part.FoundationDepth >= 0);
        }

        bool ValidTransition(const FGHPlacedPart& Old, const FGHPlacedPart& Part)
        {
            // 编号在同一场景内不复用。整墙首次编辑时可成为自己的原墙，后续不再改归属。
            if (Part.Revision < Old.Revision || Part.FloorId != Old.FloorId || Part.Kind != Old.Kind ||
                Part.bLeftStairs != Old.bLeftStairs || Part.bStone != Old.bStone || Part.bDoorFrame != Old.bDoorFrame ||
                Part.Surface != Old.Surface || Part.WallDefinitionId != Old.WallDefinitionId ||
                ((Old.bRemoved || Old.GroupId) && Part.Spec.Material != Old.Spec.Material) ||
                Part.LinkId != Old.LinkId || Part.ExtraSupports != Old.ExtraSupports || Part.LocalCm != Old.LocalCm || Part.Spec.Shape != Old.Spec.Shape || Part.Spec.Finish != Old.Spec.Finish ||
                Part.Slot != Old.Slot || Part.Level != Old.Level || Part.HostId != Old.HostId ||
                Part.Rotation != Old.Rotation || Part.Offset != Old.Offset || Part.GridCell != Old.GridCell ||
                !Part.Floor.Equals(Old.Floor) || Part.FoundationDepth != Old.FoundationDepth ||
                (Part.WallId != Old.WallId && (Old.WallId || Part.WallId != Part.Id)) ||
                Part.JointDamageA < Old.JointDamageA || Part.JointDamageB < Old.JointDamageB ||
                (Old.bRemoved && !Part.bRemoved) ||
                (Old.GroupId && !Part.bRemoved && Part.GroupId != Old.GroupId)) return false;

            // 快照中未变更的记录保留原版本，不能用同一版本改写材料或接头。
            return Part.Revision != Old.Revision || (Part.Spec.Material == Old.Spec.Material && Part.bRemoved == Old.bRemoved &&
                Part.GroupId == Old.GroupId && Part.WallId == Old.WallId && Part.Contacts == Old.Contacts &&
                Part.JointDamageA == Old.JointDamageA && Part.JointDamageB == Old.JointDamageB &&
                Part.Cells == Old.Cells && Part.WallCoverCuts == Old.WallCoverCuts &&
                Part.WallDamage == Old.WallDamage && Part.Drill == Old.Drill &&
                Part.AssemblyPath == Old.AssemblyPath && Part.BrokenSupports == Old.BrokenSupports);
        }

        // 主宿主退役不改原有的安装编号。只有真实的第二接点仍能传力，模块才可留在静态场景。
        bool HasModuleSupport(const FGHPlacedPart& Part, const FGHPlacedPart& Support)
        {
            if (Support.bRemoved || Support.GroupId || Part.BrokenSupports.Contains(Support.Id)) return false;

            FPiece Lower;
            Lower.Id = Support.Id;
            Lower.Kind = EPart(Support.Kind);
            Lower.Floor = Support.Floor;
            Lower.FloorId = Support.FloorId;
            Lower.HostId = Support.HostId;
            Lower.Drill = Support.Drill;
            Lower.WallCoverCuts = Support.WallCoverCuts;
            Lower.Cells = Support.Cells;
            Lower.bDoorFrame = Support.bDoorFrame;
            Lower.Level = Support.Level;
            Lower.Slot = Support.Slot;
            Lower.Rotation = Support.Rotation;
            Lower.Spec = Support.Spec;
            Lower.LocalCm = Support.LocalCm;
            Lower.LinkId = Support.LinkId;
            Lower.FoundationDepth = Support.FoundationDepth;
            FPiece Upper;
            Upper.Kind = EPart::Module;
            Upper.Id = Part.Id;
            Upper.HostId = Part.HostId;
            Upper.LinkId = Part.LinkId;
            Upper.ExtraSupports = Part.ExtraSupports;
            Upper.Floor = Part.Floor;
            Upper.Spec = Part.Spec;
            Upper.LocalCm = Part.LocalCm;
            Upper.Rotation = Part.Rotation;
            Upper.Drill = Part.Drill;
            return Lower.Supports(Upper);
        }

        bool ValidReferences(const TArray<FGHPlacedPart>& Parts, const TMap<int32, int32>& Indices)
        {
            TSet<Geometry::FSlotKey> Occupied;
            TMap<int32,TSet<int64>> BlockMasks;
            // 按根预索引实际承载面，避免每个积木片都重扫整栋楼。开口和钻孔处仍由 TouchBase 复核。
            TMap<int32,TArray<FPiece>> BlockBases;
            for (const auto& P : Parts)
                if (EPart(P.Kind) == EPart::Block && !P.bRemoved && !P.GroupId)
                    BlockBases.FindOrAdd(P.FloorId);
            if (!BlockBases.IsEmpty())
            {
                for (const auto& Candidate : Parts)
                {
                    const auto Type = EPart(Candidate.Kind);
                    if (Candidate.bRemoved || Candidate.GroupId || (Type != EPart::Foundation && !IsDeck(Type))) continue;
                    auto* Surfaces = BlockBases.Find(Candidate.FloorId);
                    if (!Surfaces) continue;
                    auto& P = Surfaces->AddDefaulted_GetRef();
                    P.Kind = Type;
                    P.Level = Candidate.Level;
                    P.Rotation = Candidate.Rotation;
                    P.FoundationDepth = Candidate.FoundationDepth;
                    P.Drill = Candidate.Drill;
                }
            }
            TMap<Geometry::FSlotKey, int32> Walls;
            TMap<int32, TArray<uint8>> Masks;
            for (const auto& Part : Parts)
            {
                const auto* Base = Indices.Find(Part.FloorId);
                const auto Kind = EPart(Part.Kind);
                const bool bFixed = !Part.bRemoved && !Part.GroupId;
                const auto RootKind = Kind == EPart::Fence ? EPart::Fence : EPart::Foundation;
                if (!Base) return false;
                const auto& BasePart = Parts[*Base];
                const bool bGroundRoot = Kind == EPart::Module && EPart(BasePart.Kind) == EPart::Module &&
                    BasePart.FloorId == BasePart.Id && !BasePart.HostId;
                if ((!bGroundRoot && EPart(BasePart.Kind) != RootKind) ||
                    !Parts[*Base].Floor.Equals(Part.Floor)) return false;
                const FGHPlacedPart* Surface = &Parts[*Base];
                const auto* Link = Part.LinkId ? Indices.Find(Part.LinkId) : nullptr;
                if (Part.LinkId && !Link) return false;
                for (const int32 Id : Part.ExtraSupports)
                    if (!Indices.Contains(Id)) return false;
                const auto HasAlternate = [&]()
                {
                    if (Link && HasModuleSupport(Part,Parts[*Link])) return true;
                    for (const int32 Id : Part.ExtraSupports)
                        if (HasModuleSupport(Part,Parts[Indices.FindChecked(Id)])) return true;
                    return false;
                };
                if (Part.HostId)
                {
                    const auto* Host = Indices.Find(Part.HostId);
                    if (!Host) return false;
                    const auto& Plate = Parts[*Host];
                    Surface = &Plate;
                    if ((Kind != EPart::Module && (Plate.LinkId || !ValidHost(Kind, Part.Level, EPart(Plate.Kind), Plate.Level))) || Plate.FloorId != Part.FloorId ||
                        (bFixed && (Plate.bRemoved || Plate.GroupId) &&
                            (Kind != EPart::Module || !HasAlternate())) ||
                        (Kind == EPart::Stairs && (Plate.Kind != uint8(EPart::StairDeck) ||
                            Part.Rotation != Plate.Rotation))) return false;
                }
                if (Kind == EPart::Decor && !Geometry::FitsDecor(Part.Offset, Part.Rotation,
                    EPart(Surface->Kind), Surface->Rotation)) return false;
                if (Kind == EPart::Post && bFixed &&
                    Part.BrokenSupports.Contains(Part.HostId ? Part.HostId : Part.FloorId)) return false;
                if (Part.Kind == uint8(EPart::Block))
                {
                    if (!Part.bRemoved && !Part.GroupId)
                    {
                        auto& Seen = BlockMasks.FindOrAdd(Part.FloorId);
                        const auto& Supports = BlockBases.FindChecked(Part.FloorId);
                        bool bOnBase = false;
                        // 已提交的不同静态片既不能重叠，也不能共面相邻。
                        for (int32 I = 0; I < Part.Cells.Num(); I += Block::Stride)
                        {
                            const int64 K = Block::KeyAt(Part.Cells,I);
                            const FIntVector Cell = Block::Coord(K);
                            if (!bOnBase && Cell.Y % Block::Side == 0)
                                bOnBase = Supports.ContainsByPredicate([&](const FPiece& P) { return Block::TouchBase(P,Cell); });
                            if (Seen.Contains(K)) return false;
                            for (int32 Axis = 0; Axis < 3; ++Axis)
                            for (int32 Sign : {-1,1})
                            {
                                auto Neighbor = Cell;
                                Neighbor[Axis] += Sign;
                                if (Block::Contains(Neighbor) && Seen.Contains(Block::Index(Neighbor))) return false;
                            }
                        }
                        if (!bOnBase) return false;
                        for (int32 I = 0; I < Part.Cells.Num(); I += Block::Stride) Seen.Add(Block::KeyAt(Part.Cells,I));
                    }
                }
                if (Part.WallId)
                {
                    const auto* Root = Indices.Find(Part.WallId);
                    if (!Root || Parts[*Root].WallId != Part.WallId || Parts[*Root].Slot != Part.Slot ||
                        Parts[*Root].FloorId != Part.FloorId || Parts[*Root].Level != Part.Level || Parts[*Root].HostId != Part.HostId ||
                        Parts[*Root].bStone != Part.bStone || Parts[*Root].bDoorFrame != Part.bDoorFrame ||
                        Parts[*Root].Surface != Part.Surface || Parts[*Root].WallDefinitionId != Part.WallDefinitionId ||
                        Parts[*Root].Rotation != Part.Rotation) return false;
                }
                if (Part.GroupId)
                {
                    // 组号由最小成员 ID 定义，整组成员必须引用同一个原地基。
                    const auto* First = Indices.Find(Part.GroupId);
                    if (!First || Parts[*First].GroupId != Part.GroupId)
                        return false;
                }
                else if (!Part.bRemoved)
                {
                    // 跨根拼装件仍沿用原坐标系。失去该根时沿编号递减的接头检查，
                    // 每个保留件都必须有至少一处真实接触，不能只因旧坐标系还在就悬空。
                    if ((BasePart.bRemoved || BasePart.GroupId) &&
                        (Kind != EPart::Module ||
                            (!HasModuleSupport(Part,*Surface) && (!HasAlternate()))))
                        return false;
                    // 顶面共用一个位置。自由摆件按面内厘米坐标占位，分片墙仍按原墙共享。
                    const auto Slot = Geometry::SlotKey(Part.FloorId, Part.Level, Kind, Part.Slot, Part.Offset, Part.LinkId, Part.LocalCm, Part.Rotation);
                    if (Part.Kind != uint8(EPart::Block) && Occupied.Contains(Slot) && (!Part.WallId || Walls.FindRef(Slot) != Part.WallId)) return false;
                    Occupied.Add(Slot);
                    if (Part.WallId)
                    {
                        // 只有同一原墙的互不接触的静态分片可以共享整墙槽。
                        Walls.Add(Slot, Part.WallId);
                        auto& Mask = Masks.FindOrAdd(Part.WallId);
                        if (Mask.IsEmpty()) Mask.Init(0, Wall::Count);
                        for (int32 I = 0; I < Wall::Count; ++I)
                        {
                            if (!Part.Cells[I]) continue;
                            if (Mask[I] || (I % Wall::Columns && Mask[I-1]) ||
                                (I % Wall::Columns < Wall::Columns-1 && Mask[I+1]) ||
                                (I >= Wall::Columns && Mask[I-Wall::Columns]) ||
                                (I + Wall::Columns < Wall::Count && Mask[I+Wall::Columns])) return false;
                        }
                        for (int32 I = 0; I < Wall::Count; ++I) Mask[I] |= Part.Cells[I];
                    }
                }

                // 已拆除的下层件仍可被历史断边引用，不能据此重新建立接头。
                TSet<int32> Broken;
                for (int32 Lower : Part.BrokenSupports)
                {
                    const auto* Support = Indices.Find(Lower);
                    if (!Support || Lower == Part.Id || (Parts[*Support].FloorId != Part.FloorId && Lower != Part.LinkId && !Part.ExtraSupports.Contains(Lower)) ||
                        Broken.Contains(Lower)) return false;
                    Broken.Add(Lower);
                }
            }
            return true;
        }
    }

    void PackWall(FGHPlacedPart& Wire, const FGHPlacedPart* Previous)
    {
        if (Wire.Kind == uint8(EPart::Block))
        {
            Wire.ShapeCRC = ShapeCRC(Wire);
            const TConstArrayView<uint8> Before = Previous ? MakeConstArrayView(Previous->Cells) : TConstArrayView<uint8>();
            Block::Pack(Before, Wire.Cells, Wire.BlockWords);
            Wire.Cells.Empty();
            return;
        }
        if (!Wire.WallId) return;
        check(Wire.Cells.Num() == Wall::Count && Wire.Blocks.IsEmpty());
        Wire.ShapeCRC = ShapeCRC(Wire);
        for (int32 Block = 0; Block < BlockCount; ++Block)
        {
            uint64 Solid = 0;
            bool bChanged = false;
            for (int32 Bit = 0; Bit < Side * Side; ++Bit)
            {
                const int32 I = CellIndex(Block, Bit);
                if (I == INDEX_NONE) continue;
                if (Wire.Cells[I]) Solid |= uint64(1) << Bit;
                bChanged |= (Wire.Cells[I] != 0) != WasSolid(Previous, I);
            }
            if (!bChanged) continue;
            auto& Value = Wire.Blocks.AddDefaulted_GetRef();
            Value.Index = uint8(Block);
            Value.Solid = Solid;
        }
        Wire.Cells.Empty();
    }

    EApply ApplyRecords(TArray<FGHPlacedPart>& Current, int32& CurrentRevision, int32 BaseRevision,
        int32 Revision, TConstArrayView<FGHPlacedPart> Records)
    {
        if (Revision < 0) return EApply::NeedSnapshot;
        if (Revision <= CurrentRevision) return EApply::Ignored;
        const bool bSnapshot = BaseRevision == INDEX_NONE;
        if (!bSnapshot && (BaseRevision != CurrentRevision || BaseRevision != Revision - 1 || Records.IsEmpty()))
            return EApply::NeedSnapshot;

        TArray<FGHPlacedPart> Next;
        if (!bSnapshot) Next = Current;
        TMap<int32, int32> Indices;
        Indices.Reserve(Next.Num() + Records.Num());
        for (int32 I = 0; I < Next.Num(); ++I) Indices.Add(Next[I].Id, I);
        for (auto Part : Records)
        {
            const auto* Index = Indices.Find(Part.Id);
            if (!UnpackWall(Part, Index ? &Next[*Index] : nullptr) || !ValidRecord(Part) ||
                Part.Revision <= 0 || Part.Revision > Revision ||
                (!bSnapshot && Part.Revision != Revision)) return EApply::NeedSnapshot;
            if (Index)
            {
                // 快照内重复 ID、同一增量重复写入或复用已删除 ID 都是无效消息。
                auto& Old = Next[*Index];
                if (bSnapshot || Old.Revision == Revision || !ValidTransition(Old, Part))
                    return EApply::NeedSnapshot;
                Old = MoveTemp(Part);
            }
            else
            {
                const int32 Id = Part.Id;
                Indices.Add(Id, Next.Add(MoveTemp(Part)));
            }
        }

        if (bSnapshot)
        {
            // 全量快照保留已删除的记录，不能通过先省略再添加来复用旧编号。
            for (const auto& Old : Current)
            {
                const auto* Index = Indices.Find(Old.Id);
                if (!Index || !ValidTransition(Old, Next[*Index])) return EApply::NeedSnapshot;
            }
        }

        // 地基和组内其他成员可以晚于引用方出现。整批合并后再检查，最后一起提交。
        if (!ValidReferences(Next, Indices)) return EApply::NeedSnapshot;
        Next.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
        Current = MoveTemp(Next);
        CurrentRevision = Revision;
        return EApply::Applied;
    }
}
