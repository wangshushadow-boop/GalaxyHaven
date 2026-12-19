#include "Building/GHHomeBuilding.h"
#include "Building/GHBlockGeometry.h"
#include "Engine/World.h"
#include "GameToolsSpace.h"
#include <gametools/building/placement.hpp>
#include <gametools/building/socket.hpp>
#include <gametools/destruction/damage.hpp>
#include <gametools/destruction/support.hpp>

namespace GH::Building
{
    static constexpr double FoundationHalfSize = 200;
    static constexpr double Inset = 16;
    static constexpr double WallHeight = 260;
    static constexpr double BeamHeight = 30;
    static constexpr double RoofBaseHeight = WallHeight + BeamHeight;

    bool FPiece::Owns(const UGHBuildingBox* Box) const
    {
        return Box && Body.IsValid() && (Box == Body.Get() || Box->GetAttachParent() == Body.Get());
    }

    TArray<Wall::FBoxPart> FPiece::CollisionBoxes() const
    {
        if (Kind == EPart::Block) return Block::Boxes(Cells);
        if (!Cells.IsEmpty()) return Wall::Boxes(Cells);
        return {{FVector::ZeroVector, Extent()}};
    }

    FVector FPiece::Extent() const
    {
        switch (Kind)
        {
        case EPart::Foundation: return FVector(FoundationHalfSize, FoundationHalfSize, FoundationDepth / 2);
        case EPart::Post: return FVector(Inset, Inset, RoofBaseHeight / 2);
        case EPart::Wall: return FVector(10, FoundationHalfSize - 2 * Inset, WallHeight / 2);
        case EPart::Beam: return FVector(Inset, FoundationHalfSize - 2 * Inset, BeamHeight / 2);
        case EPart::Block: return FVector::ZeroVector;
        case EPart::Roof: return FVector(FoundationHalfSize, FoundationHalfSize, 13);
        }
        return FVector::ZeroVector;
    }

    FTransform FPiece::Pose() const
    {
        if (Kind == EPart::Block) return Floor;
        const FQuat Turn(FVector::UpVector, Slot * UE_HALF_PI);
        FVector P(0,0,Extent().Z);
        if (Kind == EPart::Foundation) P.Z *= -1;
        if (Kind == EPart::Roof) P.Z += RoofBaseHeight;
        if (Kind == EPart::Post) P.X = P.Y = FoundationHalfSize - Inset;
        if (Kind == EPart::Wall || Kind == EPart::Beam) P.X = FoundationHalfSize - Inset;
        if (Kind == EPart::Beam) P.Z += WallHeight;
        return FTransform(Floor.GetRotation() * Turn, Floor.TransformPosition(Turn.RotateVector(P)));
    }

    // 在地基局部坐标中按四分之一圈旋转，避免三角函数误差打破等距关系。
    static FVector TurnPoint(FVector Local, int32 Turns)
    {
        for (int32 I = 0; I < Turns % 4; ++I) Local = FVector(-Local.Y, Local.X, Local.Z);
        return Local;
    }

    // 柱端以柱心为原点，地基端按角位编号。统一换算到地基的整数厘米网格再配对。
    static bool MatchPostSockets(const FPiece& Post, const FPiece& Base)
    {
        namespace B = gametools::building;
        if (Post.Slot < 0 || Post.Slot >= 4 || Post.Id <= 0 || Base.Id <= 0 ||
            Base.Kind != EPart::Foundation || Base.Id != Base.FloorId || Base.Id != Post.FloorId ||
            !Base.Floor.Equals(Post.Floor, .01)) return false;

        const auto ToGrid = [](FVector P) -> B::GridPoint
        {
            return {FMath::RoundToInt64(P.X), FMath::RoundToInt64(P.Y), FMath::RoundToInt64(P.Z)};
        };
        B::Socket Feet[2], Seats[2];
        const auto Pose = Post.Pose();
        constexpr double Corner = FoundationHalfSize - Inset;
        constexpr uint32 Type = uint32(EPart::Post);
        for (uint64 I = 0; I < 2; ++I)
        {
            const double X = I == 0 ? -PostJointOffset : PostJointOffset;
            const FVector Foot = Pose.TransformPosition(FVector(X, 0., -Post.Extent().Z));
            const FVector Seat = TurnPoint(FVector(Corner + X, Corner, 0.), Post.Slot);
            Feet[I] = {{uint64(Post.Id), I}, ToGrid(Base.Floor.InverseTransformPosition(Foot)), Type, -3};
            Seats[I] = {{uint64(Base.Id), uint64(Post.Slot) * 2 + I}, ToGrid(Seat), Type, 3};
        }
        const auto Match = B::match_sockets(Feet, Seats);
        return Match.status == B::SocketStatus::Success && Match.pairs.size() == 2;
    }

