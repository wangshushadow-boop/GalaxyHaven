#include "Building/GHBlueprintInternal.h"
#include "Building/GHAssemblyPartition.h"
#include "Building/GHAssemblySockets.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/CommandLine.h"
#endif

namespace GH::Building::Blueprint
{
    // 整批共享基准根坐标轴。先镜像局部 Y，再按网格旋转，绝不通过负缩放改变碰撞。
    void Orient(FPiece& Part, const FTransform& Base, int32 Quarters, bool bMirror)
    {
        const auto Turn = [=](FVector V)
        {
            if (bMirror) V.Y = -V.Y;
            return Geometry::Turn(V, Quarters);
        };
        Part.Floor = FTransform(Base.GetRotation(), Base.TransformPosition(Turn(Part.Floor.GetLocation())));
        if (IsRoot(Part.Kind)) return;
        if (Part.Kind == EPart::Module)
        {
            const auto Center = Turn(FVector(Part.LocalCm));
            Part.LocalCm = FIntVector(FMath::RoundToInt(Center.X),FMath::RoundToInt(Center.Y),Part.LocalCm.Z);
            int32 Angle = bMirror ? -int32(Part.Rotation) : Part.Rotation;
            if (bMirror)
            {
                switch (Part.Spec.Shape)
                {
                case EGHShape::Triangle: Angle -= 6; break;
                case EGHShape::ArcWall: case EGHShape::ArcPlate: case EGHShape::Cone:
                case EGHShape::OuterWall: case EGHShape::OuterPlate: case EGHShape::OuterCone:
                    Angle -= 6; break;
                default: break;
                }
            }
            Part.Rotation = uint8((Angle+48+6*Quarters)%24);
            return;
        }

        const int32 Side = Part.Slot % 4;
        const int32 Facing = Side * 6 + Part.Rotation;
        if (Part.Kind == EPart::Wall || Part.Kind == EPart::Beam || Part.Kind == EPart::Post || Part.LinkId)
        {
            const bool bCorner = Part.Kind == EPart::Post && Part.Slot < 4;
            const int32 Reflected = bMirror ? (bCorner ? 3 : 4) - Side : Side;
            Part.Slot = (Part.Slot >= 4 ? 4 : 0) + (Reflected + Quarters) % 4;
        }
        Part.Rotation = uint8((48 + (bMirror ? -Facing : Facing) + 6 * (Quarters - Part.Slot % 4)) % 24);
        const FVector Offset = Turn(FVector(Part.Offset.X, Part.Offset.Y, 0.));
        Part.Offset = FIntPoint(int32(Offset.X), int32(Offset.Y));
        if (bMirror && Part.Kind == EPart::Stairs) Part.bLeftStairs = !Part.bLeftStairs;
        if (bMirror && Part.Kind == EPart::Wall && !Part.Cells.IsEmpty())
        {
            for (int32 Row = 0; Row < Wall::Rows; ++Row)
                for (int32 Col = 0; Col < Wall::Columns / 2; ++Col)
                    Part.Cells.Swap(Row * Wall::Columns + Col, (Row + 1) * Wall::Columns - 1 - Col);
        }
    }

