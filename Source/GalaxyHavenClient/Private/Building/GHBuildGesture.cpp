#include "Building/GHBuildGesture.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"

namespace GH::Building
{
    // 选轴固定在建筑坐标系。把增量转回预设姿态的局部空间，换轴时无需分解欧拉角。
    static FQuat Preset(int32 Turns)
    {
        return Module::Orientation(Module::EncodeRotation(Turns));
    }

    static FVector RotationAxis(int32 Axis)
    {
        FVector Unit = FVector::ZeroVector;
        Unit[Axis] = 1.;
        return Unit;
    }

    void FBuildAlignment::RotateDegrees(int32 Degrees)
    {
        // 旋转从可见姿态开始，单独选轴不打断自动拼接。
        Twist = VisibleTwist();
        PreviewTwist.Reset();
        bManualRotation = true;
        if (Axis == 2 && Degrees % 90 == 0)
        {
            Turns = Turns / 4 * 4 + (Turns % 4 + Degrees / 90 % 4 + 4) % 4;
            return;
        }
        const FVector Local = Preset(Turns).UnrotateVector(RotationAxis(Axis));
        Twist = (FQuat(Local, FMath::DegreesToRadians(double(Degrees))) * Twist).GetNormalized();
    }

    double FBuildAlignment::AngleDegrees() const
    {
        const FQuat Offset = Module::PlacementRotation(Turns,VisibleTwist()) * Module::Orientation(uint8(Turns / 4)).Inverse();
        return FRotator::NormalizeAxis(FMath::RadiansToDegrees(Offset.GetTwistAngle(RotationAxis(Axis))));
    }

    double FBuildAlignment::TiltDegrees() const
    {
        // 方材长轴为自身 Z 轴。取与建筑竖直方向的锐角，调换两端不改变倾角。
        const double Vertical = (Module::PlacementRotation(Turns,VisibleTwist())).GetAxisZ().Z;
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.,FMath::Abs(Vertical))));
    }

    void FBuildAlignment::Sample(const FPiece& Piece)
    {
        Turns = Module::DecodeRotation(Piece.Rotation);
        Twist = Piece.Twist;
        bManualRotation = true;
        PreviewTwist.Reset();
        ClearOffset();
    }

    void FBuildAlignment::ChangeLayers(int32 Step)
    {
        Layers = FMath::Clamp(Layers+Step,1,Construction::MaxSide);
    }

    void FBuildAlignment::ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const
    {
        Input.Turns = uint8(Turns);
        Input.Twist = Twist;
        Input.FaceOffset = Base ? Base->FaceOffset : FaceOffset;
        Input.bFreeAlign = Base ? Base->bFreeAlign : Free();
        Input.bManualRotation = Input.Action == EGHBuildAction::Place && Pattern != EGHBuildPattern::Span && bManualRotation;
    }

    void FBuildAlignment::Adjust(EAlignmentCommand Command, int32 ResetAxis, int32 StepCm)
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

    void FBuildAlignment::AdjustStock(EAlignmentCommand Command)
    {
        const auto Previous = Preset(Turns);
        Adjust(Command, StockAxis);
        if (Command == EAlignmentCommand::Axis || Command == EAlignmentCommand::Flip)
        {
            // 在当前可见方材的局部坐标中换向，水平或斜接的方材也能正确调换两端。
            const auto Delta = Previous.Inverse()*Preset(Turns);
            Twist = (Delta.Inverse()*VisibleTwist()*Delta).GetNormalized();
            bManualRotation = true;
        }
    }

    FVector FBuildGesture::DragEndAim(AGHPlanetCharacter& Pawn, const FGHBuildRequest& Start, FVector Eye, FVector Aim)
    {
        // 移动镜头后，把终点折回首次选点的视点。
        if (Eye.Equals(Start.Eye,1.)) return Aim;
        if (Start.Pattern == EGHBuildPattern::Span && !Start.bFreeAlign)
        {
            FGHBuildRequest Point;
            const auto Result = Pawn.Construction().PreviewSpanPoint(Eye,Aim,Point);
            if (Result == EPlacement::Ready || Result == EPlacement::TooFar)
                return (Point.Hit-Start.Eye).GetSafeNormal();
        }
        FHitResult End;
        const FVector RayEnd = Eye + Aim * Pawn.Construction().GetBuildArea().TraceLengthCm();
        const bool bHit = Pawn.GetWorld()->LineTraceSingleByChannel(End, Eye, RayEnd, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildDrag),true,&Pawn));
        const FVector Target = bHit ? End.ImpactPoint : Eye + Aim * (Start.Hit - Eye).Dot(Aim);
        return (Target - Start.Eye).GetSafeNormal();
    }
}