    EPlacement StrikePostJoint(FPiece& Post, const FPiece& Floor, uint8 Index)
    {
        namespace D = gametools::destruction;
        if (Index >= 2 || Post.JointDamageA > JointHealth || Post.JointDamageB > JointHealth)
            return EPlacement::Invalid;
        if (!Post.Fixed() || Post.Kind != EPart::Post) return EPlacement::NeedPost;
        if (!Floor.Fixed() || !MatchPostSockets(Post, Floor)) return EPlacement::Stale;
        if (Post.BrokenSupports.Contains(Floor.Id) || Post.JointDamage(Index) == JointHealth)
            return EPlacement::BrokenJoint;

        const D::TargetKey Key{D::TargetKind::Joint, PostJointId(Post, Floor, Index)};
        const D::Durability Target{Key, uint32(JointHealth - Post.JointDamage(Index)), JointHealth};
        const D::Hit Hit{Key, 50, 0};
        const auto Plan = D::plan_damage({&Target, 1}, {&Hit, 1});
        if (Plan.status != D::DamageStatus::Success || Plan.changes.size() != 1) return EPlacement::Invalid;
        uint8& Damage = Index == 0 ? Post.JointDamageA : Post.JointDamageB;
        Damage = uint8(JointHealth - Plan.changes.front().after);
        return EPlacement::Ready;
    }

    int32 NearestEdge(FVector Local)
    {
        // 与墙的 B1 选择一致。处在角上时优先编号较小的边。
        const double Distances[] = {Local.X, Local.Y, -Local.X, -Local.Y};
        int32 Edge = 0;
        for (int32 I = 1; I < 4; ++I)
            if (Distances[I] > Distances[Edge]) Edge = I;
        return Edge;
    }

    static gametools::building::LocalPoint FloorPoint(FVector Local)
    {
        Local.Z = 0;
        const auto P = GalaxyHaven::GameToolsSpace::ToGameToolsPosition(Local);
        return {P.x, P.y, P.z};
    }

    // 同一构件类型占用地基上的一个角位或边位。重建后槽位不变，接头随新构件更新。
    static uint64 SlotId(const FPiece& Piece)
    {
        return (uint64(Piece.FloorId) << 8) | (uint64(Piece.Kind) << 2) | uint64(Piece.Slot);
    }

