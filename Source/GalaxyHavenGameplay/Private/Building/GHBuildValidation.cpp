#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHShapeBounds.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHPartShape.h"
#include <gametools/building/batch.hpp>
#include <gametools/destruction/stability.hpp>

namespace GH::Building::Validation
{
    namespace Batch = gametools::building;
    namespace Graph = gametools::destruction;

    struct FShape
    {
        FTransform Pose;
        TArray<Wall::FBoxPart> Boxes;
        FBox Bounds{ForceInit};

        explicit FShape(const FPiece& Part) : Pose(Part.Pose()), Boxes(Part.CollisionBoxes())
        {
            // 同一形状的实体盒共用朝向，以世界盒剔除明显不相交的构件对。
            const auto X = Pose.GetUnitAxis(EAxis::X).GetAbs();
            const auto Y = Pose.GetUnitAxis(EAxis::Y).GetAbs();
            const auto Z = Pose.GetUnitAxis(EAxis::Z).GetAbs();
            for (auto& Box : Boxes)
            {
                Box.Center = Pose.TransformPosition(Box.Center);
                const auto Radius = X * Box.Extent.X + Y * Box.Extent.Y + Z * Box.Extent.Z;
                Bounds += Box.Center - Radius;
                Bounds += Box.Center + Radius;
            }
        }
    };

    // 两个有向盒的六个面法线和九个边叉积。轴先归一化，接触容差在各方向均按厘米解释。
    static bool Overlaps(const FShape& A, const FShape& B, double Skin)
    {
        if (!A.Bounds.Intersect(B.Bounds)) return false;
        struct FAxis
        {
            FVector World;
            FVector InA;
            FVector InB;
        };
        TArray<FAxis,TInlineAllocator<15>> Axes;
        const auto Add = [&](FVector Axis)
        {
            if (!Axis.Normalize(1.e-16)) return; // 平行边不能产生分离轴
            Axes.Add(FAxis{Axis, A.Pose.InverseTransformVectorNoScale(Axis).GetAbs(),
                B.Pose.InverseTransformVectorNoScale(Axis).GetAbs()});
        };
        constexpr EAxis::Type Directions[] = {EAxis::X,EAxis::Y,EAxis::Z};
        for (auto D : Directions)
        {
            Add(A.Pose.GetUnitAxis(D));
            Add(B.Pose.GetUnitAxis(D));
        }
        for (auto X : Directions)
        for (auto Y : Directions)
            Add(A.Pose.GetUnitAxis(X).Cross(B.Pose.GetUnitAxis(Y)));

        for (const auto& X : A.Boxes)
        for (const auto& Y : B.Boxes)
        {
            const FVector Delta = X.Center - Y.Center;
            if (!Axes.ContainsByPredicate([&](const FAxis& Axis) {
                const double Radius = X.Extent.Dot(Axis.InA) + Y.Extent.Dot(Axis.InB);
                return FMath::Abs(Delta.Dot(Axis.World)) + Skin + 1.e-6 >= Radius;
            })) return true;
        }
        return false;
    }

    bool Overlaps(const FPiece& A, const FPiece& B, double Skin)
    {
        return Overlaps(FShape(A), FShape(B), Skin);
    }

    static bool NeedsClearance(const FPiece& P)
    {
        return P.Kind == EPart::Stairs || (P.Kind == EPart::Module &&
            (P.Spec.Shape == EGHShape::Step || P.Spec.Shape == EGHShape::Landing));
    }

    // 楼梯及踏步的净空超出实体。按整层保守扩张，精确通道仍由 StairClearance 判断。
    static FBox Region(const FPiece& P, const FShape& Shape)
    {
        if (!NeedsClearance(P)) return Shape.Bounds;
        return Shape.Bounds.ExpandBy(P.Kind == EPart::Stairs ? Geometry::Storey*2 : Geometry::Storey);
    }

    static FShapeBounds IndexShapes(TConstArrayView<FPiece> Parts, TArray<FShape>& Shapes, bool bClearance)
    {
        TArray<FBox> Bounds;
        Bounds.Reserve(Parts.Num());
        Shapes.Reserve(Parts.Num());
        for (const auto& P : Parts)
        {
            const auto& Shape = Shapes.Emplace_GetRef(P);
            Bounds.Add(bClearance ? Region(P,Shape) : Shape.Bounds);
        }
        return FShapeBounds(MoveTemp(Bounds));
    }

