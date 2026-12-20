#include "Planet/GHWorkPose.h"
#include "Animation/GHAnimLibrary.h"
#include "Components/SkeletalMeshComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"

namespace GH::Planet
{
    namespace
    {
        float Envelope(float Phase, float In, float Out)
        {
            return (In > 0 ? FMath::SmoothStep(0.f,In,Phase) : 1.f) *
                (Out > 0 ? FMath::SmoothStep(0.f,Out,1.f-Phase) : 1.f);
        }
    }

    void FWorkPose::Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, const Animation::FPoseInput& Input,
        const Animation::FPosePlan& Plan, Animation::FAnimLibrary& Library, Animation::FPoseTrace& Trace)
    {
        using namespace GH::Animation;
        const auto* World = Mesh.GetWorld();
        if (Life != Input.Action.Life)
        {
            *this = {};
            Life = Input.Action.Life;
        }
        const bool bOccupied = Plan.Base != EBase::Travel || Plan.Upper == EUpper::Combat || Input.bUsing;
        if (bOccupied)
        {
            CarryWeight = 0;
            if (Input.Gesture != EGHWorkGesture::None) Suppressed = Input.GestureId;
        }
        if (!Input.bUsing) LastToolPhase = -1;
        const auto Sample = [&](FName Clip, float Phase, float Weight, float Legs, const FQuat& Turn = FQuat::Identity)
        {
            Trace.Phase = Phase;
            if (Library.Blend(Mesh,Pose,Clip,Phase,Weight,Legs,Turn))
            {
                Trace.Clip = Clip;
                Trace.Weight = Weight;
                return true;
            }
            Trace.Reason = Library.Has(Clip) ? TEXT("Skeleton") : TEXT("MissingClip");
            return false;
        };

        if (Plan.Base == EBase::Roll)
        {
            if (BackRoll(Mesh,Pose,Input.TravelPhase,Trace)) return;
            Sample(TEXT("Roll"),Input.TravelPhase,Envelope(Input.TravelPhase,
                Library.BlendIn(TEXT("Roll")),Library.BlendOut(TEXT("Roll"))),1.f);
            return;
        }
        if (bOccupied && Plan.Upper != EUpper::Tool) return;
        const bool bGesture = Plan.Upper == EUpper::Gesture && Input.GestureDuration > 0 &&
            Input.GestureId != Suppressed;
        const float Phase = Input.bUsing ? Input.ToolPhase :
            bGesture ? Input.GestureAge / Input.GestureDuration : 0.f;
        if ((Input.bUsing && (LastToolPhase < 0 || LastToolPhase > Phase)) ||
            (bGesture && Input.GestureId != GestureId))
        {
            BlendIn = GH::Debug::Read(World,EGHParam::AnimWorkBlendIn);
            MineOut = GH::Debug::Read(World,EGHParam::AnimMineBlendOut);
            Rate = GH::Debug::Read(World,EGHParam::AnimMineRate);
            if (bGesture) GestureId = Input.GestureId;
        }
        if (Input.bUsing) LastToolPhase = Phase;
        // 网格空间的 +Z 沿当地竖直方向，+Y 沿前向。
        if (Input.bUsing || (bGesture && Input.Gesture == EGHWorkGesture::Mine && Input.Item == EGHHeldItem::Pickaxe))
        {
            if (Input.Item != EGHHeldItem::Pickaxe) return;
            const FVector Aim = Mesh.GetComponentTransform().InverseTransformPosition(Input.Target) - FVector(0,0,130);
            if (Input.bUsing || (Aim.Y > 0 && FMath::Abs(Aim.X) <= Aim.Y))
            {
                const float Weight = Envelope(Phase,BlendIn,MineOut);
                const double Yaw = FMath::Clamp(FMath::Atan2(-Aim.X,Aim.Y),-1.12,1.12);
                const double Pitch = FMath::Clamp(FMath::Atan2(Aim.Z,Aim.Size2D())+.35,-.45,.65);
                const FQuat Turn = FQuat(FVector::UpVector,Yaw*Weight) *
                    FQuat(FVector::ForwardVector,Pitch*Weight*FMath::SmoothStep(.55f,.80f,Phase));
                if (Sample(TEXT("Mine"),FMath::Min(1.f,Phase*Rate),Weight,0.f,Turn) || Input.bUsing) return;
            }
        }

        if (Input.bCarrying || CarryWeight > 0)
        {
            CarryWeight = FMath::FInterpConstantTo(CarryWeight,Input.bCarrying ? 1.f : 0.f,Input.Delta,
                float(GH::Debug::Read(World,EGHParam::AnimCarrySpeed)));
            const float Period = Library.Length(TEXT("Carry"));
            if (Period > 0 && CarryWeight > 0)
                Sample(TEXT("Carry"),FMath::Frac(World->GetTimeSeconds()/Period),CarryWeight,0.f);
            else if (Period <= 0) Trace.Reason = TEXT("MissingCarry");
        }
        if (!bGesture || Phase >= 1.f) return;
        const bool bOperate = Input.Gesture == EGHWorkGesture::Operate;
        const bool bPickup = !bOperate && Input.Gesture != EGHWorkGesture::Place;
        const float Start = GH::Debug::Read(World,EGHParam::AnimLegFadeStart);
        const float End = GH::Debug::Read(World,EGHParam::AnimLegFadeEnd);
        const float Legs = Input.bLegs && !bOperate ? 1.f - FMath::SmoothStep(Start,End,Input.Speed) : 0.f;
        const FName Clip = bOperate ? TEXT("Carry") : bPickup ? TEXT("Pickup") : TEXT("Place");
        const float Weight = Envelope(Phase,BlendIn,Library.BlendOut(Clip));
        // 合成在身前短暂合手。没有独立制作片时用持物姿态过渡，不向远处机器转身。
        Sample(Clip,Phase,Weight,Legs);
    }
}
