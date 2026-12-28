#pragma once

#include "Building/GHBuildRequest.h"

class AGHPlanetCharacter;

namespace GH::Building
{
    // 自动跟随接面，手动调整从玩家实际看到的姿态开始。
    class FBuildAlignment
    {
    public:
        EGHBuildPattern Mode() const { return Pattern; }
        int32 LayerCount() const { return Layers; }
        bool Expanded() const { return bShowTools; }
        bool Free() const { return bFree; }
        bool Mirrored() const { return bMirror; }
        double TiltDegrees() const;

        void ToggleTools() { bShowTools = !bShowTools; }
        void ToggleSnap() { bFree = !bFree; }
        void SetPattern(EGHBuildPattern Next) { Pattern = Next; Layers = 1; }
        void ChangeLayers(int32 Step);
        void SetShape(TConstArrayView<FPiece> Parts);
        void SetStock(const FGHPartSpec& Spec);
        void ToggleMirror();
        void Preview(FQuat Facing, FVector LocalView);
        void ClearPreview() { Shown.Reset(); }
        void Sample(const FPiece& Piece);
        void ResetRotation();
        void CyclePose(bool bReverse);
        FVector TiltAxis() const;
        void Tilt(FVector Axis, int32 Degrees);
        void ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const;

    private:
        FQuat Visible() const;
        void SetRotation(FQuat Facing);
        TOptional<FQuat> Basis, Shown;
        TArray<uint8,TInlineAllocator<24>> Poses{0};
        int32 PoseIndex = 0;
        FGHPartSpec Stock;
        EGHBuildPattern Pattern = EGHBuildPattern::Line;
        int32 Layers = 1;
        bool bPreferY = false, bMirror = false, bFree = false, bShowTools = false;
    };

    // 每次按下重新选向，方向只在越过拖动阈值后确定。
    struct FBuildGesture
    {
        FVector BatchAim(FVector Start, FVector End, EGHBuildPattern Pattern);
        static FVector DragEndAim(AGHPlanetCharacter& Pawn, const FGHBuildRequest& Start, FVector Eye, FVector Direction);
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }

    private:
        FVector DragNormal = FVector::ZeroVector;
    };
}
