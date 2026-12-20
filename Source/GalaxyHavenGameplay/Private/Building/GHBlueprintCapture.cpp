#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"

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
        if (!ValidSurface(P.Surface, P.bStone) || P.WallDefinitionId < 0 || (!P.bStone && P.WallDefinitionId)) return false;
        if (P.Kind > EPart::Decor || P.Kind == EPart::Fence || P.Kind == EPart::Block ||
            (P.bLeftStairs && P.Kind != EPart::Stairs) || P.Level > 1 || P.Rotation >= 24 ||
            (P.Level && (IsRoot(P.Kind) || IsDeck(P.Kind) || P.Kind == EPart::Stairs))) return false;
        const bool bEdge = P.Kind == EPart::Wall || P.Kind == EPart::Beam;
        const int32 Slots = P.Kind == EPart::Post ? 8 : bEdge ? 4 : 1;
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
        if (V.GetAbsMax() > Pitch + .05) return false;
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
        if (Index < 0 || Index > 1) return Result;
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
        if (Parts.Num() > 64) return EPlacement::Limit;
        TArray<FVector, TInlineAllocator<4>> Roots;
        FVector Min = FVector::ZeroVector, Max = FVector::ZeroVector;
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& P = Parts[I];
            if (P.Id != I + 1 || P.FloorId < 1 || P.FloorId > P.Id || P.HostId < 0 || P.HostId >= P.Id ||
                !P.Fixed() || P.Body.IsValid() || P.GuideId || P.GuideAxis != INDEX_NONE ||
                !P.BrokenSupports.IsEmpty() || P.JointDamageA || P.JointDamageB || !P.WallDamage.IsEmpty() ||
                P.Contacts != FPiece{}.Contacts || P.FoundationDepth != FPiece{}.FoundationDepth ||
                !Blueprint::Shape(P)) return EPlacement::Invalid;
            if (P.Kind == EPart::Foundation)
            {
                FTransform Grid;
                if (I != Roots.Num() || P.Id != P.FloorId || P.HostId || P.Rotation ||
                    !Blueprint::LocalFloor(FTransform::Identity, P.Floor, Grid) || !Grid.Equals(P.Floor) ||
                    Grid.GetLocation() != P.Floor.GetLocation() || (!I && !Grid.GetLocation().IsZero())) return EPlacement::Invalid;
                if (Roots.Num() >= 4) return EPlacement::Limit;
                if (Roots.Contains(Grid.GetLocation())) return EPlacement::Occupied;
                Roots.Add(Grid.GetLocation());
                Min = Min.ComponentMin(Grid.GetLocation());
                Max = Max.ComponentMax(Grid.GetLocation());
                if ((Max - Min).GetAbsMax() > Blueprint::Pitch) return EPlacement::Limit;
                continue;
            }
            if (P.FloorId > Roots.Num() || !P.Floor.Equals(Parts[P.FloorId-1].Floor) ||
                P.Floor.GetLocation() != Roots[P.FloorId-1]) return EPlacement::NeedFloor;
            if (P.Level || P.Kind == EPart::Stairs)
            {
                if (!P.HostId) return EPlacement::NeedSupport;
                const auto& Host = Parts[P.HostId-1];
                if (!IsDeck(Host.Kind) || Host.FloorId != P.FloorId ||
                    (P.Kind == EPart::Stairs && !Host.Supports(P))) return EPlacement::NeedSupport;
            }
            else if (P.HostId) return EPlacement::Invalid;
        }
        // 在 2×2 网格内只有两根对角地基会形成不连通选区。
        if (Roots.Num() == 2 && Roots[1].SizeSquared() > FMath::Square(Blueprint::Pitch)) return EPlacement::NeedFloor;
        return EPlacement::Ready;
    }

    EPlacement ValidateBlueprint(const FBlueprintDesign& Design)
    {
        const auto Valid = Blueprint::ValidateLayout(Design);
        if (Valid != EPlacement::Ready) return Valid;
        int32 Rejected = 0;
        return Blueprint::CheckBatch({}, Design.Parts, FGHBuildTuning{}, 1., Rejected);
    }

    EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts, const TArray<int32>& Ids, int32 BaseId,
        FBlueprintDesign& Out, TArray<FPiece>& Built)
    {
        if (Ids.Num() > 64) return EPlacement::Limit;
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
        if (!Base || Base->Kind != EPart::Foundation || !Base->Floor.IsValid()) return EPlacement::NeedFloor;
        FBlueprintDesign Result;
        for (const int32 Id : Ids)
        {
            const auto* P = Selected[Id];
            if (!P) return EPlacement::Stale;
            if (P->Kind == EPart::Block || P->Kind == EPart::Fence ||
                (P->Kind == EPart::Wall && Fragments.FindRef(P->OriginalId()) != 1)) return EPlacement::Invalid;
            if (!Selected.Contains(P->FloorId)) return EPlacement::NeedFloor;
            if (P->HostId && !Selected.Contains(P->HostId)) return EPlacement::NeedSupport;
            auto& Local = Result.Parts.Add_GetRef(Blueprint::GeometryOnly(*P));
            if (!Blueprint::LocalFloor(Base->Floor, P->Floor, Local.Floor)) return EPlacement::Uneven;
        }
        Result.Parts.Sort(Blueprint::Before);
        TArray<FPiece> Original;
        TMap<int32, int32> Remap;
        for (auto& P : Result.Parts)
        {
            const auto& Source = *Selected[P.Id];
            auto& Record = Original.Add_GetRef(Blueprint::GeometryOnly(Source));
            Record.FoundationDepth = Source.FoundationDepth;
            Record.bSnappedRoot = Source.bSnappedRoot;
            Remap.Add(P.Id, Original.Num());
            P.Id = Original.Num();
            P.FloorId = Remap.FindRef(Source.FloorId);
            P.HostId = Remap.FindRef(Source.HostId);
            if (P.WallId) P.WallId = P.Id;
        }
        const auto Status = ValidateBlueprint(Result);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Result);
        Built = MoveTemp(Original);
        return EPlacement::Ready;
    }
}
