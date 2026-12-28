#include "Camera/GHPortraitCamera.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"

FGHPortraitCamera::~FGHPortraitCamera()
{
    if (Capture.IsValid()) Capture->DestroyComponent();
}

UTextureRenderTarget2D* FGHPortraitCamera::Update(AActor* Subject, bool bRefresh)
{
    if (Capture.IsValid() && Capture->GetOwner() != Subject)
    {
        Capture->DestroyComponent();
        Capture.Reset();
    }
    if (!Subject) return nullptr;
    if (!Capture.IsValid())
    {
        auto* Target = NewObject<UTextureRenderTarget2D>();
        Target->ClearColor = FLinearColor::Black;
        Target->RenderTargetFormat = RTF_RGBA16f;
        Target->InitAutoFormat(412,596);
        Capture = NewObject<USceneCaptureComponent2D>(Subject);
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->TextureTarget = Target;
        Capture->CaptureSource = SCS_SceneColorHDR;
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        Capture->ShowFlags.SetAtmosphere(false);
        Capture->ShowFlags.SetFog(false);
        Capture->ShowFlags.SetMotionBlur(false);
        Capture->ShowFlags.SetEyeAdaptation(false);
        Capture->FOVAngle = 20.f;
        Capture->RegisterComponent();
    }
    else if (!bRefresh) return Capture->TextureTarget;
    const FVector Up = Subject->GetActorUpVector();
    const FVector Direction = Subject->GetActorForwardVector().RotateAngleAxis(32,Up);
    const FVector Center = Subject->GetActorLocation() - Up * 4;
    const FVector Eye = Center + Direction * 402 + Up * 24;
    Capture->SetWorldLocationAndRotation(Eye,FRotationMatrix::MakeFromXZ(Center-Eye,Up).ToQuat());
    Capture->ClearShowOnlyComponents();
    Capture->ShowOnlyActorComponents(Subject);
    Capture->CaptureScene();
    return Capture->TextureTarget;
}