    bool SameMember(const FPiece& P, const FPiece& Old)
    {
        return P.Kind == Old.Kind && P.FloorId == Old.FloorId && P.HostId == Old.HostId &&
            P.LinkId == Old.LinkId && P.ExtraSupports == Old.ExtraSupports &&
            P.Spec == Old.Spec && P.LocalCm == Old.LocalCm &&
            P.Floor.Equals(Old.Floor, .01) && P.Level == Old.Level && P.Slot == Old.Slot &&
            P.Rotation == Old.Rotation && P.Offset == Old.Offset && P.bStone == Old.bStone &&
            P.Surface == Old.Surface && P.WallDefinitionId == Old.WallDefinitionId &&
            P.bDoorFrame == Old.bDoorFrame && P.bLeftStairs == Old.bLeftStairs &&
            (P.Cells == Old.Cells || (Wall::IsWhole(P.Cells) && Wall::IsWhole(Old.Cells)));
    }

    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        int32 Quarters, bool bMirror, const FBuildSite* Site, FConstructionPlan& Out)
    {
        Out = {};
        if (!Site && (Quarters < 0 || Quarters > 3 || !Anchor.Floor.IsValid() ||
            !Anchor.Floor.GetScale3D().Equals(FVector::OneVector))) return EPlacement::Invalid;
        const auto& Source = Site ? Site->Built : Design.Parts;
        if (Source.IsEmpty() || Source.Num() > MaxDesignParts) return EPlacement::Invalid;

        const bool bAttach = !Source[0].FloorId && !Site;
        if (bAttach && (!Anchor.Fixed() || Anchor.Id <= 0 || Anchor.FloorId <= 0)) return EPlacement::NeedFloor;
        FMountTargets Targets;
        if (bAttach)
        {
            const auto Match = Targets.Match(Parts,Design,Anchor,Quarters,bMirror);
            if (Match != EPlacement::Ready) return Match;
        }
        int32 Last = 0;
        TMap<int32, const FPiece*> Fixed;
        TMap<Geometry::FSlotKey, int32> Taken;
        TMultiMap<FInt64Vector,const FPiece*> RootCells;
        const auto Cell = [](FVector Point)
        {
            return FInt64Vector(FMath::RoundToInt64(Point.X),FMath::RoundToInt64(Point.Y),
                FMath::RoundToInt64(Point.Z));
        };
        for (const auto& P : Parts)
        {
            Last = FMath::Max(Last, P.Id);
            if (!Site || !P.Fixed() || P.Kind == EPart::Block) continue;
            Fixed.Add(P.Id, &P);
            ++Taken.FindOrAdd(Validation::Key(P));
            if (IsRoot(P.Kind)) RootCells.Add(Cell(P.Floor.GetLocation()),&P);
        }

        TMap<int32, int32> Rows;
        Rows.Reserve(Source.Num());
        Out.Built.Reserve(Source.Num());
        TArray<FPiece> Added;
        for (const auto& Saved : Source)
        {
            Out.Problem = Out.Built.Num() + 1;
            auto& P = Out.Built.Add_GetRef(GeometryOnly(Saved));
            const auto* Survivor = Fixed.FindRef(Saved.Id);
            if (Survivor) P.Id = Survivor->Id;
            else
            {
                if (Last == MAX_int32) return EPlacement::Limit;
                P.Id = ++Last;
            }
            Rows.Add(Saved.Id,Out.Built.Num()-1);
            // 无根原址的外接点必须还是原现场件；同槽新件没有原编号，不能接管。
            const auto Resolve = [&](int32 Id)
            {
                if (const auto* Local = Rows.Find(Id)) return Out.Built[*Local].Id;
                return Site && Fixed.Contains(Id) ? Id : 0;
            };
            if (bAttach)
            {
                const auto Status = Targets.Connect(Saved,Anchor,Quarters,bMirror,
                    MakeArrayView(Out.Built.GetData(),Out.Built.Num()-1),P);
                if (Status != EPlacement::Ready) return Status;
            }
            else
            {
                P.FloorId = Resolve(Saved.FloorId);
                P.HostId = Resolve(Saved.HostId);
                P.LinkId = Resolve(Saved.LinkId);
                if ((Saved.LinkId && !P.LinkId) || (Saved.HostId && !P.HostId)) return EPlacement::NeedSupport;
                for (int32& Lower : P.ExtraSupports)
                {
                    Lower = Resolve(Lower);
                    if (!Lower) return EPlacement::NeedSupport;
                }
            }
            if (!P.FloorId) return EPlacement::Invalid;
            if (P.WallId) P.WallId = P.Id;
            if (!Site)
            {
                if (!bAttach) Orient(P, Anchor.Floor, Quarters, bMirror);
                if (P.Kind == EPart::Foundation)
                {
                    const auto Local = Anchor.Floor.InverseTransformPosition(P.Floor.GetLocation());
                    const FIntPoint Step(FMath::RoundToInt(Local.X / Wall::OriginalWidth),
                        FMath::RoundToInt(Local.Y / Wall::OriginalWidth));
                    if (!Geometry::SetGrid(P, Anchor, Step)) return EPlacement::Limit;
                }
                if (!bAttach && Out.Problem == 1)
                {
                    P.FoundationDepth = Anchor.FoundationDepth;
                    P.bSnappedRoot = Anchor.bSnappedRoot;
                }
            }
            else
            {
                if (const int32* NearId = Site->BridgeSeats.Find(Out.Problem))
                {
                    // 桥的外部近端没有写在 HostId 中，不能让同槽重建的新柱接管原址。
                    const auto* Internal = Rows.Find(*NearId);
                    const auto* Near = Internal ? &Out.Built[*Internal] : Fixed.FindRef(*NearId);
                    if (!Near || Near->FloorId != P.FloorId || !Sockets::BridgeSeat(*Near,P))
                        return EPlacement::NeedSupport;
                }
                P.bSnappedRoot = Saved.bSnappedRoot;
                P.GridCell = Saved.GridCell;
                P.GridOrigin = Saved.Floor;
                P.GridOrigin.SetLocation(Saved.Floor.TransformPosition(
                    FVector(-double(P.GridCell.X), -double(P.GridCell.Y), 0.) * Wall::OriginalWidth));
                if (Survivor)
                {
                    // 比对冻结形状，承重和损伤从现场读取。即使同槽改回相同外观也不接管新编号。
                    if (!SameMember(P, *Survivor) || Taken.FindRef(Validation::Key(P)) != 1) return EPlacement::Conflict;
                    P = *Survivor;
                    P.Body.Reset();
                    continue;
                }
                if (Taken.Contains(Validation::Key(P))) return EPlacement::Conflict;
                if (IsRoot(P.Kind) && !RootCells.IsEmpty())
                {
                    // 逐厘米索引现场根，容差跨格时同时查相邻格，最终仍复核完整姿态。
                    const FVector Origin = P.Floor.GetLocation();
                    const auto Min = Cell(Origin-FVector(.01)), Max = Cell(Origin+FVector(.01));
                    for (int64 X = Min.X; X <= Max.X; ++X)
                    for (int64 Y = Min.Y; Y <= Max.Y; ++Y)
                    for (int64 Z = Min.Z; Z <= Max.Z; ++Z)
                    {
                        const FInt64Vector Key(X,Y,Z);
                        for (auto It = RootCells.CreateConstKeyIterator(Key); It; ++It)
                            if (P.Floor.Equals(It.Value()->Floor,.01)) return EPlacement::Conflict;
                    }
                }
            }
            Added.Add(P);
        }
        Out.Added = MoveTemp(Added);
        Out.Problem = 0;
        return Out.Added.IsEmpty() ? EPlacement::NoChange : EPlacement::Ready;
    }
}

