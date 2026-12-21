#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"
#include "Building/GHPartShape.h"

namespace GH::Building::Blueprint
{
    static const TArray<uint8>& Door()
    {
        static const TArray<uint8> Mask = []
        {
            TArray<uint8> Removed;
            TArray<TArray<uint8>> Pieces;
            Wall::Edit({}, FVector::ZeroVector, FVector::ZeroVector, Wall::EStroke::Cut, Removed, Pieces, Wall::EOpening::Door);
            return Pieces.Num() == 1 ? Pieces[0] : TArray<uint8>{};
        }();
        return Mask;
    }

    static bool Shape(const FPiece& P)
    {
        if (!ValidSurface(P.Surface, P.bStone) || (P.bStone ? P.WallDefinitionId <= 0 : P.WallDefinitionId != 0)) return false;
        if (P.Kind == EPart::Module)
        {
            if (!Module::Cost(P.Spec) || P.Level || P.LocalCm.GetMin() < MIN_int32+1024 ||
                P.LocalCm.GetMax() > MAX_int32-1024) return false;
        }
        else if (P.LocalCm != FIntVector::ZeroValue || P.Spec != FGHPartSpec{}) return false;
        if (P.Kind > EPart::Module || P.Kind == EPart::Fence || P.Kind == EPart::Block ||
            (P.bLeftStairs && P.Kind != EPart::Stairs) || !ValidLevel(P.Kind, P.Level) || P.Rotation >= 24) return false;
        const bool bEdge = P.Kind == EPart::Wall || P.Kind == EPart::Beam;
        const int32 Slots = P.Kind == EPart::Post ? 8 : (bEdge || (P.Kind == EPart::Deck && P.LinkId)) ? 4 : 1;
        if (P.Slot < 0 || P.Slot >= Slots || (P.Kind != EPart::Decor && P.Rotation % (bEdge ? 12 : 6))) return false;
        if (P.Kind == EPart::Decor)
        {
            constexpr int32 Max = int32(Geometry::Half - Geometry::DecorHalf);
            if (P.Offset.X < -Max || P.Offset.X > Max || P.Offset.Y < -Max || P.Offset.Y > Max) return false;
        }
        else if (P.Offset != FIntPoint::ZeroValue) return false;

        if (P.Kind != EPart::Wall) return !P.bStone && !P.bDoorFrame && !P.WallId && P.Cells.IsEmpty();
        if (P.Cells.IsEmpty()) return !P.bDoorFrame && !P.WallId;
        if (P.WallId != P.Id || !Wall::Valid(P.Cells) || !Wall::Base(P.Cells)) return false;
        // 门框可编辑，补满门洞后仍是不能承梁的木门框，须保留显式格子。
        if (P.bDoorFrame ? P.bStone : Wall::IsWhole(P.Cells)) return false;
        for (int32 I = 0; I < P.Cells.Num(); ++I)
            if (P.Cells[I] && !Wall::Original(I)) return false;
        return true;
    }

    constexpr double Pitch = 2 * Geometry::Half;

    // 允许从倾斜的世界坐标系采集。先限范围再量化，避免把错层、偏轴或远处构件拉入网格。
    static bool LocalFloor(const FTransform& Base, const FTransform& Floor, FTransform& Out)
    {
        if (!Floor.IsValid() || !Floor.GetScale3D().Equals(FVector::OneVector) ||
            !Floor.GetRotation().Equals(Base.GetRotation(), .00001)) return false;
        const FVector V = Base.InverseTransformPosition(Floor.GetLocation());
        if (V.GetAbsMax() > Pitch * (MaxDesignParts-1) + .05) return false;
        const FVector Grid(FMath::RoundToInt(V.X / Pitch) * Pitch, FMath::RoundToInt(V.Y / Pitch) * Pitch, 0.);
        if (!V.Equals(Grid, .05)) return false;
        Out = FTransform(Grid);
        return true;
    }

