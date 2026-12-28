#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Tests/GHSlateTest.h"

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

    bool PointerAt(FVector2D UV, bool bDown, FKey Button)
    {
        auto& Slate = FSlateApplication::Get();
        const auto View = SlateTests::PlanetView();
        if (!View || View->IsMouseLook()) return false;
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = View->GetCachedGeometry();
        const FVector2D Point = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*UV);
        auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
        if (!Path.ContainsWidget(View.Get())) return false;
        const uint32 Cursor = FSlateApplication::CursorPointerIndex;
        if (bDown)
            Slate.RoutePointerDownEvent(Path,FPointerEvent(Cursor,Point,Point,{Button},Button,0,FModifierKeysState()));
        else
            Slate.RoutePointerUpEvent(Path,FPointerEvent(Cursor,Point,Point,{},Button,0,FModifierKeysState()));
        return true;
    }

    bool Move(FVector2D Delta)
    {
        return Pointer(EKeys::Invalid,false,Delta);
    }

    // 准星对准时弓口仍可能被遮挡。只预检本地出箭方向，实箭仍由专服结算。
    bool ClearShot(const AGHPlanetCharacter& Shooter, const AGHBeast& Target)
    {
        const auto& Bow = Shooter.Ranged();
        const auto* World = Shooter.GetWorld();
        double Distance;
        return GH::Archery::Trace(Shooter, Bow.ShotOrigin(), Bow.BowPoseDirection().GetSafeNormal(),
            GH::Debug::Read(World, EGHParam::BowRange), GH::Debug::Read(World, EGHParam::BowRadius), Distance) == &Target;
    }

    bool Aim(APlayerController& PC, FVector Target, double ToleranceCm)
    {
        const auto* Camera = Cast<ACameraActor>(PC.GetViewTarget());
        const APawn* Pawn = PC.GetPawn();
        if (!Camera || !Pawn) return false;
        // 长弓准星高于视口中心。按松弦使用的屏幕位置反投影，远处目标才不会从箭下穿过。
        int32 Width, Height;
        PC.GetViewportSize(Width, Height);
        FVector Eye, Ray;
        if (Width <= 0 || Height <= 0 ||
            !PC.DeprojectScreenPositionToWorld(Width * .5f, Height * SGHPlanetView::BowReticleY, Eye, Ray))
            return false;
        const FVector Offset = Target-Eye;
        if (Offset.Dot(Ray)>0. && Offset.Cross(Ray).Size() <= ToleranceCm) return true;

        // 反投影读取玩家相机缓存。若本帧刚转过镜头，用实时姿态估计下一帧残差，
        // 不对同一偏差连续发两次鼠标位移。上方的命中判断仍只看实际准星射线。
        FVector CachedEye;
        FRotator CachedLook;
        PC.GetPlayerViewPoint(CachedEye, CachedLook);
        Ray = Camera->GetActorQuat().RotateVector(CachedLook.UnrotateVector(Ray));
        Eye = Camera->GetActorLocation();
        const FVector Up = Pawn->GetActorUpVector();
        const FVector Right = Up.Cross(Ray).GetSafeNormal();
        const FVector Forward = Right.Cross(Up);
        const FVector Pivot = Eye + Ray*(Pawn->GetActorLocation()-Eye).Dot(Ray);
        const FVector To = Target-Pivot;
        const double Yaw = FMath::Atan2(To.Dot(Right),To.Dot(Forward));
        const double Pitch = FMath::Atan2(To.Dot(Up),FVector::VectorPlaneProject(To,Up).Size()) -
            FMath::Asin(Ray.Dot(Up));
        using Setting = GH::Options::EId;
        const auto* Settings = UGHPlayerSettings::For(PC.GetWorld());
        if (!Settings) return false;
        const bool bZoom = FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::RightMouseButton);
        const double Gain = Settings->Get(Setting::Sensitivity) * (bZoom ? Settings->Get(Setting::AimSensitivity) : 1.);
        const double X = Yaw / (.006 * Gain);
        const double Y = -Pitch / (.005 * Gain * Settings->Get(Setting::Vertical));
        Move({Settings->On(Setting::InvertX) ? -X : X, Settings->On(Setting::InvertY) ? -Y : Y});
        if (GFrameCounter % 120 == 0)
            UE_LOG(LogTemp, Display, TEXT("Archery aim range=%.1f yaw=%.4f pitch=%.4f"), Offset.Size(), Yaw, Pitch);
        return false;
    }
}
#endif
