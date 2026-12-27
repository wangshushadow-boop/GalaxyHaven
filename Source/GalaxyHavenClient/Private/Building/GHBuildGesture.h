#pragma once

#include "Building/GHBuildRequest.h"

class AGHPlanetCharacter;

namespace GH::Building
{
    enum class EAlignmentCommand : uint8 { Axis, Flip, Left, Right, Up, Down, Auto };

    // 面编号与面内四分之一圈分别编码。零件和已保存组合共用一份输入逻辑。
    class FBuildAlignment
    {
    public:
        static constexpr int32 StockAxis = 1;
        int32 AxisIndex() const { return Axis; }
        int32 OrientationIndex() const { return Turns; }
        FIntPoint Offset() const { return FaceOffset; }
        EGHBuildPattern Mode() const { return Pattern; }
        int32 LayerCount() const { return Layers; }
        bool Expanded() const { return bShowTools; }
        bool Free() const { return bFree || bOverride; }
        bool FreeByDefault() const { return bFree; }
        double AngleDegrees() const;
        double TiltDegrees() const;

        void ToggleTools() { bShowTools = !bShowTools; }
        void ToggleSnap() { bFree = !bFree; }
        bool HoldFree(bool bHeld)
        {
            if (bOverride == bHeld) return false;
            bOverride = bHeld;
            return true;
        }
        void SetPattern(EGHBuildPattern Next) { Pattern = Next; Layers = 1; }
        void ChangeLayers(int32 Step);
        void SelectAxis(int32 Next) { if (Next >= 0 && Next < 3) Axis = Next; }
        void ClearOffset() { FaceOffset = FIntPoint::ZeroValue; }
        void Preview(TOptional<FQuat> Rotation) { PreviewTwist = Rotation; }
        void Sample(const FPiece& Piece);
        void RotateDegrees(int32 Degrees);
        void Adjust(EAlignmentCommand Command, int32 ResetAxis = 2, int32 StepCm = Module::PitchCm);
        void AdjustStock(EAlignmentCommand Command);
        void ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const;

    private:
        FQuat VisibleTwist() const { return PreviewTwist ? *PreviewTwist : Twist; }
        int32 Turns = 0, Axis = 2, Layers = 1;
        FQuat Twist = FQuat::Identity;
        TOptional<FQuat> PreviewTwist;
        FIntPoint FaceOffset = FIntPoint::ZeroValue;
        EGHBuildPattern Pattern = EGHBuildPattern::Plane;
        bool bManualRotation = false, bFree = false, bOverride = false, bShowTools = false;
    };

    // 未提交手势只持有按下时的请求。背包拖出永远是单次取物，世界拖动另由投影步距判定。
    struct FBuildGesture
    {
        static FVector DragEndAim(AGHPlanetCharacter& Pawn, const FGHBuildRequest& Start, FVector Eye, FVector Direction);
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }
    };
}
