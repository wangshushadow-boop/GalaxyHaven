#include "Inventory/SGHSuitPreview.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Galaxy/GHChartStyle.h"

namespace GH::Pack
{
    void SSuitPreview::Construct(const FArguments&, TWeakObjectPtr<UGHInventoryComponent> Inventory)
    {
        Bag = Inventory;
        SetVisibility(EVisibility::HitTestInvisible);
        Portrait.ImageSize = FVector2f(206,298);
        ChildSlot
        [
            SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
            [SNew(STextBlock).ColorAndOpacity(ChartStyle::Muted).Text(INVTEXT("登陆后预览角色"))
                .Visibility_Lambda([this]{ return Camera.IsValid() ? EVisibility::Hidden : EVisibility::Visible; })]
        ];
    }

    SSuitPreview::~SSuitPreview()
    {
        if (Camera.IsValid()) Camera->DestroyComponent();
    }

    void SSuitPreview::Tick(const FGeometry&, double Now, float)
    {
        const auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (!Pawn || !Pawn->GetMesh()->GetSkeletalMeshAsset()) return;
        if (Camera.IsValid() && Camera->GetOwner() != Pawn) Camera->DestroyComponent();
        if (!Camera.IsValid())
        {
            Target.Reset(NewObject<UTextureRenderTarget2D>());
            Target->ClearColor = FLinearColor::Black;
            Target->RenderTargetFormat = RTF_RGBA16f;
            Target->InitAutoFormat(412,596);
            Portrait.SetResourceObject(Target.Get());
            auto* Capture = NewObject<USceneCaptureComponent2D>(Pawn);
            Capture->bCaptureEveryFrame = false;
            Capture->bCaptureOnMovement = false;
            Capture->TextureTarget = Target.Get();
            Capture->CaptureSource = SCS_SceneColorHDR;
            Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
            Capture->ShowFlags.SetAtmosphere(false);
            Capture->ShowFlags.SetFog(false);
            Capture->ShowFlags.SetMotionBlur(false);
            Capture->ShowFlags.SetEyeAdaptation(false);
            Capture->FOVAngle = 20.f;
            Capture->RegisterComponent();
            Camera = Capture;
            LastFrame = 0;
        }
        // 背包隐藏时 Slate 不会 Tick。静止画面复用上一帧，只在重新打开或换装时刷新。
        const uint8 Next = Pawn->Hands().HeldEntry();
        const uint16 Mask = Pawn->Hands().Appearance();
        const double Gap = Now - LastFrame;
        LastFrame = Now;
        if (Gap <= .18 && Next == Held && Mask == Worn) return;
        Held = Next;
        Worn = Mask;
        const FVector Up = Pawn->GetActorUpVector();
        const FVector Direction = Pawn->GetActorForwardVector().RotateAngleAxis(32,Up);
        const FVector Center = Pawn->GetActorLocation() - Up * 4;
        const FVector Eye = Center + Direction * 402 + Up * 24;
        Camera->SetWorldLocationAndRotation(Eye,FRotationMatrix::MakeFromXZ(Center-Eye,Up).ToQuat());
        Camera->ClearShowOnlyComponents();
        Camera->ShowOnlyActorComponents(Pawn);
        Camera->CaptureScene();
    }

    int32 SSuitPreview::OnPaint(const FPaintArgs& Args,const FGeometry& Geo,const FSlateRect& Clip,
        FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle& Style,bool Enabled) const
    {
        Layer = SCompoundWidget::OnPaint(Args,Geo,Clip,Out,Layer,Style,Enabled) + 1;
        const float W = Geo.GetLocalSize().X, H = Geo.GetLocalSize().Y;
        if (Camera.IsValid())
        {
            // SceneColor 的 A 通道保存反向不透明度。Slate 合成时还原，人物外侧直接透出背包。
            const FVector2f Size(H * 206.f/298.f,H);
            FSlateDrawElement::MakeBox(Out,Layer++,Geo.ToPaintGeometry(Size,FSlateLayoutTransform(FVector2f((W-Size.X)*.5f,0))),
                &Portrait,ESlateDrawEffect::InvertAlpha);
        }
        const auto Line = [&](TArray<FVector2f> Points, float Width, float Opacity)
        {
            FSlateDrawElement::MakeLines(Out,Layer,Geo.ToPaintGeometry(),MoveTemp(Points),
                ESlateDrawEffect::None,ChartStyle::Cyan.CopyWithNewOpacity(Opacity),true,Width);
        };
        for (int32 Side : {0,1})
            for (int32 Row = 0; Row < 4; ++Row)
            {
                const float Y = (Row+.5f)*H/4;
                const float X = Side ? W : 0, Sign = Side ? -1 : 1;
                const FVector2f End(X+Sign*(Row==0 ? 67 : 54),Y+(Row<2 ? 14 : -16));
                Line({{X,Y},{X+Sign*30,Y},End},1.f,.78f);
                Line({End-FVector2f(1.6f,0),End+FVector2f(1.6f,0)},3.f,1.f);
            }
        for (float R : {81.f,95.f})
        {
            TArray<FVector2f> Ring;
            for (int32 I = 0; I <= 56; ++I)
            {
                const float Angle = I * UE_TWO_PI / 56.f;
                Ring.Emplace(W*.5f + R*FMath::Cos(Angle),H-13 + R*.12f*FMath::Sin(Angle));
            }
            Line(MoveTemp(Ring),1.4f,R > 90 ? .32f : .83f);
        }
        return Layer;
    }
}
