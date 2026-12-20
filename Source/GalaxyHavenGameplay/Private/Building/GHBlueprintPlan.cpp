#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/CommandLine.h"
#endif
#include <gametools/building/batch.hpp>
#include <gametools/destruction/stability.hpp>

namespace GH::Building::Blueprint
{
    namespace Batch = gametools::building;
    namespace Graph = gametools::destruction;

    static uint64 Key(const FPiece& P)
    {
        return Geometry::SlotKey(P.FloorId, P.Level, P.Kind, P.Slot, P.Offset);
    }

    // 整批共享基准根坐标轴。先镜像局部 Y，再按网格旋转，绝不通过负缩放改变碰撞。
    static void Orient(FPiece& Part, const FTransform& Base, int32 Quarters, bool bMirror)
    {
        const auto Turn = [=](FVector V)
        {
            if (bMirror) V.Y = -V.Y;
            return Geometry::Turn(V, Quarters);
        };
        Part.Floor = FTransform(Base.GetRotation(), Base.TransformPosition(Turn(Part.Floor.GetLocation())));
        if (IsRoot(Part.Kind)) return;

        const int32 Side = Part.Slot % 4;
        const int32 Facing = Side * 6 + Part.Rotation;
        if (Part.Kind == EPart::Wall || Part.Kind == EPart::Beam || Part.Kind == EPart::Post)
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
            P.Floor.Equals(Old.Floor, .01) && P.Level == Old.Level && P.Slot == Old.Slot &&
            P.Rotation == Old.Rotation && P.Offset == Old.Offset && P.bStone == Old.bStone &&
            P.Surface == Old.Surface && P.WallDefinitionId == Old.WallDefinitionId &&
            P.bDoorFrame == Old.bDoorFrame && P.bLeftStairs == Old.bLeftStairs &&
            (P.Cells == Old.Cells || (Wall::IsWhole(P.Cells) && Wall::IsWhole(Old.Cells)));
    }

    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        int32 Quarters, bool bMirror, const FBuildSite* Site, FBlueprintPlan& Out)
    {
        Out = {};
        if (!Site && (Quarters < 0 || Quarters > 3 || !Anchor.Floor.IsValid() ||
            !Anchor.Floor.GetScale3D().Equals(FVector::OneVector))) return EPlacement::Invalid;
        const auto& Source = Site ? Site->Built : Design.Parts;
        if (Source.IsEmpty() || Source.Num() > 64) return EPlacement::Invalid;

        int32 Last = 0;
        TMap<int32, const FPiece*> Fixed;
        TMap<uint64, int32> Taken;
        for (const auto& P : Parts)
        {
            Last = FMath::Max(Last, P.Id);
            if (!Site || !P.Fixed() || P.Kind == EPart::Block) continue;
            Fixed.Add(P.Id, &P);
            ++Taken.FindOrAdd(Key(P));
        }

        TMap<int32, int32> Ids;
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
            Ids.Add(Saved.Id, P.Id);
            P.FloorId = Ids.FindRef(Saved.FloorId);
            P.HostId = Ids.FindRef(Saved.HostId);
            if (P.WallId) P.WallId = P.Id;
            if (!P.FloorId || (Saved.HostId && !P.HostId)) return EPlacement::Invalid;
            if (!Site)
            {
                Orient(P, Anchor.Floor, Quarters, bMirror);
                if (Out.Problem == 1)
                {
                    P.FoundationDepth = Anchor.FoundationDepth;
                    P.bSnappedRoot = Anchor.bSnappedRoot;
                }
            }
            else
            {
                P.bSnappedRoot = Saved.bSnappedRoot;
                if (Survivor)
                {
                    // 比对冻结形状，承重和损伤从现场读取。即使同槽改回相同外观也不接管新编号。
                    if (!SameMember(P, *Survivor) || Taken.FindRef(Key(P)) != 1) return EPlacement::Conflict;
                    P = *Survivor;
                    P.Body.Reset();
                    continue;
                }
                if (Taken.Contains(Key(P))) return EPlacement::Conflict;
                if (IsRoot(P.Kind) && Parts.ContainsByPredicate([&](const FPiece& Other)
                {
                    return Other.Fixed() && IsRoot(Other.Kind) && P.Floor.Equals(Other.Floor, .01);
                })) return EPlacement::Conflict;
            }
            Added.Add(P);
        }
        Out.Added = MoveTemp(Added);
        Out.Problem = 0;
        return Out.Added.IsEmpty() ? EPlacement::NoChange : EPlacement::Ready;
    }

    struct FShape
    {
        FTransform Pose;
        TArray<Wall::FBoxPart> Boxes;

        explicit FShape(const FPiece& Part) : Pose(Part.Pose()), Boxes(Part.CollisionBoxes()) {}
    };

    // 所有候选的局部 Z 共轴。分离轴只剩公共法线与两盒各自的 X、Y。
    static bool Overlaps(const FShape& A, const FShape& B, double Skin)
    {
        const FVector Axis[] = {A.Pose.GetUnitAxis(EAxis::X), A.Pose.GetUnitAxis(EAxis::Y),
            B.Pose.GetUnitAxis(EAxis::X), B.Pose.GetUnitAxis(EAxis::Y), A.Pose.GetUnitAxis(EAxis::Z)};
        const double C = FMath::Abs(Axis[0].Dot(Axis[2])), S = FMath::Abs(Axis[0].Dot(Axis[3]));
        for (const auto& X : A.Boxes)
        for (const auto& Y : B.Boxes)
        {
            const auto D = A.Pose.TransformPosition(X.Center) - B.Pose.TransformPosition(Y.Center);
            const auto& L = X.Extent;
            const auto& R = Y.Extent;
            if (FMath::Abs(D.Dot(Axis[4])) + Skin >= L.Z + R.Z ||
                FMath::Abs(D.Dot(Axis[0])) + Skin >= L.X + C * R.X + S * R.Y ||
                FMath::Abs(D.Dot(Axis[1])) + Skin >= L.Y + C * R.Y + S * R.X ||
                FMath::Abs(D.Dot(Axis[2])) + Skin >= R.X + C * L.X + S * L.Y ||
                FMath::Abs(D.Dot(Axis[3])) + Skin >= R.Y + C * L.Y + S * L.X) continue;
            return true;
        }
        return false;
    }

    // 配对由实际安装面决定。板底沿柱头或梁座定位，梯子从开口边接入。
    static Batch::GridPoint Contact(const FPiece& Upper, const FPiece& Lower, uint8 Foot)
    {
        using namespace Geometry;
        FVector P(0., 0., Upper.Level * Storey);
        if (Upper.Kind == EPart::Post)
            P += Pin(Upper.Slot) + Turn(FVector(Foot ? PostJointOffset : -PostJointOffset, 0., 0.),
                Upper.Slot + Upper.Rotation / 6);
        else if (Upper.Kind == EPart::Wall) P += WallPin(Upper.Slot);
        else if (Upper.Kind == EPart::Beam)
        {
            P += Lower.Kind == EPart::Post ? Pin(Lower.Slot) : WallPin(Upper.Slot);
            P.Z += WallHeight;
        }
        else if (Upper.Kind == EPart::Decor) P += FVector(Upper.Offset.X, Upper.Offset.Y, 0.);
        else if (Upper.Kind == EPart::Stairs) P += Turn(FVector(Entry, 0., Storey), Upper.Rotation / 6);
        else
        {
            P += Pin(Lower.Slot + (Lower.Kind == EPart::Beam ? 4 : 0));
            P.Z += PostHeight;
        }
        return {FMath::RoundToInt64(P.X), FMath::RoundToInt64(P.Y), FMath::RoundToInt64(P.Z)};
    }

    static uint64 Port(const FPiece& Upper, const FPiece& Lower, bool bBottom, uint8 Foot)
    {
        if (Upper.Kind == EPart::Post)
        {
            if (bBottom) return Foot;
            // 旋转 180 度时 A、B 占用的两个座孔交换，孔号与单件 MatchesFoot 一致。
            return Upper.Slot * 2 + (Foot ^ (Upper.Rotation / 12)) + 16 * ((Upper.Rotation / 6) % 2);
        }
        if (bBottom && Upper.Kind == EPart::Wall) return 0;
        if (!bBottom && Lower.Kind == EPart::Wall) return 1;
        // 顶面、底面各自按对侧槽号标识，每个接点容量为一。
        const auto& Opposite = bBottom ? Lower : Upper;
        return (uint64(bBottom ? 2 : 1) << 32) | uint32(Key(Opposite));
    }

    EPlacement CheckBatch(const TArray<FPiece>& Existing, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, FLoadRules Rules, int32& Rejected)
    {
        if (Added.IsEmpty()) return EPlacement::NoChange;
        TArray<FShape> Shapes;
        Shapes.Reserve(Added.Num());
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            Rejected = Added[I].Id;
            Shapes.Emplace(Added[I]);
            for (int32 J = 0; J < I; ++J)
            {
                if (!Geometry::AllowsSeam(Added[I], Added[J], Settings.DecorInsetCm) &&
                    Overlaps(Shapes[I], Shapes[J], Settings.ContactSkinCm)) return EPlacement::Occupied;
            }
        }

        TArray<FPiece> Model = Existing;
        Model.Append(Added);
        std::vector<Batch::BatchPart> BatchParts;
        std::vector<Batch::BatchJoint> Joints;
        std::vector<Batch::Socket> World;
        std::vector<Batch::SlotId> Taken;
        std::vector<Graph::StabilityNode> Nodes;
        std::vector<Graph::StabilityEdge> Edges;
        std::vector<Graph::Anchor> Anchors;
        TSet<uint64> Occupied;
        for (const auto& P : Existing)
        {
            if (P.Kind == EPart::Block || Occupied.Contains(Key(P))) continue;
            Taken.push_back(Key(P));
            Occupied.Add(Key(P));
        }
        for (const auto& P : Added)
        {
            Rejected = P.Id;
            if (Occupied.Contains(Key(P))) return EPlacement::Occupied;
            Occupied.Add(Key(P));
            BatchParts.push_back({uint64(P.Id), {Key(P)}, {}, IsRoot(P.Kind) && P.Contacts != 0});
        }
        TArray<TSet<uint64>> Used;
        Used.SetNum(Existing.Num());
        for (int32 I = 0; I < Model.Num(); ++I)
        {
            const auto& Upper = Model[I];
            Nodes.push_back({uint64(Upper.Id)});
            if (IsRoot(Upper.Kind) && Upper.Contacts) Anchors.push_back({uint64(Upper.Id), 0});
            for (int32 J = 0; J < Model.Num(); ++J)
            {
                const auto& Lower = Model[J];
                if (!Lower.Supports(Upper)) continue;
                const bool bPost = Upper.Kind == EPart::Post;
                if (bPost && !Geometry::MatchesFoot(Upper, Lower, false))
                {
                    Rejected = Upper.Id;
                    return EPlacement::NeedSupport;
                }
                for (uint8 Foot = 0; Foot < (bPost ? 2 : 1); ++Foot)
                {
                    if (bPost && Upper.JointDamage(Foot) >= JointHealth) continue;
                    const uint64 Id = bPost ? PostJointId(Upper, Lower, Foot) : JointId(Upper, Lower);
                    Edges.push_back({Id, uint64(Upper.Id), uint64(Lower.Id), std::nullopt, 0});
                    if (Upper.Kind == EPart::Block) continue;
                    const bool bOld = I < Existing.Num() && J < Existing.Num();
                    const auto Point = Contact(Upper, Lower, Foot);
                    const auto Use = Upper.Kind == EPart::Decor ? Batch::SocketUse::Decoration :
                        Upper.Kind == EPart::Stairs ? Batch::SocketUse::Attachment : Batch::SocketUse::Structural;
                    const auto Endpoint = [&](int32 Index, bool bBottom) -> Batch::BatchEndpoint
                    {
                        const auto Number = Port(Upper, Lower, bBottom, Foot);
                        const Batch::Socket Socket{{uint64(Model[Index].Id), Number}, Point, uint32(Upper.Kind),
                            bBottom ? -3 : 3, Use, 1, uint32(bOld)};
                        if (Index < Existing.Num())
                        {
                            // 存量边只占孔，不重复提交。多片旧墙在承载面上共用一个槽。
                            if (!Used[Index].Contains(Number))
                            {
                                World.push_back(Socket);
                                Used[Index].Add(Number);
                            }
                            return {Batch::EndpointSpace::World, Socket.key};
                        }
                        BatchParts[Index - Existing.Num()].sockets.push_back(Socket);
                        return {Batch::EndpointSpace::Local, Socket.key};
                    };
                    const auto A = Endpoint(I, true);
                    const auto B = Endpoint(J, false);
                    if (!bOld) Joints.push_back({Id, A, B});
                }
            }
        }
        switch (Batch::plan_batch(BatchParts, Joints, World, Taken).status)
        {
        case Batch::BatchStatus::Success: break;
        case Batch::BatchStatus::Occupied: return EPlacement::Occupied;
        case Batch::BatchStatus::Capacity:
        case Batch::BatchStatus::Incompatible: return EPlacement::NeedSupport;
        default: return EPlacement::Invalid;
        }
        const auto Stability = Graph::analyze_stability(Nodes, Anchors, Edges);
        if (Stability.status != Graph::StabilityStatus::Success) return EPlacement::Invalid;
        if (!Stability.detached_groups.empty())
        {
            Rejected = int32(Stability.detached_groups.front().front());
            return EPlacement::NeedSupport;
        }
        for (const auto& P : Model)
        {
            if (!IsRoot(P.Kind)) continue;
            const auto Detached = DetachedGroups(Model, P.Id, {}, Rules);
            if (!Detached.IsEmpty())
            {
                Rejected = Detached[0][0];
                return EPlacement::Overload;
            }
        }
        Rejected = 0;
        return EPlacement::Ready;
    }
}

