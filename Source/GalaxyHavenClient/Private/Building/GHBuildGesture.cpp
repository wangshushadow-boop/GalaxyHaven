#include "Building/GHBuildGesture.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"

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
        ClearPreview();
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
        bMirror = !bMirror;
    }

    void FBuildAlignment::Preview(FQuat Facing, FVector LocalView)
    {
        Shown = Facing;
        if (!Basis) bPreferY = FMath::Abs(LocalView.X) > FMath::Abs(LocalView.Y);
    }

    FQuat FBuildAlignment::Visible() const
    {
        if (!Basis) return Shown.Get(FQuat::Identity);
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
        ClearPreview();
    }

    void FBuildAlignment::CyclePose(bool bReverse)
    {
        if (Poses.Num() < 2) return;
        // 按下第一下时固定接面的基准。后续姿态从原基准直接算，走动和多次轮换都不积累误差。
        if (!Basis) SetRotation(Visible());
        PoseIndex = (PoseIndex + (bReverse ? Poses.Num()-1 : 1)) % Poses.Num();
    }

    FVector FBuildAlignment::TiltAxis() const
    {
        // 绕水平横轴调坡度。整次按住 R 复用同一轴，越过竖直方向也不会反转。
        const auto Pose = Visible();
        return FVector::UpVector.Cross(Pose.GetAxisZ()).GetSafeNormal(1.e-8,
            bPreferY ? -Pose.GetAxisX() : Pose.GetAxisY());
    }

    void FBuildAlignment::Tilt(FVector Axis, int32 Degrees)
    {
        SetRotation((FQuat(Axis,FMath::DegreesToRadians(double(Degrees)))*Visible()).GetNormalized());
    }

    double FBuildAlignment::TiltDegrees() const
    {
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.,FMath::Abs(Visible().GetAxisZ().Z))));
    }

    void FBuildAlignment::Sample(const FPiece& Piece)
    {
        SetStock(Piece.Spec);
        SetRotation(Module::Orientation(Piece));
    }

    void FBuildAlignment::ResetRotation()
    {
        Basis.Reset();
        PoseIndex = 0;
        ClearPreview();
        bPreferY = bFree = false;
    }

    void FBuildAlignment::ChangeLayers(int32 Step)
    {
        Layers = FMath::Clamp(Layers+Step,1,Construction::MaxSide);
    }

    void FBuildAlignment::ApplyTo(FGHBuildRequest& Input, const TOptional<FGHBuildRequest>& Base) const
    {
        Input.bFreeAlign = Base ? Base->bFreeAlign : Free();
        if (Pattern == EGHBuildPattern::Span) return;
        Input.Twist = Base ? Base->Twist : Basis ? Visible() : FQuat::Identity;
        Input.bManualRotation = Base ? Base->bManualRotation : Basis.IsSet();
        Input.bMirror = Base ? Base->bMirror : bMirror;
    }

    FVector FBuildGesture::BatchAim(FVector Start, FVector End, EGHBuildPattern Pattern)
    {
        if (Pattern != EGHBuildPattern::Line) return End;
        // 末端射线只能沿首次拖向伸缩。客户端和专服据此独立复算同一条构件轴。
        if (DragNormal.IsZero()) DragNormal = Start.Cross(End).GetSafeNormal(1.e-12);
        return FVector::VectorPlaneProject(End,DragNormal).GetSafeNormal(1.e-12,Start);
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
