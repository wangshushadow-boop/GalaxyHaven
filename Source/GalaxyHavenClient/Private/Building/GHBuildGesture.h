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
        void ObserveGrip(const TOptional<FGripFrame>& Next);
        const FQuat* Heading() const { return Reference ? &Reference.GetValue() : nullptr; }
        void SetHeading(FQuat Floor) { Reference = Floor; }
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
        void Tilt(int32 Degrees);
        void ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const;

    private:
        FQuat Visible() const;
        void SetRotation(FQuat Facing);
        TOptional<FQuat> Basis, Reference;
        FVector TiltAxis = FVector::ZeroVector;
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
        void Begin(FVector2D Point, const FGHBuildRequest& Start);
        FVector2D Consume(FVector2D Point, double Pixels, double Scale);
        void Observe(const FGHDragRay& Result, const TOptional<FDragFrame>& Next)
        {
            if (!Next) return;
            Frame = *Next;
            Ray.Axis = Result.Axis;
        }
        bool Active() const { return !Ray.Aim.IsZero(); }
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }

        FDragFrame Frame;
        FGHDragRay Ray;

    private:
        FVector2D LastPoint = FVector2D::ZeroVector;
    };
}
