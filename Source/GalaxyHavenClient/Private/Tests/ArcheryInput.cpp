#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

namespace GH::ArcheryInput
{
    bool Key(FKey Code, bool bDown)
    {
        auto& Slate = FSlateApplication::Get();
        const FKeyEvent Event(Code,FModifierKeysState(),0,false,0,0);
        return bDown ? Slate.ProcessKeyDownEvent(Event) : Slate.ProcessKeyUpEvent(Event);
    }

    bool Tap(FKey Code)
    {
        const bool Accepted = Key(Code,true);
        Key(Code,false);
        return Accepted;
    }

    static bool Pointer(FKey Button, bool bDown, FVector2D Delta)
    {
        auto& Slate = FSlateApplication::Get();
        const auto View = Slate.GetKeyboardFocusedWidget();
        if (!View || View->GetType() != TEXT("SGHPlanetView") || !View->HasMouseCapture()) return false;
        const auto& Geo = View->GetCachedGeometry();
        const FVector2D P(Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f));
        auto Keys = Slate.GetPressedMouseButtons();
        if (bDown) Keys.Add(Button);
        else Keys.Remove(Button);
        const FPointerEvent Event(0,P,P-Delta,Keys,Button,0,FModifierKeysState());
        // 无人值守时使用已有的 Slate 捕获，不抢占操作系统光标。
        if (!Button.IsValid()) return Slate.ProcessMouseMoveEvent(Event);
        return bDown ? Slate.ProcessMouseButtonDownEvent(nullptr,Event) : Slate.ProcessMouseButtonUpEvent(Event);
    }

    bool Mouse(FKey Button, bool bDown)
    {
        return Pointer(Button,bDown,FVector2D::ZeroVector);
    }

    bool Move(FVector2D Delta)
    {
        return Pointer(EKeys::Invalid,false,Delta);
    }

    bool Aim(APlayerController& PC, FVector Target, double ToleranceCm)
    {
        const auto* Camera = Cast<ACameraActor>(PC.GetViewTarget());
        const APawn* Pawn = PC.GetPawn();
        if (!Camera || !Pawn || !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::RightMouseButton))
            return false;
        const FVector Eye = Camera->GetActorLocation(), Ray = Camera->GetActorForwardVector();
        const FVector Offset = Target-Eye;
        if (Offset.Dot(Ray)>0. && Offset.Cross(Ray).Size() <= ToleranceCm) return true;

        // 镜头绕肩部旋转，按当地水平面分解准星误差。每次只修正本帧看到的偏差，下一帧再读镜头。
        const FVector Up = Pawn->GetActorUpVector();
        const FVector Right = Up.Cross(Ray).GetSafeNormal();
        const FVector Forward = Right.Cross(Up);
        const FVector Pivot = Eye + Ray*(Pawn->GetActorLocation()-Eye).Dot(Ray);
        const FVector To = Target-Pivot;
        const double Yaw = FMath::Atan2(To.Dot(Right),To.Dot(Forward));
        const double Pitch = FMath::Atan2(To.Dot(Up),FVector::VectorPlaneProject(To,Up).Size()) -
            FMath::Asin(Ray.Dot(Up));
        const auto Read = [&PC](EGHParam Id){ return GH::Debug::Read(PC.GetWorld(),Id); };
        const double Gain = Read(EGHParam::Sensitivity)*Read(EGHParam::AimSensitivity);
        Move({Yaw/(.006*Gain), -Pitch/(.005*Gain*Read(EGHParam::VerticalSensitivity))});
        return false;
    }
}
#endif
