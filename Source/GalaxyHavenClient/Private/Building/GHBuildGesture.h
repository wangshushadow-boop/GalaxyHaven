#pragma once

#include "Building/GHBuildRequest.h"
#include "Input/Reply.h"

class SWidget;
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
        TSharedRef<SWidget> Modes(TFunction<void()> Update, bool bStock, const UGHPlayerSettings* Preferences);
        FIntPoint FaceOffset = FIntPoint::ZeroValue;

        void Adjust(EAlignmentCommand Command, int32 ResetAxis = 2)
        {
            switch (Command)
            {
            case EAlignmentCommand::Axis: Turns = (Turns + 8) % 24; break;
            case EAlignmentCommand::Flip: Turns ^= 4; break;
            case EAlignmentCommand::Left:  FaceOffset.X = FMath::Max(-1024,FaceOffset.X - 1); break;
            case EAlignmentCommand::Right: FaceOffset.X = FMath::Min(1024,FaceOffset.X + 1); break;
            case EAlignmentCommand::Up:    FaceOffset.Y = FMath::Min(1024,FaceOffset.Y + 1); break;
            case EAlignmentCommand::Down:  FaceOffset.Y = FMath::Max(-1024,FaceOffset.Y - 1); break;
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

        FText Description() const;
        static TSharedRef<SWidget> Controls(TFunction<FReply(EAlignmentCommand)> Click);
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