    EPlacement PlanStructure(const TArray<FPiece>& Pieces, FVector Local, int32 Turns, FPiece& Out)
    {
        namespace B = gametools::building;
        namespace D = gametools::destruction;
        const bool bBase = Out.Kind == EPart::Foundation;
        TArray<const FPiece*, TInlineAllocator<14>> Parts;
        std::vector<B::SlotId> Occupied;
        uint32 WallSlots = 0;
        int32 LastId = 0;
        for (const auto& P : Pieces)
        {
            LastId = FMath::Max(LastId, P.Id);
            if (!P.Fixed()) continue;
            if (bBase)
            {
                if (P.Kind == EPart::Foundation && P.Floor.Equals(Out.Floor, .01)) return EPlacement::Occupied;
                continue;
            }
            if (P.FloorId != Out.FloorId) continue;
            if (P.Kind == EPart::Block) continue;
            Parts.Add(&P);
            // 分片独立受力，同一面墙在整件放置时只占一个槽。
            if (P.Kind == EPart::Wall)
            {
                if (WallSlots & (1u << P.Slot)) continue;
                WallSlots |= 1u << P.Slot;
            }
            Occupied.push_back(SlotId(P));
        }
        if (LastId == MAX_int32) return EPlacement::Invalid;
        Out.Id = LastId + 1;
        if (bBase) Out.FloorId = Out.Id;
        if (Out.FloorId <= 0) return EPlacement::NeedFloor;

        // 地基和屋顶为唯一姿态。梁只能搭在明确选择的边上，不能跳到另一端的支点。
        // 墙和柱分别在四个边位、角位中选最近的点。3 米覆盖地板中心至角位。
        const FVector Target = bBase ? FVector::ZeroVector : TurnPoint(Local, Turns);
        const bool bCorner = Out.Kind == EPart::Post;
        const int32 Count = bCorner || Out.Kind == EPart::Wall ? 4 : 1;
        const uint32 Rotation = uint32(Turns);
        const B::PlacementRequest Request{FloorPoint(Target), 3., Rotation, 24, bBase};
        B::SlotId Slots[4];
        std::vector<B::Contact> Contacts[4];
        B::Candidate Choices[4];
        const FPiece* PostBase = nullptr;
        for (int32 I = 0; I < Count; ++I)
        {
            Out.Slot = Count == 4 ? (I + Turns) % 4 : 0;
            if (Out.Kind == EPart::Beam) Out.Slot = (NearestEdge(Local) + Turns) % 4;
            Slots[I] = SlotId(Out);
            for (const auto* Lower : Parts)
            {
                if (!Lower->Supports(Out)) continue;
                const auto Type = uint32(Out.Kind);
                if (bCorner)
                {
                    PostBase = Lower;
                    Contacts[I].reserve(2);
                    for (uint8 J = 0; J < 2; ++J)
                        Contacts[I].push_back({PostJointId(Out, *Lower, J), uint64(Lower->Id), Type, Type, true});
                }
                else Contacts[I].push_back({JointId(Out, *Lower), uint64(Lower->Id), Type, Type, true});
            }
            const FVector Point = bBase || Out.Kind == EPart::Roof ? FVector::ZeroVector :
                TurnPoint(FVector(FoundationHalfSize - Inset, bCorner ? FoundationHalfSize - Inset : 0., 0.), Out.Slot);
            // 用旋转前的把手编号决胜。即使正对地板中心，按 R 也会换到下一格。
            Choices[I] = {uint64(I), FloorPoint(Point), Rotation, {&Slots[I], 1}, Contacts[I], bBase};
        }
        const std::span<const B::Candidate> Candidates(Choices, Count);
        const auto Placement = B::plan_placement(Request, Candidates, Occupied);
        if (Placement.status == B::PlacementStatus::Occupied)
        {
            // 保留被抢占的位置用于红色预览，不能改放到相邻空位。
            const auto Preview = B::plan_placement(Request, Candidates, {});
            Out.Slot = int32(Slots[Preview.candidate_id] & 3);
            return EPlacement::Occupied;
        }
        if (Placement.status == B::PlacementStatus::Unsupported) return EPlacement::NeedSupport;
        if (Placement.status == B::PlacementStatus::NoCandidate) return EPlacement::Miss;
        if (Placement.status != B::PlacementStatus::Success) return EPlacement::Invalid;
        Out.Slot = int32(Slots[Placement.candidate_id] & 3);
        // 只复核选中的角位，预览每帧只做一次端点匹配。接头不合时不能切到另一个角。
        if (bCorner && (!PostBase || !MatchPostSockets(Out, *PostBase))) return EPlacement::NeedSupport;

        // 接入所选姿态的全部支点。已建上层构件也可能反过来得到新支撑。
        std::vector<D::NodeId> Nodes{uint64(Out.Id)}, Anchors;
        std::vector<D::Connection> Links;
        if (Placement.anchored) Anchors.push_back(Out.Id);
        for (const auto& Joint : Placement.joints)
            Links.push_back({Joint.id, uint64(Out.Id), Joint.node});
        Parts.Add(&Out);
        for (const auto* Upper : Parts)
        {
            if (Upper == &Out) continue;
            Nodes.push_back(Upper->Id);
            if (Upper->Kind == EPart::Foundation && Upper->Contacts) Anchors.push_back(Upper->Id);
            for (const auto* Lower : Parts)
            {
                if (!Lower->Supports(*Upper)) continue;
                if (Upper->Kind == EPart::Post)
                {
                    for (uint8 J = 0; J < 2; ++J)
                        if (Upper->JointDamage(J) < JointHealth)
                            Links.push_back({PostJointId(*Upper, *Lower, J), uint64(Upper->Id), uint64(Lower->Id)});
                }
                else Links.push_back({JointId(*Upper, *Lower), uint64(Upper->Id), uint64(Lower->Id)});
            }
        }
        const auto Graph = D::analyze_support(Nodes, Anchors, Links);
        if (Graph.status != D::SupportStatus::Success) return EPlacement::Invalid;
        if (!Graph.detached_groups.empty()) return EPlacement::NeedSupport;
        return Failures(Pieces, Out.Floor, &Out).IsEmpty() ? EPlacement::Ready : EPlacement::Overload;
    }

