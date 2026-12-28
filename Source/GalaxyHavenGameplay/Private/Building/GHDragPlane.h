#pragma once

#include "Building/GHBuildRequest.h"
#include <gametools/building/pattern.hpp>

namespace GH::Building::Construction
{
    // 吸附确定首件，拖动选取一条局部轴或一张局部平面，最后只展开一次整数阵列。
    struct FDragPlane
    {
        EPlacement Plan(FGHBuildRequest& Request, const FTransform& Frame, FVector Size, int32 ContactAxis,
            const FBuildArea& Area, gametools::building::PatternLimits Limits)
        {
            if (Size.GetMin() <= 0.) return EPlacement::Miss;
            const auto Eye = Frame.InverseTransformVectorNoScale(Request.Eye-Request.Hit);
            const auto Aim = Frame.InverseTransformVectorNoScale(Request.Aim);
            const auto End = Frame.InverseTransformVectorNoScale(Request.EndAim);
            W = ContactAxis;
            FVector Delta = FVector::ZeroVector;
            const bool bMoved = !Aim.Equals(End,1.e-6);
            if (bMoved && Request.Pattern == EGHBuildPattern::Line)
            {
                const auto Result = ProjectLine(Eye,Aim,End,Area,Delta);
                if (Result != EPlacement::Ready) return Result;
            }
            else if (bMoved)
            {
                const auto Drag = FVector::VectorPlaneProject(End,Aim).GetSafeNormal(1.e-12);
                double Best = -1.;
                EPlacement Failure = EPlacement::Miss;
                for (int32 I = 0; I < 3; ++I)
                {
                    // 先评估接面，同分时保留它。两条射线都要正向穿过候选面。
                    const int32 Axis = (ContactAxis+I)%3;
                    if (FMath::Min(FMath::Abs(Aim[Axis]),FMath::Abs(End[Axis])) < 1.e-6) continue;
                    const double From = -Eye[Axis]/Aim[Axis];
                    const double To = -Eye[Axis]/End[Axis];
                    if (From <= 0. || To <= 0.) continue;
                    if (FMath::Max(From,To) > Area.TraceLengthCm())
                    {
                        Failure = EPlacement::TooFar;
                        continue;
                    }
                    // 优先让平面包含拖动方向，同时避免从侧面看几乎只剩一条线的平面。
                    const double Score = (1.-FMath::Square(Drag[Axis])) * FMath::Square(Aim[Axis]);
                    if (Score <= Best + UE_DOUBLE_SMALL_NUMBER) continue;
                    Best = Score;
                    W = Axis;
                    // 吸附后的命中点可能偏离起始射线。取两交点之差，不把吸附偏差计入格数。
                    Delta = To*End - From*Aim;
                }
                if (Best < 0.) return Failure;
            }

            U = W == 0 ? 1 : 0;
            V = W == 2 ? 1 : 2;
            Step = Size;
            if (Aim[W] >= 0.) Step[W] = -Step[W];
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

        FVector Offset(int32 Index) const
        {
            if (Index == 0) return FVector::ZeroVector;
            const auto Cell = Grid[Index];
            FVector Result;
            Result[U] = Cell[0] * Step[U];
            Result[V] = Cell[1] * Step[V];
            Result[W] = Cell[2] * Step[W];
            return Result;
        }

    private:
        EPlacement ProjectLine(FVector Eye, FVector Aim, FVector End, const FBuildArea& Area, FVector& Delta)
        {
            // 比较局部轴在视平面上的方向，避免短边因格数多抢走长边。近乎正对视线的轴不参与。
            const auto Drag = FVector::VectorPlaneProject(End,Aim).GetSafeNormal(1.e-12);
            int32 Axis = 0;
            double Best = -1.;
            for (int32 I = 0; I < 3; ++I)
            {
                const double Visible = 1.-FMath::Square(Aim[I]);
                if (Visible < FMath::Square(.2)) continue;
                const double Score = FMath::Square(Drag[I])/Visible;
                if (Score > Best + UE_DOUBLE_SMALL_NUMBER ||
                    (FMath::IsNearlyEqual(Score,Best,UE_DOUBLE_SMALL_NUMBER) && FMath::Abs(Aim[I]) < FMath::Abs(Aim[Axis])))
                {
                    Best = Score;
                    Axis = I;
                }
            }
            // 过起始射线上的同深度点，取包含选中轴且最朝向相机的平面。接近消失点时拒绝，不能换轴。
            FVector Normal = Aim;
            Normal[Axis] = 0.;
            const double From = -Eye.Dot(Aim);
            const double Denominator = End.Dot(Normal);
            if (From <= 0. || Denominator <= 1.e-6) return EPlacement::Miss;
            const double To = From*Aim.Dot(Normal)/Denominator;
            if (FMath::Max(From,To) > Area.TraceLengthCm()) return EPlacement::TooFar;
            Delta[Axis] = To*End[Axis] - From*Aim[Axis];
            W = (Axis+1)%3;
            if (FMath::Abs(Aim[(Axis+2)%3]) > FMath::Abs(Aim[W])) W = (Axis+2)%3;
            return EPlacement::Ready;
        }

        // 单次放置就是只有原点的阵列，无需预先生成所有偏移。
        gametools::building::PatternPlan Grid{0,0,1};
        int32 U = 0, V = 1, W = 2;
        FVector Step = FVector::ZeroVector;
    };
}
