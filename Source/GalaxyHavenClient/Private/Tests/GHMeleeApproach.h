#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/ArcheryInput.h"

namespace GH::MeleeTests
{
    // 仅通过地表视图的 W、S 和鼠标转向接近目标。等待制动、身体朝向及移动复制稳定后才出招。
    struct FApproach
    {
        FKey Held;
        double Settled = 0.;
        double Distance = 0.;
        double Yaw = 0.;

        void Stop()
        {
            if (Held.IsValid() && FSlateApplication::IsInitialized()) ArcheryInput::Key(Held,false);
            Held = EKeys::Invalid;
        }

        ~FApproach() { Stop(); }

        bool Ready(const AGHPlanetCharacter& Local, const AActor& Target, double Range = 125.,
            double Tolerance = 20., double Side = 0.)
        {
            const FVector Up = Local.GetActorUpVector();
            const FVector Delta = FVector::VectorPlaneProject(Target.GetActorLocation()-Local.GetActorLocation(),Up);
            Distance = Delta.Size();
            const FVector Facing = FVector::VectorPlaneProject(Local.GetControlRotation().Vector(),Up).GetSafeNormal();
            // 双人合作时从两侧接近，避免两个胶囊争用同一处站位。
            const FVector Goal = Distance > Range+Tolerance ? Delta.RotateAngleAxis(Side,Up) : Delta;
            Yaw = FMath::Atan2(Goal.Dot(Up.Cross(Facing)),Goal.Dot(Facing));
            const double Speed = FVector::VectorPlaneProject(Local.GetVelocity(),Up).Size();
            const double Offset = Distance - Range;
            // 后退调整距离后要迈步转回目标，单独转动镜头不会改变近战方向。
            const bool bTurn = GH::Planet::CanMelee(Local.HeldItem()) &&
                Local.GetActorForwardVector().Dot(Delta.GetSafeNormal()) < .95;
            if (FMath::Abs(Yaw) > .05)
            {
                const double Gain = GH::Debug::Read(Local.GetWorld(),EGHParam::Sensitivity);
                ArcheryInput::Move({Yaw/(.006*Gain),0.});
            }

            // 接近时为制动留空间，速度已降下来仍在目标区间外则微调。
            if (Held.IsValid())
            {
                const double Remaining = Held == EKeys::W ? Offset : -Offset;
                // 松键和移动组件消费输入分属不同阶段。低帧时多留一帧制动距离，
                // 近处微调见到速度就松键，停稳后再读实际位置，避免 W/S 来回越界。
                const double Frame = FMath::Min(FApp::GetDeltaTime(),.08);
                const bool bNudge = Frame>.022 && Remaining<40. && Speed>8. && Speed<250.;
                if (bNudge || Remaining<=Speed*FMath::Max(.04,2.*Frame) || FMath::Abs(Yaw)>.7) Stop();
            }
            else if (Speed < 8. && (FMath::Abs(Offset)>Tolerance || bTurn) && FMath::Abs(Yaw) < .12)
            {
                const FKey Key = Offset >= -Tolerance ? EKeys::W : EKeys::S;
                if (ArcheryInput::Key(Key,true)) Held = Key;
            }
            if (Held.IsValid() || Speed > 8. || bTurn || FMath::Abs(Offset)>Tolerance || FMath::Abs(Yaw) > .05)
            {
                Settled = 0.;
                return false;
            }
            const double Now = FPlatformTime::Seconds();
            if (!Settled) Settled = Now;
            return Now-Settled >= .16;
        }
    };
}
#endif