namespace GH::Building
{
    int32 FConstructionCost::AddWall(const FGHWallCatalog& Catalog, const FPiece& Wall)
    {
        if (!Catalog.Version || (Version && Version != Catalog.Version) ||
            !Wall.bStone || Wall.Kind != EPart::Wall || Wall.bDoorFrame) return 0;
        const auto* Entry = Catalog.Find(Wall.WallDefinitionId);
        if (!Entry || Entry->Surface != Wall.Surface || Entry->Costs.Num() != Inventory::ResourceCount) return 0;
        auto Next = Changes;
        bool bCharged = false;
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
        {
            const int32 Amount = Entry->Costs[I];
            if (Amount < 0 || Amount > MAX_int32 + Next[I]) return 0;
            Next[I] -= Amount;
            bCharged |= Amount > 0;
        }
        if (!bCharged) return 0;
        Changes = Next;
        Version = Catalog.Version;
        return Entry->Id;
    }

    EPlacement PlanBlueprint(const UWorld& World, const FGHWallCatalog& Walls, const TArray<FPiece>& Parts,
        const FBlueprintDesign& Design, const FPiece& Anchor, int32 Quarters, bool bMirror,
        const FBuildSite* Site, FConstructionPlan& Out, TFunction<bool(const FPiece&)> Accessible)
    {
#if WITH_DEV_AUTOMATION_TESTS
        static const bool bProfile = FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintLoad"));
        static int32 Logged = 0;
        const double Start = bProfile && Logged < 32 && World.GetGameState() ? FPlatformTime::Seconds() : 0.;
#endif
        Out = {};
        if (!Site)
        {
            // 入库时在理想平地校验整图，试放只在最终位姿与当前参数上求解一次。
            const auto Valid = Blueprint::ValidateLayout(Design);
            if (Valid != EPlacement::Ready) return Valid;
        }
        const auto Expanded = Blueprint::Expand(Parts, Design, Anchor, Quarters, bMirror, Site, Out);
        if (Expanded != EPlacement::Ready) return Expanded;

        const auto Reject = [&](EPlacement Reason, int32 Id)
        {
            Out.Problem = Out.Built.IndexOfByPredicate([Id](const FPiece& P) { return P.Id == Id; }) + 1;
            Out.Added.Reset();
            return Reason;
        };
        // 上限只约束本次新增件和涉及的地基，调低上限后仍允许对大型站址做小修补。
        const int32 MaxParts = int32(GH::Debug::Read(&World, EGHParam::BlueprintMaxParts));
        const int32 MaxRoots = int32(GH::Debug::Read(&World, EGHParam::BlueprintMaxRoots));
        if (Accessible && Blueprint::NeedsPartition(Out.Built,MaxParts,MaxRoots))
        {
            const auto Result = Blueprint::SelectPartition(Out,MaxParts,MaxRoots,Accessible);
            if (Result != EPlacement::Ready) return Result;
        }
        Blueprint::ApplyGroups(Design,Site,Out);
        TSet<int32> Affected;
        int32 Foundations = 0;
        for (int32 I = 0; I < Out.Added.Num(); ++I)
        {
            const auto& P = Out.Added[I];
            Affected.Add(P.FloorId);
            if (P.Kind == EPart::Foundation) ++Foundations;
            if (I >= MaxParts || Foundations > MaxRoots) return Reject(EPlacement::Limit,P.Id);
        }
        if (!Out.Deferred) Wall::RefreshCovers(Out.Built);
        else
        {
            // 未建梁柱不得提前改变墙顶封边。
            auto Active = Out.Built.FilterByPredicate([](const FPiece& P){ return P.Id > 0; });
            Wall::RefreshCovers(Active);
            int32 I = 0;
            for (auto& P : Out.Built)
                if (P.Id > 0) P.WallCover = Active[I++].WallCover;
        }
        const auto Settings = Tuning(World);
        FConstructionCost Cost;
        int32 NewIndex = 0;
        for (int32 I = 0; I < Out.Built.Num(); ++I)
        {
            auto& P = Out.Built[I];
            if (!Out.Added.IsValidIndex(NewIndex) || Out.Added[NewIndex].Id != P.Id) continue;
            // 新址第一个根已走完整单件选位，保留选位给出的深度。其余地基不能重新抬高。
            if (Site || I > 0 || !IsRoot(P.Kind))
            {
                const auto Status = Validation::CheckSpace(World, Parts, P, Settings, Site ? P.bSnappedRoot : I > 0);
                if (Status != EPlacement::Ready) return Reject(Status, P.Id);
            }
            if (P.Kind == EPart::Module && !Cost.AddModule(P.Spec)) return Reject(EPlacement::Invalid, P.Id);
            if (P.bStone)
            {
                const int32 Id = Cost.AddWall(Walls, P);
                if (!Id) return Reject(EPlacement::Stale, P.Id);
                P.WallDefinitionId = Id;
            }
            Out.Added[NewIndex++] = P;
        }
        Load::ExpandFloors(Affected, Parts, Out.Added);
        TArray<FPiece> Existing;
        for (const auto& P : Parts)
            if (P.Fixed() && Affected.Contains(P.FloorId)) Existing.Add(P);
        int32 Rejected = 0;
        const auto Check = Validation::CheckBatch(Existing, Out.Added, Settings, LoadRules(World), Rejected);
        if (Check != EPlacement::Ready) return Reject(Check, Rejected);
        Out.Cost = Cost;
#if WITH_DEV_AUTOMATION_TESTS
        if (Start > 0.)
        {
            const double Us = (FPlatformTime::Seconds() - Start) * 1e6;
            ++Logged;
            UE_LOG(LogTemp, Display, TEXT("GHBlueprintProfile role=%s parts=%d added=%d rebuild=%d us=%.3f"),
                World.GetNetMode() == NM_DedicatedServer ? TEXT("server") : TEXT("client"),
                Out.Built.Num(), Out.Added.Num(), Site != nullptr, Us);
        }
#endif
        return EPlacement::Ready;
    }
}
