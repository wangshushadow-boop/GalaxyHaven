#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHConstruction.h"
#include "GameToolsSpace.h"
#include <gametools/building/pattern.hpp>
#include <gametools/building/projection.hpp>

namespace GH::Building::Construction
{
    // 吸附确定首件，拖动选取一条局部轴或一张局部平面，最后只展开一次整数阵列。
    struct FDragPlane
    {
        TOptional<FDragFrame> Drag;

        EPlacement Plan(FGHBuildRequest& Request, const FTransform& Floor, FVector Size, int32 NormalAxis,
            const GH::Interaction::FSiteArea& Area, gametools::building::PatternLimits Limits)
        {
            if (Size.GetMin() <= 0.) return EPlacement::Miss;
            if (NormalAxis < 0 || NormalAxis > 2) return EPlacement::Invalid;
            // 方材和组合都在旋转前的局部空间计步。地脚只提供世界朝向和接面主轴。
            Rotation = Module::PlacementRotation(Request.Turns,Request.Twist.GetNormalized());
            const FQuat Frame = Floor.GetRotation()*Rotation;
            FVector Normal = FVector::ZeroVector;
            Normal[NormalAxis] = 1.;
            const auto Local = Rotation.UnrotateVector(Normal).GetAbs();
            const int32 ContactAxis = Local.Z >= FMath::Max(Local.X,Local.Y) ? 2 : (Local.X > Local.Y ? 0 : 1);
            using namespace gametools::building;
            const auto LocalRay = [&](FVector Eye, FVector Aim)
            {
                return DragRay{Axes(Frame.UnrotateVector(Eye-Request.Hit)),Axes(Frame.UnrotateVector(Aim))};
            };
            const double StartLimit = Area.TraceLengthCm(Request.Eye);
            const double EndLimit = Area.TraceLengthCm(Request.Drag.Eye);
            if (StartLimit <= 0. || EndLimit <= 0.) return EPlacement::TooFar;
            const auto Start = LocalRay(Request.Eye,Request.Aim);
            const auto End = LocalRay(Request.Drag.Eye,Request.Drag.Aim);
            const auto Projected = project_drag(Start,End,ContactAxis,Request.Pattern == EGHBuildPattern::Line,
                FMath::Max(StartLimit,EndLimit),Request.Drag.Axis);
            switch (Projected.status)
            {
            case DragStatus::Ready: break;
            case DragStatus::TooFar: return EPlacement::TooFar;
            case DragStatus::Miss: return EPlacement::Miss;
            default: return EPlacement::Invalid;
            }
            W = Projected.normal_axis;
            Request.Drag.Axis = int8(Projected.locked_axis);
            const auto& Delta = Projected.delta;
            if (Projected.locked_axis >= 0)
            {
                FVector Axis = FVector::ZeroVector;
                Axis[Projected.locked_axis] = 1.;
                Drag = FDragFrame{Request.Hit + Frame.RotateVector(FromAxes(Start.focus()) + FromAxes(Delta)),
                    Frame.RotateVector(Axis),Request.Pattern == EGHBuildPattern::Line};
            }

            U = W == 0 ? 1 : 0;
            V = W == 2 ? 1 : 2;
            Step = Size;
            if (Start.aim[W] >= 0.) Step[W] = -Step[W];
            Request.DragFace = int8(Step[W] > 0. ? W+1 : -W-1);
            if (FMath::Abs(Delta[U]) > Step[U]*Limits.max_pieces ||
                FMath::Abs(Delta[V]) > Step[V]*Limits.max_pieces) return EPlacement::Limit;
            Grid = gametools::building::plan_pattern(
                FMath::RoundToInt32(Delta[U] / Step[U]), FMath::RoundToInt32(Delta[V] / Step[V]),
                Request.Layers, Request.Pattern == EGHBuildPattern::Line, Limits);
            Request.EndOffset = FIntPoint(Grid.end_u, Grid.end_v);
            return Grid.count ? EPlacement::Ready : EPlacement::Limit;
        }

        int32 Num() const { return Grid.count; }

        // 返回地脚坐标中的位移，预览、拒绝框和实际放置共用。
        FVector Offset(int32 Index) const
        {
            if (Index == 0) return FVector::ZeroVector;
            const auto Cell = Grid[Index];
            FVector Result;
            Result[U] = Cell[0] * Step[U];
            Result[V] = Cell[1] * Step[V];
            Result[W] = Cell[2] * Step[W];
            return Rotation.RotateVector(Result);
        }

    private:
        // 单次放置就是只有原点的阵列，无需预先生成所有偏移。
        gametools::building::PatternPlan Grid{0,0,1};
        FQuat Rotation = FQuat::Identity;
        int32 U = 0, V = 1, W = 2;
        FVector Step = FVector::ZeroVector;
    };
}
