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

    FVector FGripDrag::Move(FVector Eye, FVector ScreenDelta)
    {
        // 在固定接面上反投影屏幕位移。接近平视时逐渐抑制深度修正，避免掠射角放大手抖。
        const FVector View = (Frame.Point-Eye).GetSafeNormal();
        const double Facing = View.Dot(Frame.Normal);
        const double Scale = ScreenDelta.Dot(Frame.Normal)*Facing/FMath::Max(Facing*Facing,.04);
        Raw = Frame.Slide(Raw,ScreenDelta-View*Scale);
        FVector Result = Raw;
        const FVector Normal = Frame.Rotation.UnrotateVector(Frame.Normal);
        const auto Abs = Normal.GetAbs();
        const int32 Depth = Abs.Z >= FMath::Max(Abs.X,Abs.Y) ? 2 : (Abs.X > Abs.Y ? 0 : 1);
        for (int32 I=0; I<3; ++I)
        {
            if (I == Depth) continue;
            const double Half = Frame.Half[I];
            const double Position = Raw[I]*Half;
            // 进入和离开使用不同距离。只吸附输出，原始鼠标位移不会被吸附消耗。
            const double Radius = Frame.Anchor ? FGripFrame::SnapCm : FMath::Min(2.,Half*.2);
            auto& Stop = Locked[I];
            const double Release = Frame.Anchor ? Radius*1.5 : 2.*Radius;
            if (Stop && FMath::Abs(Position-*Stop) > Release) Stop.Reset();
            if (!Stop)
            {
                const auto TrySnap = [&](double Value)
                {
                    if (FMath::Abs(Value) > Half+Module::ContactToleranceCm) return;
                    const double Distance = FMath::Abs(Value-Position);
                    if (Distance <= Radius && (!Stop || Distance < FMath::Abs(*Stop-Position)))
                        Stop = FMath::Clamp(Value,-Half,Half);
                };
                // 贴方材时沿用放置求解给出的接点，地表微调则参考邻件与自身边界。
                if (Frame.Anchor) TrySnap((*Frame.Anchor)[I]*Half);
                else
                {
                    if (Frame.SupportHalf[I] > 0.)
                    {
                        const double Flush = Half-Frame.SupportHalf[I];
                        TrySnap(Frame.Seat[I]);
                        TrySnap(Frame.Seat[I]+Flush);
                        TrySnap(Frame.Seat[I]-Flush);
                        TrySnap(Frame.Seat[I]+Half+Frame.SupportHalf[I]);
                        TrySnap(Frame.Seat[I]-Half-Frame.SupportHalf[I]);
                    }
                    TrySnap(0.);
                    TrySnap(-Half);
                    TrySnap(Half);
                }
            }
            if (Stop) Result[I] = *Stop/Half;
        }
        // 斜面上用主轴补偿吸附偏移，避免沿法线推离接面。
        const double Lift = ((Result-Raw)*Frame.Half).Dot(Normal);
        Result[Depth] = FMath::Clamp(Raw[Depth]-Lift/(Normal[Depth]*Frame.Half[Depth]),-1.,1.);
        return Result;
    }

    void FBuildAlignment::AdjustGrip(FGripDrag& Drag, FVector Eye, FVector ScreenDelta)
    {
        // 只刷新最近接点，拖动基准和未吸附的位置保持不变。
        if (Frame && Drag.Frame.Anchor) Drag.Frame.Anchor = Frame->Anchor;
        Grip.Bias = Drag.Frame.Bias;
        Grip.Local = Drag.Move(Eye,ScreenDelta);
        Grip.bManual = true;
    }

    void FBuildAlignment::ChangeLayers(int32 Step)
    {
        Layers = FMath::Clamp(Layers+Step,1,Construction::MaxSide);
    }

    void FBuildAlignment::ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const
    {
        if (Base) Input.SnapTargets = Base->SnapTargets;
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
