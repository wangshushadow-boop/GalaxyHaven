#include "Planet/GHWorkPose.h"
#include "Animation/GHLimb.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    // 后滚单独编排蹲身、抱膝、过肩、先后落脚。只有骨架翻转，胶囊和视角始终保持竖直。
    bool FWorkPose::BackRoll(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, float Phase,
        Animation::FPoseTrace& Trace)
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        float Yaw, Progress;
        if (!Pawn || !Pawn->GetBackRoll(Phase,Yaw,Progress) || !Mesh.GetSkeletalMeshAsset()) return false;
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        const auto& Ref = Bones.GetRefBonePose();
        const auto Id = [&](const TCHAR* Name) { return Bones.FindBoneIndex(Name); };
        const int32 Hip = Id(TEXT("pelvis")), Chest = Id(TEXT("spine_05")), Head = Id(TEXT("head"));
        if (Pose.Num()!=Ref.Num() || Hip<=0 || Chest<=Hip || Head<=Chest) return false;
        Trace.Clip = TEXT("BackRoll");
        Trace.Phase = Phase;
        Trace.Weight = FMath::SmoothStep(0.f,.18f,Phase)*(1.f-FMath::SmoothStep(.76f,1.f,Phase));
        if (Trace.Weight <= 0.f) return true;

        const double P = Progress;
        const auto Ease = [P](double A, double B) { return FMath::SmoothStep(A,B,P); };
        const double Tuck = Ease(.06,.27)*(1.-Ease(.68,.94));
        const double Shoulder = Ease(.22,.45)*(1.-Ease(.56,.76));
        const double Plant = Ease(.56,.72)*(1.-Ease(.78,.94));
        const double Turn = FMath::Clamp((P-.06)/.86,0.,1.);
        const double Angle = UE_TWO_PI*FMath::Lerp(Turn,FMath::SmoothStep(0.,1.,Turn),.32);
        // 网格 +Y 朝前。斜后滚只在收身时转向运动平面，过肩时让头偏离支撑线。
        const FQuat Frame = FQuat(FVector::UpVector,Yaw*Tuck) * FQuat(FVector::ForwardVector,Angle) *
            FQuat(FVector::RightVector,.32*Shoulder);
        const FVector Side = Frame.GetAxisX();
        Animation::FLimb Arms[] = {
            {Id(TEXT("upperarm_l")),Id(TEXT("lowerarm_l")),Id(TEXT("hand_l")),FVector::ZeroVector,FVector::ZeroVector},
            {Id(TEXT("upperarm_r")),Id(TEXT("lowerarm_r")),Id(TEXT("hand_r")),FVector::ZeroVector,FVector::ZeroVector}
        };
        for (auto& Arm : Arms)
            if (Arm.First<=Chest || Arm.Middle<=Arm.First || Arm.End<=Arm.Middle) return false;

        // 在参考骨长上构造整套局部姿势，避免跑步时的摆臂和跨步混入翻滚中段。
        TArray<FTransform,TInlineAllocator<192>> Target(Pose);
        struct FSupport { int32 Index; double Radius; };
        TArray<FSupport,TInlineAllocator<24>> Supports;
        TArray<int32,TInlineAllocator<192>> Chain;
        double BaseFloor = 1.e6;
        for (int32 I=Hip; I<Pose.Num(); ++I)
        {
            if (I!=Hip && !Bones.BoneIsChildOf(I,Hip)) continue;
            Chain.Add(I);
            auto& Bone = Target[I];
            const int32 Parent = Bones.GetParentIndex(I);
            Bone = Ref[I]*Target[Parent];
            const FName Name = Bones.GetBoneName(I);
            double Bend = 0., Radius = 0.;
            if (I==Hip)
            {
                Bone.SetRotation(Frame*Bone.GetRotation());
                Bone.SetLocation(Frame.RotateVector(FVector(0,-8,-23)));
                Radius = 15.;
            }
            else if (Name==TEXT("thigh_l") || Name==TEXT("thigh_r"))
            {
                Bend = 75.+30.*Tuck+(Name==TEXT("thigh_l") ? -17. : 9.)*Plant;
                Radius = 9.;
            }
            else if (Name==TEXT("calf_l") || Name==TEXT("calf_r"))
            {
                Bend = -119.-26.*Tuck+(Name==TEXT("calf_l") ? 21. : 0.)*Plant;
                Radius = 9.;
            }
            else if (Name==TEXT("foot_l") || Name==TEXT("foot_r")) { Bend = 42.-19.*Tuck; Radius = 9.; }
            else if (Name==TEXT("ball_l") || Name==TEXT("ball_r")) Radius = 4.;
            else if (Name==TEXT("spine_01") || Name==TEXT("spine_03") || I==Chest)
            {
                Bend = -9.-6.*Tuck;
                Radius = 16.;
            }
            else if (Name==TEXT("neck_01")) Bend = -12.-26.*Tuck;
            else if (I==Head) { Bend = -9.*Tuck; Radius = 13.; }
            if (Bend!=0.) Bone.SetRotation(FQuat(Side,FMath::DegreesToRadians(Bend))*Bone.GetRotation());
            for (int32 K=0; K<2; ++K)
            {
                auto& Arm = Arms[K];
                const double Sign = K==0 ? 1. : -1.;
                if (I==Arm.First)
                {
                    Arm.Target = Target[Chest].GetLocation() +
                        Frame.RotateVector(FVector(Sign*29.,29.-17.*Tuck, -23.+36.*Tuck));
                    Arm.Pole = Sign*Side + Frame.RotateVector(FVector(0,.85,-.35));
                    Arm.Solve(Bone,Ref);
                    Radius = 10.;
                }
                else if (I==Arm.Middle) { Bone.SetRotation(Arm.MiddleTurn); Radius = 7.; }
                else if (I==Arm.End) Radius = 6.;
            }
            if (Radius>0.)
            {
                Supports.Add({I,Radius});
                BaseFloor = FMath::Min(BaseFloor,Pose[I].GetLocation().Z-Radius);
            }
        }

        // 先混合再贴地，避免起身时膝盖尚未伸直、骨盆已经抬起而滑脚。
        for (int32 K=Chain.Num()-1; K>=0; --K)
        {
            const int32 I = Chain[K];
            const int32 Parent = Bones.GetParentIndex(I);
            auto Local = Pose[I].GetRelativeTransform(Pose[Parent]);
            Local.BlendWith(Target[I].GetRelativeTransform(Target[Parent]),Trace.Weight);
            Pose[I] = Local;
        }
        for (int32 I : Chain) Pose[I] *= Pose[Bones.GetParentIndex(I)];
        double Floor = 1.e6;
        for (const auto& Part : Supports)
            Floor = FMath::Min(Floor,Pose[Part.Index].GetLocation().Z-Part.Radius);
        const FVector Shift(0,0,BaseFloor*(1.-Trace.Weight)-Floor);
        for (int32 I : Chain) Pose[I].AddToTranslation(Shift);
        return true;
    }
}
