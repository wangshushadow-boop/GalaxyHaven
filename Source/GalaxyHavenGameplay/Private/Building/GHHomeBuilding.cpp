#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHBuildingLoad.h"
#include "GameToolsSpace.h"
#include <gametools/building/placement.hpp>
#include <gametools/destruction/damage.hpp>
#include <gametools/destruction/stability.hpp>

namespace GH::Building
{
    EPlacement StrikePostJoint(FPiece& Post, const FPiece& Floor, uint8 Index)
    {
        namespace D = gametools::destruction;
        if (Index >= 2 || Post.JointDamageA > JointHealth || Post.JointDamageB > JointHealth)
            return EPlacement::Invalid;
        if (!Post.Fixed() || Post.Kind != EPart::Post) return EPlacement::NeedPost;
        if (!Floor.Fixed() || !Geometry::MatchesFoot(Post, Floor, false)) return EPlacement::Stale;
        if (Post.BrokenSupports.Contains(Floor.Id) || !Geometry::FootIntact(Post,Floor,Index))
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

    static gametools::building::LocalPoint FloorPoint(FVector Local)
    {
        Local.Z = 0;
        const auto P = GalaxyHaven::GameToolsSpace::ToGameToolsPosition(Local);
        return {P.x, P.y, P.z};
    }

    EPlacement PlanStructure(const TArray<FPiece>& Pieces, FVector Local, int32 Turns, FPiece& Out,
        int32 PreferredSlot, FLoadRules Rules, FText* Hint)
    {
        namespace B = gametools::building;
        namespace D = gametools::destruction;
        Out.LoadRatio = -1.;
        Out.SuggestedSlot = INDEX_NONE;
        Out.SuggestedLevel = AutoLevel;
        if (Turns < 0 || Turns >= 24 || Out.Rotation >= 24 ||
            (Out.Kind != EPart::Decor && Out.Rotation % 6) ||
            ((Out.Kind == EPart::Wall || Out.Kind == EPart::Beam) && Out.Rotation % 12) ||
            (IsRoot(Out.Kind) && (Out.Level || Out.Rotation || Out.HostId)) ||
            Out.Kind > EPart::Decor || Out.Kind == EPart::Block) return EPlacement::Invalid;
        if (!ValidLevel(Out.Kind, Out.Level)) return EPlacement::Invalid;
        if (Out.Kind == EPart::Decor && (Out.Offset.X < -Geometry::Half || Out.Offset.X > Geometry::Half ||
            Out.Offset.Y < -Geometry::Half || Out.Offset.Y > Geometry::Half)) return EPlacement::NeedSupport;
        if (Out.LinkId)
        {
            if (Out.Kind != EPart::Deck || Out.LinkId < 0 || Out.Slot < 0 || Out.Slot >= 4 ||
                PreferredSlot != INDEX_NONE) return EPlacement::Invalid;
        }
        else Out.Slot = Sockets::PlacementSlot(Out.Kind, Local, Turns, PreferredSlot);
        if (Out.Slot == INDEX_NONE) return EPlacement::Invalid;

        const bool bBase = IsRoot(Out.Kind);
        bool bHasSurface = bBase;
        TSet<int32> Domain{Out.FloorId};
        if (!bBase) Load::ExpandFloors(Domain, Pieces, MakeArrayView(&Out, 1));
        TArray<const FPiece*, TInlineAllocator<16>> Parts;
        Geometry::FSlotTable Slots;
        TSet<Geometry::FSlotKey> Taken;
        int32 LastId = 0;
        for (const auto& P : Pieces)
        {
            LastId = FMath::Max(LastId, P.Id);
            if (!P.Fixed()) continue;
            if (bBase)
            {
                // 方形地基原地转九十度仍占同一位置，不能仅比较旋转后的变换。
                if (P.Kind == EPart::Foundation && Out.Kind == EPart::Foundation &&
                    FVector::DistSquared(P.Floor.GetLocation(),Out.Floor.GetLocation()) <= 1.)
                    return EPlacement::Occupied;
                if (IsRoot(P.Kind) && P.Floor.Equals(Out.Floor, .01)) return EPlacement::Occupied;
                continue;
            }
            if (!Domain.Contains(P.FloorId)) continue;
            if (!Geometry::StairClearance(Out,P,Hint)) return EPlacement::Clearance;
            if (P.Kind == EPart::Block) continue;
            Parts.Add(&P);
            if (P.FloorId != Out.FloorId) continue;
            if (Out.Kind == EPart::Stairs)
                bHasSurface |= !P.LinkId && P.Id == Out.HostId && ValidHost(Out.Kind,Out.Level,P.Kind,P.Level) &&
                    P.Rotation == Out.Rotation;
            else if (Out.Level)
                bHasSurface |= !P.LinkId && P.Id == Out.HostId && ValidHost(Out.Kind,Out.Level,P.Kind,P.Level);
            else bHasSurface |= P.Kind == EPart::Foundation && !Out.HostId && P.Id == Out.FloorId;
            // 切成多片的墙各自受力，共用同一层的一个墙槽。
            if (P.Kind == EPart::Wall && (P.Slot < 0 || P.Slot >= 4)) return EPlacement::Invalid;
            const auto Key = Geometry::SlotKey(P);
            if (Taken.Contains(Key) && P.Kind != EPart::Wall) return EPlacement::Invalid;
            Taken.Add(Key);
            Slots.Add(Key);
        }
        if (LastId == MAX_int32) return EPlacement::Invalid;
        Out.Id = LastId + 1;
        if (bBase) Out.FloorId = Out.Id;
        if (Out.Kind == EPart::Foundation && Out.GridCell == FIntPoint::ZeroValue) Out.GridOrigin = Out.Floor;
        if (Out.FloorId <= 0) return EPlacement::NeedFloor;
        if (!bHasSurface)
        {
            if (Out.Kind == EPart::Stairs) return EPlacement::NeedOpening;
            if (Hint) *Hint = FText::Format(INVTEXT("第 {0} 层缺少对应承载面，请先铺设{1}"),
                Out.Level + 1, Out.Level ? INVTEXT("楼板") : INVTEXT("地基"));
            return EPlacement::NeedSupport;
        }
        if (Out.Kind == EPart::Wall) Out.WallCover = Wall::CoverMask(Pieces, Out);

        Slots.Add(Geometry::SlotKey(Out));
        Slots.Seal();
        std::vector<B::SlotId> Occupied;
        Occupied.reserve(Taken.Num());
        for (const auto& Key : Taken) Occupied.push_back(Slots.Id(Key));
        const B::SlotId Slot = Slots.Id(Geometry::SlotKey(Out));
        std::vector<B::Contact> Contacts;
        for (const auto* Lower : Parts)
        {
            if (!Lower->Supports(Out)) continue;
            const auto Type = uint32(Out.Kind);
            if (Out.Kind == EPart::Post)
            {
                if (!Geometry::MatchesFoot(Out, *Lower, true)) return EPlacement::NeedSupport;
                for (uint8 J = 0; J < 2; ++J)
                    if (Geometry::FootIntact(Out,*Lower,J))
                        Contacts.push_back({PostJointId(Out, *Lower, J), uint64(Lower->Id), Type, Type, true});
            }
            else Contacts.push_back({JointId(Out, *Lower), uint64(Lower->Id), Type, Type, true});
        }

        const auto Point = FloorPoint(Out.Floor.InverseTransformPosition(Out.Pose().GetLocation()));
        // 手选槽位与换位只在当前安装面生效。自动吸附仍受原三米半径约束。
        const bool bEdge = Out.Kind == EPart::Post || Out.Kind == EPart::Beam || Out.Kind == EPart::Wall;
        const auto Target = bEdge && PreferredSlot == INDEX_NONE ? FloorPoint(Geometry::Turn(Local,Turns)) : Point;
        const B::PlacementRequest Request{Target, 3., Out.Rotation, 24, bBase};
        const B::Candidate Choice{Slot, Point, Out.Rotation, {&Slot,1}, Contacts, bBase};
        const auto Placement = B::plan_placement(Request, {&Choice,1}, Occupied);
        if (Placement.status == B::PlacementStatus::Occupied) return EPlacement::Occupied;
        if (Placement.status == B::PlacementStatus::Unsupported)
        {
            if (Hint && Out.Kind == EPart::Post) *Hint = INVTEXT("柱脚处没有完整接头，请检查承载面缺口");
            return EPlacement::NeedSupport;
        }
        if (Placement.status == B::PlacementStatus::NoCandidate) return EPlacement::Miss;
        if (Placement.status != B::PlacementStatus::Success) return EPlacement::Invalid;

        // 试放也按 D3 单向传力。已建上层可能得到新支点，已断的柱脚不能重新参与。
        std::vector<D::StabilityNode> Nodes;
        std::vector<D::Anchor> Anchors;
        std::vector<D::StabilityEdge> Links;
        Parts.Add(&Out);
        Nodes.reserve(Parts.Num());
        Links.reserve(Parts.Num() * 2);
        for (const auto* Upper : Parts)
        {
            Nodes.push_back({uint64(Upper->Id)});
            if ((IsRoot(Upper->Kind) || Upper->GroundModule()) && Upper->Contacts) Anchors.push_back({uint64(Upper->Id),0});
            for (const auto* Lower : Parts)
            {
                if (!Lower->Supports(*Upper)) continue;
                const auto Add = [&](uint64 Key)
                {
                    Links.push_back({Key, uint64(Upper->Id), uint64(Lower->Id), std::nullopt, 0});
                };
                if (Upper->Kind == EPart::Post)
                {
                    for (uint8 J = 0; J < 2; ++J)
                        if (Geometry::FootIntact(*Upper,*Lower,J)) Add(PostJointId(*Upper, *Lower, J));
                }
                else Add(JointId(*Upper, *Lower));
            }
        }
        const auto Graph = D::analyze_stability(Nodes, Anchors, Links);
        if (Graph.status != D::StabilityStatus::Success) return EPlacement::Invalid;
        if (!Graph.detached_groups.empty()) return EPlacement::NeedSupport;
        Load::FReport Report;
        const auto Failed = Load::Check(Pieces, Out.Floor, &Out, Rules, &Report);
        Out.LoadRatio = Report.Ratio;
        if (Failed.IsEmpty()) return EPlacement::Ready;
        if (Hint && !Report.Detail.IsEmpty()) *Hint = Report.Detail;
        Out.SuggestedLevel = Report.Level;
        return EPlacement::Overload;
    }
}
