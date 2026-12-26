#pragma once

#include "Building/GHBuildRequest.h"
#include "Input/Reply.h"

class SWidget;
class SGHPlanetView;
class UGHPlayerSettings;

namespace GH::Building
{
    enum class EAlignmentCommand : uint8 { Axis, Flip, Left, Right, Up, Down, Auto };

    // 面编号与面内四分之一圈分别编码。零件和已保存组合共用一份输入逻辑。
    struct FBuildAlignment
    {
        static constexpr int32 StockAxis = 1; // 方材默认绕 Y 轴调倾角，组合默认绕 Z 轴转向。
        int32 Turns = 0;
        int32 Axis = 2;
        FQuat Twist = FQuat::Identity;
        bool bManualRotation = false;
        TOptional<FQuat> PreviewTwist;
        FQuat VisibleTwist() const { return PreviewTwist ? *PreviewTwist : Twist; }
        double AngleDegrees() const;
        double TiltDegrees() const;
        void RotateDegrees(int32 Degrees);
        bool bFree = false;
        bool bOverride = false;
        bool Free() const { return bFree || bOverride; }
        EGHBuildPattern Pattern = EGHBuildPattern::Plane;
        int32 Layers = 1;
        bool bShowTools = false;
        // 接触面内的偏移统一用厘米，整格移动和微调可以连续叠加。
        FIntPoint FaceOffset = FIntPoint::ZeroValue;

        void Adjust(EAlignmentCommand Command, int32 ResetAxis = 2, int32 StepCm = Module::PitchCm)
        {
            constexpr int32 Limit = FGHBuildRequest::MaxOffsetCm;
            switch (Command)
            {
            case EAlignmentCommand::Axis: Turns = (Turns + 8) % 24; break;
            case EAlignmentCommand::Flip: Turns ^= 4; break;
            case EAlignmentCommand::Left:  FaceOffset.X = FMath::Max(-Limit,FaceOffset.X - StepCm); break;
            case EAlignmentCommand::Right: FaceOffset.X = FMath::Min(Limit,FaceOffset.X + StepCm); break;
            case EAlignmentCommand::Up:    FaceOffset.Y = FMath::Min(Limit,FaceOffset.Y + StepCm); break;
            case EAlignmentCommand::Down:  FaceOffset.Y = FMath::Max(-Limit,FaceOffset.Y - StepCm); break;
            case EAlignmentCommand::Auto:
                FaceOffset = FIntPoint::ZeroValue;
                PreviewTwist.Reset();
                Twist = FQuat::Identity;
                Turns = 0;
                Axis = ResetAxis;
                bManualRotation = bFree = false;
                break;
            }
        }

        TSharedRef<SWidget> Controls(bool bStock, TFunction<FReply(EAlignmentCommand)> Align, TFunction<void()> Update);
        TSharedRef<SWidget> Toolbar(const SGHPlanetView* View, const UGHPlayerSettings* Preferences,
            TFunction<FText()> Item, TSharedRef<SWidget> Tools);
    };

    // 未提交手势只持有按下时的请求。背包拖出永远是单次取物，世界拖动另由投影步距判定。
    struct FBuildGesture
    {
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }
    };
}