    static int32 Order(EPart Kind)
    {
        switch (Kind)
        {
        case EPart::Foundation: return 0;
        case EPart::Post: return 1;
        case EPart::Wall: return 2;
        case EPart::Beam: return 3;
        case EPart::Deck:
        case EPart::StairDeck: return 4;
        case EPart::Stairs: return 5;
        case EPart::Decor: return 6;
        default: return 7;
        }
    }

    static bool Before(const FPiece& A, const FPiece& B)
    {
        if (IsRoot(A.Kind) != IsRoot(B.Kind)) return IsRoot(A.Kind);
        const FVector X = A.Floor.GetLocation(), Y = B.Floor.GetLocation();
        if (X.IsZero() != Y.IsZero()) return X.IsZero();
        if (X.X != Y.X) return X.X < Y.X;
        if (X.Y != Y.Y) return X.Y < Y.Y;
        if (A.Level != B.Level) return A.Level < B.Level;
        if (A.Kind != B.Kind) return Order(A.Kind) < Order(B.Kind);
        if (A.Kind == EPart::Module)
        {
            if (A.LocalCm.Z != B.LocalCm.Z) return A.LocalCm.Z < B.LocalCm.Z;
            if (A.LocalCm.Y != B.LocalCm.Y) return A.LocalCm.Y < B.LocalCm.Y;
            if (A.LocalCm.X != B.LocalCm.X) return A.LocalCm.X < B.LocalCm.X;
            if (A.Rotation != B.Rotation) return A.Rotation < B.Rotation;
            if (A.Spec.Shape != B.Spec.Shape) return A.Spec.Shape < B.Spec.Shape;
            if (A.Spec.Material != B.Spec.Material) return A.Spec.Material < B.Spec.Material;
            return A.Spec.Finish < B.Spec.Finish;
        }
        if (A.Slot != B.Slot) return A.Slot < B.Slot;
        if (A.Offset.X != B.Offset.X) return A.Offset.X < B.Offset.X;
        return A.Offset.Y < B.Offset.Y;
    }

    // 只复制形状和安装关系。运行中的接头损伤、地基探深、组件和运动状态均不属于模板。
    FPiece GeometryOnly(const FPiece& Source)
    {
        FPiece P;
        P.Id = Source.Id;
        P.FloorId = Source.FloorId;
        P.Floor = Source.Floor;
        P.Kind = Source.Kind;
        P.Level = Source.Level;
        P.HostId = Source.HostId;
        P.LinkId = Source.LinkId;
        P.Spec = Source.Spec;
        P.LocalCm = Source.LocalCm;
        P.Rotation = Source.Rotation;
        P.Slot = Source.Slot;
        P.Offset = Source.Offset;
        P.bLeftStairs = Source.bLeftStairs;
        P.bDoorFrame = Source.bDoorFrame;
        P.bStone = Source.bStone;
        P.Surface = Source.Surface;
        P.WallDefinitionId = Source.WallDefinitionId;
        if (Source.bDoorFrame || !Wall::IsWhole(Source.Cells))
        {
            P.Cells = Source.Cells;
            P.WallId = P.Id;
        }
        return P;
    }
}

namespace GH::Building
{
    FBlueprintDesign BlueprintPreset(int32 Index)
    {
        FBlueprintDesign Result;
        if (Index < 0 || Index > 1) return Blueprint::Example(Index);
        const auto Add = [&](EPart Kind, int32 Slot = 0, int32 Host = 0) -> FPiece&
        {
            auto& Part = Result.Parts.AddDefaulted_GetRef();
            Part.Id = Result.Parts.Num();
            Part.FloorId = 1;
            Part.Kind = Kind;
            Part.Slot = Slot;
            Part.HostId = Host;
            Part.Level = Host && Kind != EPart::Stairs ? 1 : 0;
            return Part;
        };
        Add(EPart::Foundation);
        Add(EPart::Post, 0);
        if (Index == 0)
        {
            Add(EPart::Post, 2);
            Add(EPart::Deck);
            return Result;
        }
        for (int32 Slot = 1; Slot < 4; ++Slot) Add(EPart::Post, Slot);
        for (int32 Slot = 0; Slot < 2; ++Slot)
        {
            auto& WallPart = Add(EPart::Wall, Slot);
            WallPart.bStone = true;
            WallPart.WallDefinitionId = DefaultStoneWall;
        }
        auto& Door = Add(EPart::Wall, 2);
        Door.bDoorFrame = true;
        Door.WallId = Door.Id;
        Door.Cells = Blueprint::Door();
        const int32 Deck = Add(EPart::StairDeck).Id;
        Add(EPart::Stairs, 0, Deck);
        Add(EPart::Post, 0, Deck);
        Add(EPart::Post, 2, Deck);
        Add(EPart::Roof, 0, Deck);
        return Result;
    }

