#pragma once

#include "Building/GHConstruction.h"

namespace GH::Building
{
    // 单件与组合共用玩家选定的姿态，视角只决定首次按 R 时优先翻向哪边。
    class FBuildAlignment
    {
    public:
        EGHBuildPattern Mode() const { return Pattern; }
        int32 LayerCount() const { return Layers; }
        bool Expanded() const { return bShowTools; }
        bool HasGrip() const { return Grip.bManual; }
        bool CanGrip() const { return Frame.IsSet() && Pattern != EGHBuildPattern::Span; }
        FVector GetGripPoint() const { return Frame->Point; }
        void ObserveGrip(const TOptional<FGripFrame>& Next) { Frame = Next; }
        void AdjustGrip(FVector WorldDelta);
        void ResetGrip() { Grip = {}; }
        bool Mirrored() const { return bMirror; }
        double TiltDegrees() const;

        void ToggleTools() { bShowTools = !bShowTools; }
        void SetPattern(EGHBuildPattern Next) { Pattern = Next; Layers = 1; }
        void ChangeLayers(int32 Step);
        void SetShape(TConstArrayView<FPiece> Parts);
        void SetStock(const FGHPartSpec& Spec);
        void ToggleMirror();
        void ObserveView(FVector LocalView);
        void Sample(const FPiece& Piece);
        void ResetRotation();
        void CyclePose(bool bReverse);
        FVector TiltAxis() const;
        void Tilt(FVector Axis, int32 Degrees);
        void ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const;

    private:
        FQuat Visible() const;
        void SetRotation(FQuat Facing);
        TOptional<FQuat> Basis;
        TArray<uint8,TInlineAllocator<24>> Poses{0};
        int32 PoseIndex = 0;
        FGHPartSpec Stock;
        FGHGrip Grip;
        TOptional<FGripFrame> Frame;
        EGHBuildPattern Pattern = EGHBuildPattern::Line;
        int32 Layers = 1;
        bool bPreferY = false, bMirror = false, bShowTools = false;
    };

    // 每次按下重新选向，方向只在越过拖动阈值后确定。
    struct FBuildGesture
    {
        FGHDragRay Sample(FVector2D Point, FVector Eye, FVector Aim);
        void Lock(const FGHDragRay& Result)
        {
            if (Ray.Axis < 0 && Result.Axis >= 0) Ray.Axis = Result.Axis;
        }
        bool Active() const { return !Ray.Aim.IsZero(); }
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }

    private:
        FVector2D LastPoint = FVector2D::ZeroVector;
        FGHDragRay Ray;
    };
}
