#include "Building/GHBlueprintInternal.h"
#include "Building/GHAssemblySockets.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"
#include "Building/GHPartShape.h"
#include "Building/GHModulePlacement.h"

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

    static bool Shape(const FPiece& P, bool bBridge)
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
        const int32 Slots = P.Kind == EPart::Post ? 8 : (bEdge || bBridge) ? 4 : 1;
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

    // 地面模块以整数厘米保存真实根间距，允许同向的多块落地件处在不同高度。
    static bool LocalGround(const FTransform& Base, const FTransform& Floor, FTransform& Out)
    {
        if (!Floor.IsValid() || !Floor.GetScale3D().Equals(FVector::OneVector) ||
            !Floor.GetRotation().Equals(Base.GetRotation(),.00001)) return false;
        const auto Local = Base.InverseTransformPosition(Floor.GetLocation());
        if (Local.GetAbsMax() > Pitch*(MaxDesignParts-1)+.05) return false;
        Out = FTransform(FVector(FMath::RoundToDouble(Local.X),FMath::RoundToDouble(Local.Y),
            FMath::RoundToDouble(Local.Z)));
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
        if (A.GroundModule() != B.GroundModule()) return A.GroundModule();
        const FVector X = A.Floor.GetLocation(), Y = B.Floor.GetLocation();
        if (X.IsZero() != Y.IsZero()) return X.IsZero();
        if (X.X != Y.X) return X.X < Y.X;
        if (X.Y != Y.Y) return X.Y < Y.Y;
        if (X.Z != Y.Z) return X.Z < Y.Z;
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
        P.ExtraSupports = Source.ExtraSupports;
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

    static EPlacement ValidateIndexedLayout(const FBlueprintDesign& Design, TArray<Blueprint::FMount>& Mounts)
    {
        const auto& Parts = Design.Parts;
        if (Parts.IsEmpty()) return EPlacement::Invalid;
        if (Parts.Num() > MaxDesignParts) return EPlacement::Limit;
        if (!Blueprint::ValidGroups(Design) || !Blueprint::IndexMounts(Design,Mounts)) return EPlacement::Invalid;
        TSet<FVector> Roots;
        int32 Foundations = 0;
        const bool bAttach = Parts[0].Kind != EPart::Foundation && !Parts[0].GroundModule();
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& P = Parts[I];
            const bool bBridge = P.Kind == EPart::Deck && (P.LinkId || Mounts[I].Link);
            if (P.Id != I + 1 || P.FloorId < (bAttach ? 0 : 1) || P.FloorId > P.Id ||
                P.LinkId < 0 || P.LinkId >= P.Id || (P.LinkId && (P.LinkId == P.HostId ||
                    (P.Kind != EPart::Deck && P.Kind != EPart::Module))) ||
                P.HostId < 0 || P.HostId >= P.Id ||
                !P.Floor.IsValid() || !P.Fixed() || P.Drill.Edited() || !P.Drill.Boxes.IsEmpty() || P.Body.IsValid() || P.GuideId || P.GuideAxis != INDEX_NONE ||
                !P.BrokenSupports.IsEmpty() || P.JointDamageA || P.JointDamageB || P.WallCoverCuts || !P.WallDamage.IsEmpty() ||
                P.Contacts != FPiece{}.Contacts || P.FoundationDepth != FPiece{}.FoundationDepth ||
                !Blueprint::Shape(P,bBridge)) return EPlacement::Invalid;
            if (bAttach)
            {
                if (P.FloorId || IsRoot(P.Kind) || !P.Floor.Equals(FTransform::Identity,0.) ||
                    (!P.HostId && P.Level != (P.Kind == EPart::Stairs ? -1 : 0))) return EPlacement::Invalid;
                if (bBridge)
                {
                    // 无根跨缝板按局部柱号或外接端引用柱头，落地时才恢复现场 HostId。
                    for (const int32 Id : {P.HostId,P.LinkId})
                        if (Id && (Parts[Id-1].Kind != EPart::Post || Parts[Id-1].Slot < 4))
                            return EPlacement::NeedSupport;
                    if (P.HostId && (Parts[P.HostId-1].Slot != P.Slot+4 ||
                        P.Level != Parts[P.HostId-1].Level)) return EPlacement::NeedSupport;
                }
                else if (P.HostId && P.Kind != EPart::Module && !ValidHost(P.Kind, P.Level,
                    Parts[P.HostId-1].Kind, Parts[P.HostId-1].Level)) return EPlacement::Invalid;
                continue;
            }
            if (P.GroundModule())
            {
                FTransform Local;
                const FIntVector Expected(0,0,FMath::RoundToInt(P.Extent().Z));
                if (I != Roots.Num() || P.LinkId || P.LocalCm != Expected ||
                    !Blueprint::LocalGround(FTransform::Identity,P.Floor,Local) || !P.Floor.Equals(Local,0.) ||
                    (!I && !Local.GetLocation().IsZero()))
                    return EPlacement::Invalid;
                if (Roots.Contains(Local.GetLocation())) return EPlacement::Occupied;
                Roots.Add(Local.GetLocation());
                continue;
            }
            if (P.Kind == EPart::Foundation)
            {
                if (Foundations != I) return EPlacement::Invalid;
                ++Foundations;
                FTransform Grid;
                if (I != Roots.Num() || P.Id != P.FloorId || P.HostId || P.Rotation ||
                    !Blueprint::LocalFloor(FTransform::Identity,P.Floor,Grid) || !Grid.Equals(P.Floor,0.) ||
                    (!I && !Grid.GetLocation().IsZero())) return EPlacement::Invalid;
                if (Roots.Contains(Grid.GetLocation())) return EPlacement::Occupied;
                Roots.Add(Grid.GetLocation());
                continue;
            }
            // 模板只编码根坐标，子件不得借极小的缩放或偏转让预览与读回结果分离。
            if (P.FloorId > Roots.Num() || !P.Floor.Equals(Parts[P.FloorId-1].Floor,0.)) return EPlacement::NeedFloor;
            if (P.Kind == EPart::Module)
            {
                if (!P.HostId || Parts[P.HostId-1].FloorId != P.FloorId) return EPlacement::NeedSupport;
                continue;
            }
            if (Parts[P.FloorId-1].GroundModule()) return EPlacement::NeedFloor;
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
        if (Foundations > 1)
        {
            const int32 RootCount = Roots.Num();
            for (int32 I = Foundations; I < RootCount; ++I) Roots.Remove(Parts[I].Floor.GetLocation());
            TArray<FVector> Queue{FVector::ZeroVector};
            TSet<FVector> Seen{FVector::ZeroVector};
            for (int32 I = 0; I < Queue.Num(); ++I)
            for (int32 Side = 0; Side < 4; ++Side)
            {
                const auto Next = Queue[I]+Geometry::Turn(FVector(Blueprint::Pitch,0,0),Side);
                if (!Roots.Contains(Next) || Seen.Contains(Next)) continue;
                Seen.Add(Next);
                Queue.Add(Next);
            }
            if (Seen.Num() != Foundations) return EPlacement::NeedFloor;
        }
        return EPlacement::Ready;
    }

    EPlacement Blueprint::ValidateLayout(const FBlueprintDesign& Design)
    {
        TArray<FMount> Mounts;
        return ValidateIndexedLayout(Design,Mounts);
    }

    EPlacement ValidateBlueprint(const FBlueprintDesign& Design)
    {
        TArray<Blueprint::FMount> Mounts;
        const auto Valid = ValidateIndexedLayout(Design,Mounts);
        if (Valid != EPlacement::Ready) return Valid;
        // 开放端尚未落到现场，完整承载只能在拼入真实支撑后校验。
        if (!Design.Parts[0].FloorId)
        {
            TSet<Geometry::FSlotKey> Keys;
            Keys.Reserve(Design.Parts.Num());
            TArray<int32> Frames;
            Frames.Reserve(Design.Parts.Num());
            for (const auto& P : Design.Parts)
            {
                // 不同楼面可以各有同槽标准件。拼装件坐标已在采集时统一到主端，不分槽域。
                const auto& Mount = Mounts[P.Id-1];
                const int32 Frame = P.HostId ? Frames[P.HostId-1] : (Mount.Main ? Mount.Main->Port : 1);
                Frames.Add(Frame);
                auto Key = Validation::Key(P);
                if (P.Kind != EPart::Module) Key.FloorId = Frame;
                if (P.Kind == EPart::Deck && Mount.Link) Key.Position.Y = 1;
                if (Keys.Contains(Key)) return EPlacement::Occupied;
                Keys.Add(Key);
                // 内部拼装件的面接触已可直接验证，外接端待命中实物后再复核。
                if (P.Kind != EPart::Module) continue;
                for (int32 J = 0; J < P.SupportCount(); ++J)
                {
                    const int32 Id = P.SupportAt(J);
                    if (!Id || Design.Parts[Id-1].Kind != EPart::Module) continue;
                    int32 Direction;
                    FVector Local;
                    if (!Module::ContactFace(Design.Parts[Id-1],P,Local,Direction)) return EPlacement::NeedSupport;
                }
            }
            return EPlacement::Ready;
        }
        int32 Rejected = 0;
        return Validation::CheckBatch({}, Design.Parts, FGHBuildTuning{}, 1., Rejected);
    }

    EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts, const TArray<int32>& Ids, int32 BaseId,
        FBlueprintDesign& Out, TArray<FPiece>& Built, int32* PrimaryId)
    {
        if (Ids.Num() > MaxDesignParts) return EPlacement::Limit;
        if (BaseId <= 0 || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        TMap<int32, const FPiece*> Selected;
        TMap<int32, int32> Fragments;
        Selected.Reserve(Ids.Num());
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
        // 选择完整根时优先使用有网格约束的地基，否则保留所选地面模块作为整组原点。
        if (Base->Kind != EPart::Foundation && Selected.Contains(Base->FloorId))
            Base = Selected[Base->FloorId];
        if (!Base) return EPlacement::Stale;
        if (Base->Kind != EPart::Foundation)
        {
            for (const auto& Pair : Selected)
                if (Pair.Value && Pair.Value->Kind == EPart::Foundation &&
                    (Base->Kind != EPart::Foundation || Pair.Value->Id < Base->Id)) Base = Pair.Value;
        }
        const bool bAttach = Base->Kind != EPart::Foundation && !Base->GroundModule();
        FBlueprintDesign Result;
        Result.Parts.Reserve(Ids.Num());
        int32 Primary = 0;
        int32 RemainingPaths = MaxPathEntries, RemainingSupports = MaxSupportEntries;
        for (const int32 Id : Ids)
        {
            const auto* P = Selected[Id];
            if (!P) return EPlacement::Stale;
            RemainingPaths -= P->AssemblyPath.Num();
            RemainingSupports -= P->ExtraSupports.Num();
            if (RemainingPaths < 0 || RemainingSupports < 0) return EPlacement::Limit;
            if (P->Kind == EPart::Block || P->Kind == EPart::Fence ||
                (P->Kind == EPart::Wall && Fragments.FindRef(P->OriginalId()) != 1)) return EPlacement::Invalid;
            if (!bAttach)
            {
                if (!Selected.Contains(P->FloorId)) return EPlacement::NeedFloor;
                for (int32 J = 0; J < P->SupportCount(); ++J)
                    if (const int32 Lower = P->SupportAt(J); Lower && !Selected.Contains(Lower))
                        return EPlacement::NeedSupport;
            }
            auto& Local = Result.Parts.Add_GetRef(Blueprint::GeometryOnly(*P));
            if (!bAttach)
            {
                const auto* Root = Selected[P->FloorId];
                if (!Root || !Root->Floor.Equals(P->Floor,.01)) return EPlacement::NeedFloor;
                const bool bAligned = Root->GroundModule() ?
                    Blueprint::LocalGround(Base->Floor,Root->Floor,Local.Floor) :
                    Blueprint::LocalFloor(Base->Floor,Root->Floor,Local.Floor);
                if (!bAligned) return EPlacement::Uneven;
            }
        }
        if (bAttach)
        {
            const auto Check = Blueprint::CaptureMounts(WorldParts,BaseId,Result,Primary);
            if (Check != EPlacement::Ready) return Check;
        }
        Result.Parts.Sort(Blueprint::Before);
        if (!Blueprint::OrderDependencies(Result.Parts,true)) return EPlacement::Invalid;
        TArray<FPiece> Original;
        Original.Reserve(Ids.Num());
        TMap<int32, int32> Remap;
        for (auto& P : Result.Parts)
        {
            const auto& Source = *Selected[P.Id];
            auto& Record = Original.Add_GetRef(Blueprint::GeometryOnly(Source));
            Record.AssemblyPath = Source.AssemblyPath;
            Record.FoundationDepth = Source.FoundationDepth;
            Record.bSnappedRoot = Source.bSnappedRoot;
            Record.GridCell = Source.GridCell;
            Record.GridOrigin = Source.GridOrigin;
            Remap.Add(P.Id, Original.Num());
            P.Id = Original.Num();
            P.FloorId = Remap.FindRef(Source.FloorId);
            P.HostId = Remap.FindRef(P.HostId);
            P.LinkId = Remap.FindRef(P.LinkId);
            for (int32& Lower : P.ExtraSupports) Lower = Remap.FindRef(Lower);
            if (bAttach && P.HostId && P.Kind != EPart::Module)
            {
                const auto& Parent = Result.Parts[P.HostId-1];
                P.Level = Parent.Level + int32(IsDeck(Parent.Kind)) - int32(P.Kind == EPart::Stairs);
            }
            if (P.WallId) P.WallId = P.Id;
        }
        Blueprint::RemapMounts(Result,Remap);
        if (!Blueprint::CaptureGroups(Original,Result)) return EPlacement::Limit;
        const auto Status = ValidateBlueprint(Result);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Result);
        Built = MoveTemp(Original);
        if (PrimaryId) *PrimaryId = Primary;
        return EPlacement::Ready;
    }
}