    EPlacement Blueprint::ValidateLayout(const FBlueprintDesign& Design)
    {
        const auto& Parts = Design.Parts;
        if (Parts.IsEmpty()) return EPlacement::Invalid;
        if (Parts.Num() > MaxDesignParts) return EPlacement::Limit;
        TArray<FVector, TInlineAllocator<4>> Roots;
        const bool bAttach = Parts[0].Kind != EPart::Foundation;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& P = Parts[I];
            if (P.Id != I + 1 || P.FloorId < (bAttach ? 0 : 1) || P.FloorId > P.Id ||
                P.LinkId < 0 || P.LinkId >= P.Id || (P.LinkId && (P.LinkId == P.HostId ||
                    (P.Kind != EPart::Deck && P.Kind != EPart::Module))) ||
                P.HostId < 0 || P.HostId >= P.Id ||
                !P.Fixed() || P.Drill.Edited() || !P.Drill.Boxes.IsEmpty() || P.Body.IsValid() || P.GuideId || P.GuideAxis != INDEX_NONE ||
                !P.BrokenSupports.IsEmpty() || P.JointDamageA || P.JointDamageB || P.WallCoverCuts || !P.WallDamage.IsEmpty() ||
                P.Contacts != FPiece{}.Contacts || P.FoundationDepth != FPiece{}.FoundationDepth ||
                !Blueprint::Shape(P)) return EPlacement::Invalid;
            if (bAttach)
            {
                if (P.FloorId || IsRoot(P.Kind) || !P.Floor.Equals(FTransform::Identity) ||
                    (P.LinkId && P.Kind != EPart::Module) ||
                    (!P.HostId && P.Level != (P.Kind == EPart::Stairs ? -1 : 0)) ||
                    (P.HostId && P.Kind != EPart::Module && !ValidHost(P.Kind, P.Level,
                        Parts[P.HostId-1].Kind, Parts[P.HostId-1].Level))) return EPlacement::Invalid;
                continue;
            }
            if (P.Kind == EPart::Foundation)
            {
                FTransform Grid;
                if (I != Roots.Num() || P.Id != P.FloorId || P.HostId || P.Rotation ||
                    !Blueprint::LocalFloor(FTransform::Identity, P.Floor, Grid) || !Grid.Equals(P.Floor) ||
                    Grid.GetLocation() != P.Floor.GetLocation() || (!I && !Grid.GetLocation().IsZero())) return EPlacement::Invalid;
                if (Roots.Contains(Grid.GetLocation())) return EPlacement::Occupied;
                Roots.Add(Grid.GetLocation());
                continue;
            }
            if (P.FloorId > Roots.Num() || !P.Floor.Equals(Parts[P.FloorId-1].Floor) ||
                P.Floor.GetLocation() != Roots[P.FloorId-1]) return EPlacement::NeedFloor;
            if (P.Kind == EPart::Module)
            {
                if (!P.HostId || Parts[P.HostId-1].FloorId != P.FloorId) return EPlacement::NeedSupport;
                continue;
            }
            if (P.Level || P.Kind == EPart::Stairs)
            {
                if (!P.HostId) return EPlacement::NeedSupport;
                const auto& Host = Parts[P.HostId-1];
                if (!ValidHost(P.Kind, P.Level, Host.Kind, Host.Level) || Host.FloorId != P.FloorId ||
                    (P.Kind == EPart::Stairs && !Host.Supports(P))) return EPlacement::NeedSupport;
            }
            else if (P.HostId) return EPlacement::Invalid;
        }
        // 检查整组选区的正交连通性，不限制包围格尺寸或形状。
        if (!Roots.IsEmpty())
        {
            TArray<int32> Queue{0};
            TSet<int32> Seen{0};
            for (int32 I = 0; I < Queue.Num(); ++I)
                for (int32 J = 1; J < Roots.Num(); ++J)
                    if (!Seen.Contains(J) && (Roots[J]-Roots[Queue[I]]).SizeSquared() == FMath::Square(Blueprint::Pitch))
                    {
                        Seen.Add(J);
                        Queue.Add(J);
                    }
            if (Seen.Num() != Roots.Num()) return EPlacement::NeedFloor;
        }
        return EPlacement::Ready;
    }

    EPlacement ValidateBlueprint(const FBlueprintDesign& Design)
    {
        const auto Valid = Blueprint::ValidateLayout(Design);
        if (Valid != EPlacement::Ready) return Valid;
        // 开放端尚未落到现场，完整承载只能在拼入真实支撑后校验。
        if (!Design.Parts[0].FloorId)
        {
            TSet<Geometry::FSlotKey> Keys;
            for (const auto& P : Design.Parts)
            {
                const auto Key = Validation::Key(P);
                if (Keys.Contains(Key)) return EPlacement::Occupied;
                Keys.Add(Key);
                // 两个内部模块之间的接触已能确定，不能把空悬的第二端伪装成有效连接。
                if (P.Kind == EPart::Module)
                    for (int32 Id : {P.HostId,P.LinkId})
                        if (Id && Design.Parts[Id-1].Kind == EPart::Module &&
                            !Module::Supports(Design.Parts[Id-1],P)) return EPlacement::NeedSupport;
            }
            return EPlacement::Ready;
        }
        int32 Rejected = 0;
        return Validation::CheckBatch({}, Design.Parts, FGHBuildTuning{}, 1., Rejected);
    }

    EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts, const TArray<int32>& Ids, int32 BaseId,
        FBlueprintDesign& Out, TArray<FPiece>& Built)
    {
        if (Ids.Num() > MaxDesignParts) return EPlacement::Limit;
        if (BaseId <= 0 || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        TMap<int32, const FPiece*> Selected;
        TMap<int32, int32> Fragments;
        for (const int32 Id : Ids)
        {
            if (Id <= 0 || Selected.Contains(Id)) return EPlacement::Invalid;
            Selected.Add(Id, nullptr);
        }
        for (const auto& P : WorldParts)
        {
            if (!P.Fixed()) continue;
            if (P.Kind == EPart::Wall) ++Fragments.FindOrAdd(P.OriginalId());
            if (auto* Found = Selected.Find(P.Id)) *Found = &P;
        }
        const auto* Base = Selected[BaseId];
        if (!Base || !Base->Floor.IsValid()) return EPlacement::NeedFloor;
        const bool bAttach = Base->Kind != EPart::Foundation;
        // 外接点取整组选区与现场之间的公共宿主。以顶件开始框选也必须得到相同的局部坐标。
        FVector Lift = FVector::ZeroVector;
        int32 BaseLevel = 0;
        if (bAttach)
        {
            int32 External = 0;
            for (const auto& Pair : Selected)
            {
                const auto* P = Pair.Value;
                if (!P) return EPlacement::Stale;
                if (IsRoot(P->Kind) || P->FloorId != Base->FloorId) return EPlacement::NeedFloor;
                if (P->Kind == EPart::Module && !P->HostId) return EPlacement::NeedSupport;
                const int32 Parent = P->HostId ? P->HostId : P->FloorId;
                if (Selected.Contains(Parent)) continue;
                // 单个安装射线只能确定一个外部承载件，不能把多个独立支点静默合并。
                if (External && External != Parent) return EPlacement::NeedSupport;
                External = Parent;
            }
            const auto* Host = WorldParts.FindByPredicate([&](const FPiece& P)
                { return P.Id == External && P.Fixed() && P.FloorId == Base->FloorId; });
            if (!Host || !External || !Host->Floor.Equals(Base->Floor,.01)) return EPlacement::NeedSupport;
            Lift = Host->Floor.InverseTransformPosition(Host->Pose().GetLocation()) + FVector(0,0,Host->Extent().Z);
            BaseLevel = Host->Level + int32(IsDeck(Host->Kind));
        }
        FBlueprintDesign Result;
        for (const int32 Id : Ids)
        {
            const auto* P = Selected[Id];
            if (!P) return EPlacement::Stale;
            if (P->Kind == EPart::Block || P->Kind == EPart::Fence ||
                (P->Kind == EPart::Wall && Fragments.FindRef(P->OriginalId()) != 1)) return EPlacement::Invalid;
            if (P->LinkId && !Selected.Contains(P->LinkId)) return EPlacement::NeedSupport;
            if (!bAttach)
            {
                if (!Selected.Contains(P->FloorId)) return EPlacement::NeedFloor;
                if (P->HostId && !Selected.Contains(P->HostId)) return EPlacement::NeedSupport;
            }
            auto& Local = Result.Parts.Add_GetRef(Blueprint::GeometryOnly(*P));
            if (!Blueprint::LocalFloor(Base->Floor, P->Floor, Local.Floor)) return EPlacement::Uneven;
            if (bAttach && Local.Kind != EPart::Module) Local.Level -= BaseLevel;
            if (bAttach && Local.Kind == EPart::Module)
            {
                const FVector Center = FVector(Local.LocalCm) - Lift;
                if (Center.GetMin() < MIN_int32+1024 || Center.GetMax() > MAX_int32-1024) return EPlacement::Limit;
                Local.LocalCm = FIntVector(FMath::RoundToInt(Center.X), FMath::RoundToInt(Center.Y), FMath::RoundToInt(Center.Z));
            }
        }
        Result.Parts.Sort(Blueprint::Before);
        // 多根桥、杆架必须在它们引用的两个端点之后写入，平局保留稳定几何顺序。
        TSet<int32> Done;
        for (int32 I = 0; I < Result.Parts.Num(); ++I)
        {
            int32 J = I;
            for (; J < Result.Parts.Num(); ++J)
            {
                const auto& Next = Result.Parts[J];
                if ((!Selected.Contains(Next.HostId) || Done.Contains(Next.HostId)) &&
                    (!Next.LinkId || Done.Contains(Next.LinkId))) break;
            }
            if (!Result.Parts.IsValidIndex(J)) return EPlacement::Invalid;
            if (J != I) Result.Parts.Swap(I,J);
            Done.Add(Result.Parts[I].Id);
        }
        TArray<FPiece> Original;
        TMap<int32, int32> Remap;
        for (auto& P : Result.Parts)
        {
            const auto& Source = *Selected[P.Id];
            auto& Record = Original.Add_GetRef(Blueprint::GeometryOnly(Source));
            Record.FoundationDepth = Source.FoundationDepth;
            Record.bSnappedRoot = Source.bSnappedRoot;
            Record.GridCell = Source.GridCell;
            Record.GridOrigin = Source.GridOrigin;
            Remap.Add(P.Id, Original.Num());
            P.Id = Original.Num();
            P.FloorId = Remap.FindRef(Source.FloorId);
            P.HostId = Remap.FindRef(Source.HostId);
            P.LinkId = Remap.FindRef(Source.LinkId);
            if (P.WallId) P.WallId = P.Id;
        }
        const auto Status = ValidateBlueprint(Result);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Result);
        Built = MoveTemp(Original);
        return EPlacement::Ready;
    }
}