namespace GH::Building
{
    int32 FBlueprintCost::AddWall(const FGHWallCatalog& Catalog, const FPiece& Wall)
    {
        if (!Catalog.Version || (Version && Version != Catalog.Version) ||
            !Wall.bStone || Wall.Kind != EPart::Wall || Wall.bDoorFrame) return 0;
        const FGHWallDefinition* Entry = nullptr;
        if (Wall.WallDefinitionId)
            Entry = Catalog.Find(Wall.WallDefinitionId);
        else if (Wall.Surface == EGHWallSurface::Stone)
            Entry = Catalog.Find(DefaultStoneWall);
        else
        {
            // 旧蓝图仅有外观。多个配方可用同一外观，不可猜测价格。
            for (const auto& Candidate : Catalog.Entries)
                if (Candidate.Surface == Wall.Surface)
                {
                    if (Entry) return 0;
                    Entry = &Candidate;
                }
        }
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
        const FBuildSite* Site, FBlueprintPlan& Out)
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
        TSet<int32> Affected;
        for (int32 I = 0; I < Out.Added.Num(); ++I)
        {
            const auto& P = Out.Added[I];
            Affected.Add(P.FloorId);
            if (I >= MaxParts || Affected.Num() > MaxRoots) return Reject(EPlacement::Limit, P.Id);
        }
        const auto Settings = Tuning(World);
        FBlueprintCost Cost;
        int32 NewIndex = 0;
        for (int32 I = 0; I < Out.Built.Num(); ++I)
        {
            auto& P = Out.Built[I];
            if (!Out.Added.IsValidIndex(NewIndex) || Out.Added[NewIndex].Id != P.Id) continue;
            // 新址第一个根已走完整单件选位，保留选位给出的深度。其余地基不能重新抬高。
            if (Site || I > 0)
            {
                const auto Status = Blueprint::CheckSpace(World, Parts, P, Settings, Site ? P.bSnappedRoot : I > 0);
                if (Status != EPlacement::Ready) return Reject(Status, P.Id);
            }
            if (P.bStone)
            {
                const int32 Id = Cost.AddWall(Walls, P);
                if (!Id) return Reject(EPlacement::Stale, P.Id);
                P.WallDefinitionId = Id;
            }
            Out.Added[NewIndex++] = P;
        }
        TArray<FPiece> Existing;
        for (const auto& P : Parts)
            if (P.Fixed() && Affected.Contains(P.FloorId)) Existing.Add(P);
        int32 Rejected = 0;
        const auto Check = Blueprint::CheckBatch(Existing, Out.Added, Settings, LoadRules(World), Rejected);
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