    bool ModuleOverlap(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added, double Skin)
    {
        if (Added.IsEmpty()) return false;
        TArray<FShape> Shapes;
        const auto Index = IndexShapes(Added,Shapes,false);
        FShapeBounds::FHits Hits;
        if (!Existing.IsEmpty())
        {
            for (const auto& P : Existing)
            {
                const FShape Other(P);
                Index.Find(Other.Bounds,Hits);
                for (int32 J : Hits)
                    if ((P.Kind == EPart::Module || Added[J].Kind == EPart::Module) &&
                        Overlaps(Other,Shapes[J],Skin)) return true;
            }
            return false;
        }
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            Index.Find(Index[I],Hits,I);
            for (int32 J : Hits)
                if ((Added[I].Kind == EPart::Module || Added[J].Kind == EPart::Module) &&
                    Overlaps(Shapes[I],Shapes[J],Skin)) return true;
        }
        return false;
    }

    static EPlacement CheckGeometry(TConstArrayView<FPiece> Existing, TConstArrayView<FPiece> Added,
        const FGHBuildTuning& Settings, int32& Rejected)
    {
        TArray<FShape> Shapes;
        const auto Index = IndexShapes(Added,Shapes,true);
        const bool bStairs = Added.ContainsByPredicate(NeedsClearance);
        FShapeBounds::FHits Hits;
        for (const auto& P : Existing)
        {
            if (!bStairs && !NeedsClearance(P)) continue;
            Index.Find(Region(P,FShape(P)),Hits);
            for (int32 I : Hits)
                if (!Geometry::StairClearance(P,Added[I]))
                {
                    Rejected = Added[I].Id;
                    return EPlacement::Clearance;
                }
        }
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            Rejected = Added[I].Id;
            Index.Find(Index[I],Hits,I);
            for (int32 J : Hits)
            {
                if (!Geometry::StairClearance(Added[I],Added[J])) return EPlacement::Clearance;
                if (!Geometry::AllowsSeam(Added[I], Added[J], Settings.DecorInsetCm) &&
                    Overlaps(Shapes[I], Shapes[J], Settings.ContactSkinCm)) return EPlacement::Occupied;
            }
        }
        return EPlacement::Ready;
    }

    // 配对由实际安装面决定。板底沿柱头或梁座定位，梯子从开口边接入。
    static Batch::GridPoint Contact(const FPiece& Upper, const FPiece& Lower, uint8 Foot, int32& Direction)
    {
        using namespace Geometry;
        Direction = 3;
        FVector P(0., 0., Upper.Level * Storey);
        if (Lower.Kind == EPart::Module && IsDeck(Upper.Kind))
            P = FVector(Lower.LocalCm.X,Lower.LocalCm.Y,Upper.Level * Storey + PostHeight);
        else if (Upper.Kind == EPart::Deck && Upper.LinkId)
            P = Upper.Floor.InverseTransformPosition(Lower.Pose().TransformPosition(FVector(0,0,PostHeight/2)));
        else if (Upper.Kind == EPart::Module)
        {
            verify(Module::ContactFace(Lower, Upper, P, Direction));
        }
        else if (Upper.Kind == EPart::Post)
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

    static uint64 Port(const FPiece& Upper, const FPiece& Lower, bool bBottom, uint8 Foot, const Geometry::FSlotTable& Slots)
    {
        if (Upper.Kind == EPart::Post)
        {
            if (bBottom) return Foot;
            // 旋转 180 度时 A、B 占用的两个座孔交换，孔号与单件 MatchesFoot 一致。
            return Upper.Slot * 2 + (Foot ^ (Upper.Rotation / 12)) + 16 * ((Upper.Rotation / 6) % 2);
        }
        if (bBottom && Upper.Kind == EPart::Wall) return 0;
        if (!bBottom && Lower.Kind == EPart::Wall && Upper.Kind == EPart::Beam) return 1;
        // 顶面、底面各自按对侧槽号标识，每个接点容量为一。
        const auto& Opposite = bBottom ? Lower : Upper;
        return 32 + 2 * Slots.Id(Key(Opposite)) + uint64(bBottom);
    }

    EPlacement CheckBatch(const TArray<FPiece>& Existing, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, FLoadRules Rules, int32& Rejected)
    {
        if (Added.IsEmpty()) return EPlacement::NoChange;
        const auto Space = CheckGeometry(Existing,Added,Settings,Rejected);
        if (Space != EPlacement::Ready) return Space;

        TArray<FPiece> Model = Existing;
        Model.Append(Added);
        std::vector<Batch::BatchPart> BatchParts;
        std::vector<Batch::BatchJoint> Joints;
        std::vector<Batch::Socket> World;
        std::vector<Batch::SlotId> Taken;
        std::vector<Graph::StabilityNode> Nodes;
        std::vector<Graph::StabilityEdge> Edges;
        std::vector<Graph::Anchor> Anchors;
        Geometry::FSlotTable Slots;
        FSupportIndex SupportIndex;
        for (int32 I = 0; I < Model.Num(); ++I)
        {
            const auto& P = Model[I];
            SupportIndex.Add(P,I);
            if (P.Kind != EPart::Block) Slots.Add(Key(P));
        }
        Slots.Seal();
        TSet<Geometry::FSlotKey> Occupied;
        for (const auto& P : Existing)
        {
            if (P.Kind == EPart::Block || Occupied.Contains(Key(P))) continue;
            Taken.push_back(Slots.Id(Key(P)));
            Occupied.Add(Key(P));
        }
        for (const auto& P : Added)
        {
            Rejected = P.Id;
            if (Occupied.Contains(Key(P))) return EPlacement::Occupied;
            Occupied.Add(Key(P));
            BatchParts.push_back({uint64(P.Id), {Slots.Id(Key(P))}, {}, (IsRoot(P.Kind) || P.GroundModule()) && P.Contacts != 0});
        }
        TArray<TSet<uint64>> Used;
        Used.SetNum(Existing.Num());
        for (int32 I = 0; I < Model.Num(); ++I)
        {
            const auto& Upper = Model[I];
            Nodes.push_back({uint64(Upper.Id)});
            if ((IsRoot(Upper.Kind) || Upper.GroundModule()) && Upper.Contacts) Anchors.push_back({uint64(Upper.Id), 0});
            const auto Matches = SupportIndex.Gather(Upper);
            for (int32 J : Matches)
            {
                const auto& Lower = Model[J];
                const bool bPost = Upper.Kind == EPart::Post;
                if (bPost && !Geometry::MatchesFoot(Upper, Lower, false))
                {
                    Rejected = Upper.Id;
                    return EPlacement::NeedSupport;
                }
                for (uint8 Foot = 0; Foot < (bPost ? 2 : 1); ++Foot)
                {
                    if (bPost && !Geometry::FootIntact(Upper, Lower, Foot)) continue;
                    const uint64 Id = bPost ? PostJointId(Upper, Lower, Foot) : JointId(Upper, Lower);
                    Edges.push_back({Id, uint64(Upper.Id), uint64(Lower.Id), std::nullopt, 0});
                    if (Upper.Kind == EPart::Block) continue;
                    const bool bOld = I < Existing.Num() && J < Existing.Num();
                    int32 Direction;
                    const auto Point = Contact(Upper, Lower, Foot, Direction);
                    const auto Use = Upper.Kind == EPart::Decor ? Batch::SocketUse::Decoration :
                        Upper.Kind == EPart::Stairs ? Batch::SocketUse::Attachment : Batch::SocketUse::Structural;
                    const auto Endpoint = [&](int32 Index, bool bBottom) -> Batch::BatchEndpoint
                    {
                        const auto Number = Port(Upper, Lower, bBottom, Foot, Slots);
                        const Batch::Socket Socket{{uint64(Model[Index].Id), Number}, Point, uint32(Upper.Kind),
                            bBottom ? -Direction : Direction, Use, 1, uint32(bOld)};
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
            // 新件声明的每个接头都必须唯一且真实贴合。旧件战损后按剩余连接计算。
            const bool bModule = Upper.Kind == EPart::Module;
            if (I >= Existing.Num() &&
                (bModule ? (Matches.Num() != Upper.SupportCount() || (Upper.GroundModule() && Upper.SupportCount())) :
                    (!Upper.ExtraSupports.IsEmpty() || (Upper.LinkId && Matches.Num() != 2))))
            {
                Rejected = Upper.Id;
                return EPlacement::NeedSupport;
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
        Rejected = FirstUnstable(Model,Rules);
        return Rejected ? EPlacement::Overload : EPlacement::Ready;
    }
}