    // 拼接到坡下时顶面不能跟着降低，允许基座向下延伸一块地基的边长。
    static constexpr double MaxFreeDepth = 240.;
    static constexpr double MaxSnapDepth = 2 * FoundationHalfSize;

    // 命中空地时也沿用相邻地基的局部网格。仅看外圈八格，不跨空格吸附。
    static int32 SnapGround(const TArray<FPiece>& Pieces, FVector Point, FTransform& Floor)
    {
        constexpr double FoundationSide = 2 * FoundationHalfSize;
        double Best = DBL_MAX;
        int32 Anchor = 0;
        for (const auto& Part : Pieces)
        {
            if (Part.Kind != EPart::Foundation || !Part.Fixed()) continue;
            const FVector Local = Part.Floor.InverseTransformPosition(Point);
            if (FMath::Abs(Local.Z) > MaxSnapDepth ||
                FMath::Max(FMath::Abs(Local.X), FMath::Abs(Local.Y)) > FoundationSide + FoundationHalfSize) continue;
            const auto Step = [](double D)
            {
                return FMath::Abs(D) < FoundationHalfSize ? 0. : FMath::Sign(D) * 2 * FoundationHalfSize;
            };
            const FVector Offset(Step(Local.X), Step(Local.Y), 0);
            if (Offset.IsZero()) continue;
            const double Distance = FVector::DistSquared(Local, Offset);
            // 补齐拐角时多个基座能给出同一落点。忽略浮点尾差，双方以较小编号决胜。
            if (FMath::IsNearlyEqual(Distance, Best, .01) ? Part.Id >= Anchor : Distance > Best) continue;
            Best = Distance;
            Anchor = Part.Id;
            Floor = FTransform(Part.Floor.GetRotation(), Part.Floor.TransformPosition(Offset));
        }
        return Anchor;
    }

