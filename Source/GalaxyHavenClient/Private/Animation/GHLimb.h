#pragma once

#include "CoreMinimal.h"

namespace GH::Animation
{
    // 按给定姿势的骨长解两段关节，目标和弯曲方向均使用组件空间。
    struct FLimb
    {
        int32 First, Middle, End;
        FVector Target, Pole;
        FQuat MiddleTurn = FQuat::Identity;
        FQuat EndTurn = FQuat::Identity;

        void Solve(FTransform& Root, const TArray<FTransform>& Ref)
        {
            const FTransform Joint = Ref[Middle] * Root;
            Solve(Root,Joint,Ref[End]*Joint);
        }

        void Solve(FTransform& Root, const FTransform& Joint, const FTransform& Tip)
        {
            const FVector Upper = Joint.GetLocation() - Root.GetLocation();
            const FVector Lower = Tip.GetLocation() - Joint.GetLocation();
            const FVector Offset = Target - Root.GetLocation();
            const double A = Upper.Size(), B = Lower.Size();
            const double D = FMath::Clamp(Offset.Size(),FMath::Abs(A-B)+.1,A+B-.1);
            const double Along = (A*A-B*B+D*D)/(2.*D);
            const FVector Direction = Offset.GetSafeNormal(UE_SMALL_NUMBER,Upper.GetSafeNormal());
            FVector Bend = FVector::VectorPlaneProject(Pole,Direction);
            if (!Bend.Normalize())
            {
                const FVector Side = FMath::Abs(Direction.Y) < .9 ? FVector::RightVector : FVector::UpVector;
                Bend = FVector::VectorPlaneProject(Side,Direction).GetSafeNormal();
            }
            const FVector Mid = Direction*Along + Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
            const FQuat Swing = FQuat::FindBetweenVectors(Upper,Mid);
            Root.SetRotation((Swing*Root.GetRotation()).GetNormalized());
            const FQuat Fold = FQuat::FindBetweenVectors(Swing.RotateVector(Lower),Direction*D-Mid);
            MiddleTurn = (Fold*Swing*Joint.GetRotation()).GetNormalized();
            if (EndTurn == FQuat::Identity) EndTurn = Tip.GetRotation();
        }
    };
}
