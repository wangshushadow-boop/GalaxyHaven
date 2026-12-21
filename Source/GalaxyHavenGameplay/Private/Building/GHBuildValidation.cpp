#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingLoad.h"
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
            verify(Module::Contact(Lower, Upper, P, Direction));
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
        TArray<FShape> Shapes;
        Shapes.Reserve(Added.Num());
        for (int32 I = 0; I < Added.Num(); ++I)
        {
            Rejected = Added[I].Id;
            for (const auto& Previous : Existing)
                if (!Geometry::StairClearance(Previous,Added[I])) return EPlacement::Clearance;
            Shapes.Emplace(Added[I]);
            for (int32 J = 0; J < I; ++J)
            {
                if (!Geometry::StairClearance(Added[I],Added[J])) return EPlacement::Clearance;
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
        Geometry::FSlotTable Slots;
        for (const auto& P : Model)
            if (P.Kind != EPart::Block) Slots.Add(Key(P));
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
            BatchParts.push_back({uint64(P.Id), {Slots.Id(Key(P))}, {}, IsRoot(P.Kind) && P.Contacts != 0});
        }
        TArray<TSet<uint64>> Used;
        Used.SetNum(Existing.Num());
        for (int32 I = 0; I < Model.Num(); ++I)
        {
            const auto& Upper = Model[I];
            Nodes.push_back({uint64(Upper.Id)});
            if (IsRoot(Upper.Kind) && Upper.Contacts) Anchors.push_back({uint64(Upper.Id), 0});
            int32 Supports = 0;
            for (int32 J = 0; J < Model.Num(); ++J)
            {
                const auto& Lower = Model[J];
                if (!Lower.Supports(Upper)) continue;
                ++Supports;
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
            // 新件声明双端连接时，两侧都必须有独立的完好接触。旧件战损后是否保留由承载图裁定。
            if (I >= Existing.Num() && Upper.LinkId && Supports != 2)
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
        TSet<int32> Visited;
        for (const auto& P : Model)
        {
            if (!IsRoot(P.Kind) || Visited.Contains(P.Id)) continue;
            TSet<int32> Domain{P.Id};
            Load::ExpandFloors(Domain, Model);
            Visited.Append(Domain);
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
