#pragma once

#include "Building/GHConstruction.h"
#include "GameToolsSpace.h"
#include <gametools/building/rigid.hpp>

namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Module
{
    // 朝向编号沿用游戏局部轴，整个放置过程统一使用厘米。
    inline gametools::building::LocalRotation ReadRotation(FQuat Q)
    {
        return {Q.X,Q.Y,Q.Z,Q.W};
    }

    inline gametools::building::RigidPose ReadPose(FVector Center, FQuat Facing)
    {
        return {Axes(Center),ReadRotation(Facing)};
    }

    // 一次预留所有余盒，使借给各成员的视图在本轮求解中保持有效。
    struct FPoseBoxes
    {
        TArray<gametools::building::LocalBox,TInlineAllocator<8>> Boxes;

        FPoseBoxes(TConstArrayView<FPiece> Parts, TArrayView<gametools::building::PoseMember> Members)
        {
            check(Parts.Num() == Members.Num());
            int32 Count = 0;
            for (const auto& P : Parts) Count += P.Drill.NumBoxes();
            if (!Count) return;
            Boxes.Reserve(Count);
            for (int32 I=0; I<Parts.Num(); ++I)
            {
                const auto Regions = Parts[I].Drill.Regions();
                if (Regions.IsEmpty()) continue;
                const int32 First = Boxes.Num();
                for (const auto& Box : Regions) Boxes.Add({Axes(Box.GetCenter()),Axes(Box.GetExtent())});
                Members[I].regions = {Boxes.GetData()+First,size_t(Regions.Num())};
            }
        }
    };

    inline FQuat SurfaceFrame(FVector Up, FQuat Reference)
    {
        const auto Q = gametools::building::surface_frame(Axes(Up),ReadRotation(Reference));
        return Q ? FQuat((*Q)[0],(*Q)[1],(*Q)[2],(*Q)[3]).GetNormalized() : Reference;
    }

    // 先定施工坐标系，再转动整组并求抓点。地面和已有构件只提供重力基准。
    struct FPlacementSurface
    {
        const FPiece* Host = nullptr;
        const FPiece* GroundBase = nullptr;
        FQuat Floor;

        EPlacement Resolve(TConstArrayView<FPiece> Scene, const FBuildingGrid* Grid, const FHitResult& Hit,
            FGHBuildRequest& Request, const FQuat* Heading);
    };

    struct FPlacementSeat
    {
        FTransform Floor;
        FVector Offset;
        FGripFrame Match;
    };

    struct FPlacementSeats
    {
        static_assert(FGHGrip::MaxSeats == gametools::building::max_face_matches);
        // 拖建已锁定序号，只生成恢复该解所需的前缀。
        explicit FPlacementSeats(const FGHBuildRequest& Request)
            : Count(Request.Grip.bManual ? 1 : Request.Drag.Aim.IsZero() ? FGHGrip::MaxSeats : Request.Grip.Seat+1) {}
        explicit FPlacementSeats(const FGHGrip& Grip) : Count(Grip.Seat+1) {}
        const int32 Count;
        TArray<FPlacementSeat,TInlineAllocator<FGHGrip::MaxSeats>> Items;

        // 每个候选独立试算，只有选中项参与后续阵列和报价。
        EPlacement Select(FGHBuildRequest& Request, FConstructionPlan& Plan,
            TFunctionRef<EPlacement(const FPlacementSeat&,FConstructionPlan&)> Check) const;
    };

    // 单件等价于只有一个成员的组合。各成员已应用整组旋转，求解只改变平移。
    struct FRigidPlacement
    {
        std::span<const gametools::building::PoseMember> Held;
        FQuat Rotation;
        const FGHGrip& Grip;
        TConstArrayView<FPiece> Scene;
        const FBuildingGrid* Grid;

        std::optional<gametools::building::LocalPoint> RequestedGrip() const
        {
            if (Grip.bManual) return Axes(Grip.Local);
            return std::nullopt;
        }

        EPlacement OnFace(const FPiece& Host, FVector Point, FVector Normal, FPlacementSeats& Seats) const;
        EPlacement OnGround(const FPlacementSurface& Surface, const FHitResult& Hit, TConstArrayView<FPiece> Parts, int32 Turns,
            FPiece& Pivot, FPlacementSeats& Seats) const;

    private:
        void AlignNearby(FPlacementSeats& Seats, int32 HostId, FVector GripPoint) const;
    };
}