    static bool FitGround(const UWorld& World, FPiece& Piece, bool bSnap, int32 LiftSteps)
    {
        // 允许基座部分埋入岩土，中心和四角必须有地面，地板上方不能被岩土覆盖。
        const FVector Up = Piece.Floor.GetUnitAxis(EAxis::Z);
        constexpr double D = FoundationHalfSize - 8;
        const double MaxDepth = bSnap ? MaxSnapDepth : MaxFreeDepth;
        double Highest = -DBL_MAX, Lowest = DBL_MAX;
        for (double X : {-D, 0., D})
        for (double Y : {-D, 0., D})
        {
            const FVector P = Piece.Floor.TransformPosition(FVector(X,Y,0));
            FHitResult Hit;
            if (!World.LineTraceSingleByObjectType(Hit, P + Up * MaxFreeDepth, P - Up * MaxDepth,
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(HomeFooting), true)) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
                return false;
            const double H = (Hit.ImpactPoint - P).Dot(Up);
            Highest = FMath::Max(Highest, H);
            Lowest = FMath::Min(Lowest, H);
        }
        // 独立地基随最高落点抬升，拼接时保持地板齐平。
        const double Rise = bSnap ? 0 : Highest + 12 + LiftSteps * LiftStepCm;
        if (Highest > Rise || Rise - Lowest > MaxDepth) return false;
        Piece.FoundationDepth = FMath::Max(Piece.FoundationDepth, Rise - Lowest + 5);
        Piece.Floor.AddToTranslation(Up * Rise);
        return true;
    }

    EPlacement Plan(const UWorld& World, FVector Center, const TArray<FPiece>& Pieces,
        const FHitResult& Hit, EPart Kind, int32 Turns, bool bFreeGround, int32 LiftSteps,
        FPiece& Out, int32& TargetId)
    {
        TargetId = 0;
        if (Kind > EPart::Roof || Turns < 0 || Turns >= 24 || LiftSteps < 0 || LiftSteps > MaxLiftSteps ||
            (Kind != EPart::Foundation && (bFreeGround || LiftSteps))) return EPlacement::Invalid;
        Out = FPiece{};
        Out.Kind = Kind;
        FVector Local = FVector::ZeroVector;
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            if (!Pieces.IsValidIndex(Box->PieceIndex) || !Pieces[Box->PieceIndex].Fixed() ||
                !Pieces[Box->PieceIndex].Owns(Box)) return EPlacement::Miss;
            TargetId = Pieces[Box->PieceIndex].Id;
            Out.Floor = Pieces[Box->PieceIndex].Floor;
            Out.FloorId = Pieces[Box->PieceIndex].FloorId;
            Local = Out.Floor.InverseTransformPosition(Hit.ImpactPoint);
            if (Kind == EPart::Foundation)
            {
                const FVector Offset = TurnPoint(FVector(2 * FoundationHalfSize,0,0), NearestEdge(Local));
                Out.Floor.AddToTranslation(Out.Floor.TransformVector(Offset));
            }
        }
        else
        {
            if (!Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::Miss;
            if (Kind != EPart::Foundation) return EPlacement::NeedFloor;
            if (!bFreeGround) TargetId = SnapGround(Pieces, Hit.ImpactPoint, Out.Floor);
            if (!TargetId)
            {
                const FVector Up = (Hit.ImpactPoint - Center).GetSafeNormal();
                if (Up.IsNearlyZero() || Up.Dot(Hit.ImpactNormal) < .85) return EPlacement::Uneven;
                const auto North = FRotationMatrix::MakeFromZX(Up,
                    FMath::Abs(Up.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
                Out.Floor = FTransform(FQuat(Up, Turns * UE_PI / 12) * North, Hit.ImpactPoint);
            }
        }

        if (Kind == EPart::Foundation && !FitGround(World, Out, TargetId != 0, LiftSteps))
            return EPlacement::Uneven;
        const auto Structure = PlanStructure(Pieces, Local, Turns, Out);
        if (Structure != EPlacement::Ready) return Structure;

        // 相接的表面允许共面，内部不能占用角色、已有建筑或落石的空间。
        FCollisionObjectQueryParams Objects;
        Objects.AddObjectTypesToQuery(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (Kind != EPart::Foundation) Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        const auto Pose = Out.Pose();
        if (World.OverlapAnyTestByObjectType(Pose.GetLocation(), Pose.GetRotation(), Objects,
            FCollisionShape::MakeBox(Out.Extent() - FVector(.5)))) return EPlacement::Occupied;
        return EPlacement::Ready;
    }
}
