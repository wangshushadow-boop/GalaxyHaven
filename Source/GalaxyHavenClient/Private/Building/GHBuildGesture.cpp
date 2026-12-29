#include "Building/GHBuildGesture.h"

namespace GH::Building
{
    void FBuildAlignment::SetShape(TConstArrayView<FPiece> Parts)
    {
        if (Basis) SetRotation(Visible());
        // 优先翻到相邻面，再补反面与面内旋转。等价姿态只保留此顺序下的首项。
        constexpr uint8 Order[]{0,2,5,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23};
        const auto Mask = Module::DistinctPoses(Parts,Order);
        Poses.Reset();
        for (uint8 Index : Order)
            if (Mask & (1u << Index)) Poses.Add(Index);
    }

    void FBuildAlignment::SetStock(const FGHPartSpec& Spec)
    {
        if (Stock == Spec) return;
        Stock = Spec;
        FPiece Local;
        Local.Kind = EPart::Module;
        Local.Spec = Spec;
        SetShape({&Local,1});
    }

    void FBuildAlignment::ToggleMirror()
    {
        if (Basis) SetRotation(Visible());
        if (Grip.bManual) Grip.Local.Y = -Grip.Local.Y;
        bMirror = !bMirror;
    }

    void FBuildAlignment::ObserveView(FVector LocalView)
    {
        if (!Basis) bPreferY = FMath::Abs(LocalView.X) > FMath::Abs(LocalView.Y);
    }

    FQuat FBuildAlignment::Visible() const
    {
        if (!Basis) return FQuat::Identity;
        if (!PoseIndex) return *Basis;
        const int32 Index = bPreferY && PoseIndex <= 2 && Poses.Num() > 2 ? 3-PoseIndex : PoseIndex;
        auto Relative = Module::Orientation(Poses[Index]);
        // 镜像后的等价姿态由同一个相对旋转关于 Y 反射得到。
        if (bMirror) Relative = Module::MirrorY(Relative);
        return (*Basis*Relative).GetNormalized();
    }

    void FBuildAlignment::SetRotation(FQuat Facing)
    {
        Basis = Facing;
        PoseIndex = 0;
    }

    void FBuildAlignment::CyclePose(bool bReverse)
    {
        if (Poses.Num() < 2) return;
        // 第一次按键锁定切换顺序。后续姿态从原基准直接算，不累积旋转误差。
        if (!Basis) SetRotation(FQuat::Identity);
        PoseIndex = (PoseIndex + (bReverse ? Poses.Num()-1 : 1)) % Poses.Num();
        TiltAxis = FVector::ZeroVector;
    }

    void FBuildAlignment::Tilt(int32 Degrees)
    {
        // 转轴属于当前姿态。分次按 R 和一次连续滚动始终沿同一方向。
        const auto Pose = Visible();
        if (TiltAxis.IsZero()) TiltAxis = Module::TiltAxis(Pose,bPreferY);
        SetRotation((FQuat(TiltAxis,FMath::DegreesToRadians(double(Degrees)))*Pose).GetNormalized());
    }

    double FBuildAlignment::TiltDegrees() const
    {
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.,FMath::Abs(Visible().GetAxisZ().Z))));
    }

    void FBuildAlignment::Sample(const FPiece& Piece)
    {
        ResetGrip();
        TiltAxis = FVector::ZeroVector;
        SetHeading(Piece.Floor.GetRotation());
        SetStock(Piece.Spec);
        SetRotation(Module::Orientation(Piece));
    }

    void FBuildAlignment::ResetRotation()
    {
        Basis.Reset();
        Reference.Reset();
        TiltAxis = FVector::ZeroVector;
        PoseIndex = 0;
        bPreferY = false;
    }

    void FBuildAlignment::ObserveGrip(const TOptional<FGripFrame>& Next)
    {
        Frame = Next;
        if (!Frame) return;
        // 以首次落点为方向基准。同一区域来回移动不累计偏航，跨半球时再就地建立基准。
        const auto Floor = (Frame->Rotation*Visible().Inverse()).GetNormalized();
        if (!Reference || Reference->GetAxisZ().Dot(Floor.GetAxisZ()) < 0.) Reference = Floor;
    }

    void FBuildAlignment::AdjustGrip(FVector WorldDelta)
    {
        if (!CanGrip()) return;
        // 只在首次拖动时读取实际接点。随后累积未取整的意图，小幅移动也能跨过一格。
        if (!HasGrip()) Grip.Bias = Frame->Bias;
        Grip.Local = Frame->Slide(HasGrip() ? Grip.Local : Frame->Local,WorldDelta);
        Grip.bManual = true;
    }

    void FBuildAlignment::ChangeLayers(int32 Step)
    {
        Layers = FMath::Clamp(Layers+Step,1,Construction::MaxSide);
    }

    void FBuildAlignment::ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const
    {
        if (Base) Input.SnapEnds = Base->SnapEnds;
        if (Pattern == EGHBuildPattern::Span) return;
        Input.Grip = Base ? Base->Grip : Grip;
        Input.Twist = Base ? Base->Twist : Visible();
        Input.bMirror = Base ? Base->bMirror : bMirror;
    }

    void FBuildGesture::Begin(FVector2D Point, const FGHBuildRequest& Start)
    {
        LastPoint = Point;
        Frame = FDragFrame::AtPress(Start);
        Ray = {};
    }

    FVector2D FBuildGesture::Consume(FVector2D Point, double Pixels, double Scale)
    {
        if (Point.IntPoint() == LastPoint.IntPoint() || (!Active() && !Moved(LastPoint,Point,Pixels,Scale)))
            return FVector2D::ZeroVector;
        const auto Delta = Point-LastPoint;
        LastPoint = Point;
        return Delta;
    }
}
