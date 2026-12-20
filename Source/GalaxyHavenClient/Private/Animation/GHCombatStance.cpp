#include "Animation/GHCombatPose.h"
#include "Animation/GHLimb.h"
#include "Planet/GHExplorerSuit.h"
#include "ReferenceSkeleton.h"

namespace GH::Animation
{
    // 用同一副骨架摆出完整架势。四刀共用蓄力轨迹，格挡和缺片时也使用稳定的支撑脚。
    void FCombatPose::ApplyStance(const FReferenceSkeleton& Bones, TArray<FTransform>& Local, float Weight,
        const FSample& S, bool bSwordStance) const
    {
        if (Weight <= 0.f) return;
        const auto& Ref = Bones.GetRefBonePose();
        const int32 Pelvis = Links[0].Index;
        const int32 Chest = Bones.FindBoneIndex(TEXT("spine_05"));
        const bool Guard = bSwordStance && S.Motion == EGHMotion::Guard;
        const double Draw = bSwordStance ? S.Coil : 0.;
        const double Breath = bSwordStance ? S.Breath : 0.;
        const double Travel = Stride.Size();
        const double Support = FMath::Sin(StepPhase)*Travel;
        const double HipTurn = .08 + .17*Draw + .085*Support;
        const double TorsoTurn = .25*Draw;
        const double Lean = .045 + .09*Draw;
        const FVector Up = FVector::UpVector;
        // Quinn 沿 +Y 向前。左脚在前，收剑时重心移向右后脚，呼吸不改变落脚点。
        FLimb Limbs[] = {
            {Bones.FindBoneIndex(TEXT("thigh_l")),Bones.FindBoneIndex(TEXT("calf_l")),
                Bones.FindBoneIndex(TEXT("foot_l")),{16,15,0},{.22,1,0}},
            {Bones.FindBoneIndex(TEXT("thigh_r")),Bones.FindBoneIndex(TEXT("calf_r")),
                Bones.FindBoneIndex(TEXT("foot_r")),{-17,-14,0},{-.42,1,0}},
            {Bones.FindBoneIndex(TEXT("upperarm_l")),Bones.FindBoneIndex(TEXT("lowerarm_l")),
                Bones.FindBoneIndex(TEXT("hand_l")),{24-5*Draw,10+34*Draw,-39+33*Draw},{.7,-.25,-1}},
            {Bones.FindBoneIndex(TEXT("upperarm_r")),Bones.FindBoneIndex(TEXT("lowerarm_r")),
                Bones.FindBoneIndex(TEXT("hand_r")),{-34-9*Draw,5-11*Draw,-43+49*Draw+Breath},{-.8,-.95,-1}}
        };
        if (Guard)
        {
            // 护手举到胸前，左手收在剑身后方。
            Limbs[2].Target = FVector(14,26,-4);
            Limbs[3].Target = FVector(-22,39,-7);
        }
        // 蓄力和格挡共用小步移动。支撑脚后蹬，另一脚抬起向前，髋部同步转移重心。
        if (Travel > .001)
        {
            const double Across = FMath::Cos(StepPhase);
            const FVector Step(Stride.X*Across*10.,Stride.Y*Across*25.-10.*Travel,0.);
            Limbs[0].Target += Step;
            Limbs[1].Target -= Step;
            Limbs[0].Target.Z = 13.*FMath::Square(FMath::Min(0.,Support));
            Limbs[1].Target.Z = 13.*FMath::Square(FMath::Max(0.,Support));
        }
        const int32 Count = bSwordStance && Chest > 0 ? 4 : 2;
        for (int32 K = 0; K < Count; ++K)
        {
            auto& Limb = Limbs[K];
            if (Limb.First <= 0 || Limb.Middle <= 0 || Limb.End <= 0 ||
                Bones.GetParentIndex(Limb.Middle) != Limb.First || Bones.GetParentIndex(Limb.End) != Limb.Middle)
            {
                Limb.First = Limb.Middle = Limb.End = INDEX_NONE;
                continue;
            }
            if (K < 2)
            {
                const FTransform Foot = Ref[Limb.End] * Ref[Limb.Middle] * Ref[Limb.First] * Ref[Pelvis];
                Limb.Target.Z += Foot.GetLocation().Z;
                Limb.EndTurn = FQuat(Up,K == 0 ? -.08 : .32) * Foot.GetRotation();
            }
        }

        TArray<FTransform,TInlineAllocator<192>> Target;
        Target.SetNum(Ref.Num());
        Target[Links[0].Parent] = FTransform::Identity;
        for (const auto& Link : Links)
        {
            const int32 I = Link.Index;
            auto& Bone = Target[I];
            const auto& Parent = Target[Link.Parent];
            Bone = Ref[I] * Parent;
            if (I == Pelvis)
            {
                Bone.AddToTranslation(FVector(-2.*Draw+2.4*Support,-3.*Draw,
                    -4.-3.*Draw+.45*Breath-2.*Travel+1.6*Support*Support));
                Bone.SetRotation(FQuat(Up,HipTurn)*Bone.GetRotation());
            }
            else if (Link.Joint == EJoint::Spine || I == Chest)
            {
                const auto Turn = FQuat(Up,TorsoTurn*.5) * FQuat(FVector::ForwardVector,-Lean*.5);
                Bone.SetRotation(Turn*Bone.GetRotation());
            }
            else if (Link.Joint == EJoint::Neck)
            {
                const auto Look = FQuat(Up,-.9*(HipTurn+TorsoTurn)) * FQuat(FVector::ForwardVector,.8*Lean);
                Bone.SetRotation(Look*Bone.GetRotation());
            }
            for (int32 K = 0; K < Count; ++K)
            {
                auto& Limb = Limbs[K];
                if (I == Limb.First)
                {
                    if (K >= 2) Limb.Target += Target[Chest].GetLocation();
                    Limb.Solve(Bone,Ref);
                }
                else if (I == Limb.Middle) Bone.SetRotation(Limb.MiddleTurn);
                else if (I == Limb.End && K < 2) Bone.SetRotation(Limb.EndTurn);
                else if (I == Limb.End && K == 3)
                {
                    // 从髋外沿右侧提剑，手臂不穿过胸口或背包。
                    const FVector Axis = Guard ? FVector(.82,.24,.52) : FVector(-.8,-.64,-.32+1.31*Draw);
                    const FVector Forearm = Bone.GetLocation()-Parent.GetLocation();
                    const auto Blade = FRotationMatrix::MakeFromZX(-Axis,-Forearm).ToQuat();
                    const auto Grip = GH::Planet::FExplorerSuit::Grip(EGHHeldItem::Sword).GetRotation();
                    Bone.SetRotation((Blade*Grip.Inverse()).GetNormalized());
                }
            }
            Local[I].BlendWith(Bone.GetRelativeTransform(Parent),Weight);
        }
    }
}
