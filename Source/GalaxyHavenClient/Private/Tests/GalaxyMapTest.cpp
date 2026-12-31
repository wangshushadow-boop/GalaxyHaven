#include "UI/Galaxy/SGHGalaxyCanvas.h"
#include "Galaxy/GHGalaxyGameState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Camera/GHCameraProjection.h"
#include "Camera/CameraComponent.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Engine/LocalPlayer.h"
#include "Combat/GHImpactRouter.h"
#include "Building/GHPlacementSequence.h"
#include "Building/GHPartShape.h"
#include "Building/GHWinch.h"
#include "UI/GHUIStyle.h"
#include "Tests/GHPlanetChecks.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Tests/GHSlateTest.h"
#include "Tests/GHStockUITest.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerState.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeTerrain.h"
#include "PlanetNetworkChecks.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHPoseReady.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStarViewTest, "GalaxyHaven.Chart.Projection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHStarViewTest::RunTest(const FString&)
{
    FGHGalaxyChart Chart;
    Chart.Planets.AddDefaulted(2);
    Chart.Planets[1].Position = FVector2f(.25f, .5f);
    const FVector2f Size(800, 600);
    FGHStarView View;
    auto& ChartCamera = View.Camera;
    const auto Anchor = ChartCamera.Project(Chart.Planets[1].Position, Size);
    TestTrue(TEXT("中心和纵轴方向"), Anchor.Equals(FVector2f(469, 162), .01f));
    ChartCamera.ZoomAt(2, Anchor, Size);
    TestTrue(TEXT("缩放保持指针下的星球位置"), ChartCamera.Project(Chart.Planets[1].Position, Size).Equals(Anchor, .01f));
    const FVector2f Shift(83, -32);
    ChartCamera.Pan(Shift, Size);
    TestEqual(TEXT("平移后仍能点选"), View.Hit(Chart, Anchor + Shift, Size), 1);
    TestEqual(TEXT("原位置变为空白"), View.Hit(Chart, Anchor, Size), INDEX_NONE);
    ChartCamera.ZoomAt(100, Anchor, Size);
    TestEqual(TEXT("最大倍率"), ChartCamera.Magnification(), 6.f);
    ChartCamera.ZoomAt(-100, Anchor, Size);
    TestEqual(TEXT("最小倍率"), ChartCamera.Magnification(), .65f);
    ChartCamera.Pan(FVector2f(1e5f), Size);
    TestTrue(TEXT("平移受限"), ChartCamera.Project(FVector2f::ZeroVector, Size).Equals(Size * .5f + FVector2f(ChartCamera.Radius(Size))));
    ChartCamera.Center(Chart.Planets[1].Position);
    TestTrue(TEXT("聚焦星球时居中"), ChartCamera.Project(Chart.Planets[1].Position, Size).Equals(Size * .5f));
    ChartCamera.Reset();
    TestTrue(TEXT("重置恢复默认星图"), ChartCamera.Project(Chart.Planets[1].Position, Size).Equals(Anchor));
    return true;
}

namespace
{
    using namespace GH::SlateTests;

    TSharedPtr<SGHGalaxyCanvas> FindChart(const TSharedRef<SWidget>& Widget)
    {
        return StaticCastSharedPtr<SGHGalaxyCanvas>(FindWidget(Widget, TEXT("SGHGalaxyCanvas")));
    }

    UDynamicMeshComponent* HomeSurface(APlayerController* PC)
    {
        auto* Scene = PC->GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet().Scene();
        return Scene ? Scene->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface")) : nullptr;
    }

    void CaptureHome(const TCHAR* Name)
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("HomeScreenshots")))
        {
            FScreenshotRequest::RequestScreenshot(FString(Name), true, false);
        }
    }

    bool PointAtHome(FVector2D P, bool bClick, const FVector2D* DragEnd = nullptr, TFunction<void()> WhilePressed = {})
    {
        auto& Slate = FSlateApplication::Get();
        const auto View = Slate.GetGameViewport().ToSharedRef();
        const auto Scene = FindWidget(View, TEXT("SGHPlanetView"));
        const auto Window = Slate.FindWidgetWindow(View);
        const auto& Geo = View->GetCachedGeometry();
        const auto Left = EKeys::LeftMouseButton;
        auto Screen = Geo.LocalToAbsolute(P * FVector2D(Geo.GetLocalSize()));
        auto Path = Slate.LocateWindowUnderMouse(Screen, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Scene.Get())) return false;
        const auto Mouse = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Screen, Screen, Keys,
                Left, 0, FModifierKeysState());
        };
        // 为实际移动提供非零位移，与窗口刷新时的静止悬停区分。
        Slate.RoutePointerMoveEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,Screen,
            Screen-FVector2D(1,0),{},EKeys::Invalid,0,FModifierKeysState()),false);
        if (bClick)
        {
            Slate.RoutePointerDownEvent(Path, Mouse({Left}));
            if (WhilePressed) WhilePressed();
            if (DragEnd)
            {
                const auto Previous = Screen;
                Screen = Geo.LocalToAbsolute(*DragEnd * FVector2D(Geo.GetLocalSize()));
                Slate.RoutePointerMoveEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,Screen,
                    Previous,{Left},EKeys::Invalid,0,FModifierKeysState()),false);
            }
            Slate.RoutePointerUpEvent(Path, Mouse({}));
        }
        return true;
    }

    // 在角色可见的地面上派发真实的点击事件，并沿原射线比较施工前后的碰撞。
    bool ClickBrush(APlayerController& PC, GH::Planet::ETool Tool, FName Button, double Side,
        FHitResult* TunnelEntrance = nullptr)
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC.GetPawn());
        if (!Walker || !ClickButton(Button)) return false;
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        // 坡面与镜头的夹角随种子而变，从指定方向寻找可见、可施工的像素。
        for (double Offset : {0., -.08, .08, -.16, .16})
        for (int32 Row = 0; Row < 25; ++Row)
        {
            const FVector2D P(.5 + Side + Offset, .44 - .024 * ((Row + 1) / 2) * (Row % 2 ? 1 : -1));
            FVector Eye, Aim;
            if (!PC.DeprojectScreenPositionToWorld(P.X * Pixels.X, P.Y * Pixels.Y, Eye, Aim)) continue;
            FHitResult Before;
            if (Walker->TerrainTool().TraceBrush(Tool, Eye, Aim, Before) != GH::Interaction::ESiteResult::Ready ||
                FVector::Dist(Before.ImpactPoint, Walker->GetActorLocation()) < 330) continue;
            if (!PointAtHome(P, true)) continue;
            FHitResult After;
            const bool bHit = PC.GetWorld()->LineTraceSingleByChannel(After, Eye, Eye + Aim * 4000,
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeEditTest), true, Walker));
            const double Delta = bHit ? After.Distance - Before.Distance : 4000;
            UE_LOG(LogTemp, Display, TEXT("Brush test %s collision change=%.1fcm"), *Button.ToString(), Delta);
            if (Tool == GH::Planet::ETool::Fill) return Delta < -100;
            if (Tool == GH::Planet::ETool::Dig) return Delta > 140;
            if (TunnelEntrance) *TunnelEntrance = Before;
            // 用实际角色胶囊检查整段，排除只打通一条细缝的情况。
            return Delta > 570 && !PC.GetWorld()->SweepTestByChannel(Before.ImpactPoint,
                Before.ImpactPoint + Aim * 500, Walker->GetActorQuat(), ECC_Pawn,
                Walker->GetCapsuleComponent()->GetCollisionShape(),
                FCollisionQueryParams(SCENE_QUERY_STAT(HomePassageTest), false, Walker));
        }
        return false;
    }
}

// 两个独立客户端同时运行。通过真实 Slate 输入驱动各自角色，并观测另一个玩家的模拟代理。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSharedPlanetTest, "GalaxyHaven.Network.Planet",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSharedPlanetTest::RunTest(const FString&)
{
    struct FSample
    {
        FVector Start;
        double Distance = 0;
        double Speed = 0;
        double MinGravityDot = 1;
        double MinUpDot = 1;
        bool bJumped = false;
        bool bLanded = false;

        void Record(AGHPlanetCharacter& Pawn)
        {
            const FVector P = Pawn.GetActorLocation();
            const FVector Up = GH::Planet::FrameFor(Pawn.GetWorld()).UpAt(P);
            const auto* Move = Pawn.GetCharacterMovement();
            Distance = FMath::Max(Distance, FVector::Dist(P, Start));
            Speed = FMath::Max(Speed, FVector::VectorPlaneProject(Pawn.GetVelocity(), Up).Size());
            MinGravityDot = FMath::Min(MinGravityDot, -Move->GetGravityDirection().Dot(Up));
            MinUpDot = FMath::Min(MinUpDot, Pawn.GetActorUpVector().Dot(Up));
            bJumped |= Move->IsFalling() && Up.Dot(Pawn.GetVelocity()) > 130;
            bLanded |= bJumped && Move->IsMovingOnGround();
        }
    };
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Moving = 0;
        double Ready = 0;
        int32 Step = -1;
        int32 StopStep = 16;
        bool bSpaceDown = false;
        FSample Local, Remote;
        void ReleaseKeys()
        {
            if (Step >= 0 && Step < StopStep)
            {
                SendWalkKey(Step % 2 ? EKeys::S : EKeys::W, false);
                SendWalkKey(EKeys::LeftShift, false);
            }
            if (bSpaceDown) SendWalkKey(EKeys::SpaceBar, false);
        }
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        AGHPlanetCharacter* Remote = nullptr;
        if (World && World->GetNetMode() == NM_Client)
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Remote = Pawn;
        const auto View = PlanetView();
        const double Now = FPlatformTime::Seconds();
        if (!View || !Local || !Remote || !View->HasKeyboardFocus() ||
            Local->GetLocalRole() != ROLE_AutonomousProxy || !Remote->GetMesh()->GetSkeletalMeshAsset() ||
            (Run->Step < 0 && !Local->GetCharacterMovement()->IsMovingOnGround()))
        {
            if (Now - Run->Begin < 25) return false;
            Run->ReleaseKeys();
            AddError(TEXT("未能同时就绪本地角色、远端角色和地表输入"));
            return true;
        }
        if (Run->Step < 0)
        {
            if (!Run->Ready) Run->Ready = Now;
            if (FParse::Param(FCommandLine::Get(), TEXT("GHDelayPlanetInput")) && Now - Run->Ready < 8.) return false;
            Run->Moving = Now;
            Run->Local.Start = Local->GetActorLocation();
            Run->Remote.Start = Remote->GetActorLocation();
            TestTrue(TEXT("两个玩家的胶囊没有重叠"), FVector::Dist(Run->Local.Start, Run->Remote.Start) > 70);
            TestTrue(TEXT("客户端没有自行生成地表角色"), !Local->HasAuthority() && !Remote->HasAuthority());
            TestTrue(TEXT("本地角色已装配模型"), Local->GetMesh()->GetSkeletalMeshAsset() != nullptr);
            const double Offset = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), Run->Local.Start);
            UE_LOG(LogTemp, Display, TEXT("SharedPlanet camera=%s distance=%.1f wait=%.1f"), *GetNameSafe(PC->GetViewTarget()), Offset, Now - Run->Ready);
            TestTrue(TEXT("第三人称相机跟随本地角色"), Cast<ACameraActor>(PC->GetViewTarget()) &&
                FMath::IsNearlyEqual(Offset, 400., 60.));
            CaptureHome(TEXT("SharedPlanet"));
        }
        const double T = Now - Run->Moving;
        // 角色落地早于对端自动化启动。观察到对端快跑后保留两次往返，最长跑 16 段。
        constexpr double Segment = 1.6;
        const int32 Step = FMath::Min(Run->StopStep, FMath::FloorToInt(T / Segment));
        Run->Local.Record(*Local);
        Run->Remote.Record(*Remote);
        if (Run->Remote.Speed > 550.)
            Run->StopStep = FMath::Min(Run->StopStep, Step + (Step % 2) + 4);
        if (Run->Step != Step)
        {
            if (Run->Step >= 0) SendWalkKey(Run->Step % 2 ? EKeys::S : EKeys::W, false);
            if (Step < Run->StopStep)
            {
                if (!Step) SendWalkKey(EKeys::LeftShift, true);
                SendWalkKey(Step % 2 ? EKeys::S : EKeys::W, true);
                SendWalkKey(EKeys::SpaceBar, true);
                Run->bSpaceDown = true;
            }
            else SendWalkKey(EKeys::LeftShift, false);
            Run->Step = Step;
        }
        if (Run->bSpaceDown && (Step == Run->StopStep || T - Step * Segment > .2))
        {
            SendWalkKey(EKeys::SpaceBar, false);
            Run->bSpaceDown = false;
        }
        if (T < (Run->StopStep + 1) * Segment) return false;
        for (const auto* Sample : {&Run->Local, &Run->Remote})
        {
            const FString Who = Sample == &Run->Local ? TEXT("本地") : TEXT("远端");
            UE_LOG(LogTemp, Display, TEXT("SharedPlanet %s distance=%.1f speed=%.1f gravity=%.5f up=%.5f jump=%d landed=%d"),
                *Who, Sample->Distance, Sample->Speed, Sample->MinGravityDot, Sample->MinUpDot, Sample->bJumped, Sample->bLanded);
            TestTrue(Who + TEXT("地表快跑"), Sample->Distance > 350 && Sample->Speed > 550);
            TestTrue(Who + TEXT("径向跳跃和落地"), Sample->bLanded);
            TestTrue(Who + TEXT("球形重力和角色竖直方向"), Sample->MinGravityDot > .995 && Sample->MinUpDot > .98);
        }
        return true;
    }));
    return true;
}

// 使用同一个角色和视点，只有主玩家视图应隐藏贴身模型，预览捕获不受影响。
static bool CheckCloseViews(APlayerController& PC, USkeletalMeshComponent& Mesh)
{
    auto* Local = PC.GetLocalPlayer();
    auto* Viewport = GEngine->GameViewport->Viewport;
    if (!Local || !Viewport || Mesh.bHiddenInGame) return false;
    FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Viewport, PC.GetWorld()->Scene,
        GEngine->GameViewport->EngineShowFlags));
    FSceneViewInitOptions Init;
    if (!Local->GetProjectionData(Viewport, Init)) return false;
    Init.ViewFamily = &Family;
    Init.ViewActor = PC.GetViewTarget();
    Init.PlayerIndex = Local->GetControllerId();
    const auto Extensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(Viewport));
    for (const bool bCapture : {false, true})
    {
        Init.bIsSceneCapture = bCapture;
        FSceneView Scene(Init);
        for (const auto& Extension : Extensions) Extension->SetupView(Family, Scene);
        if (Scene.HiddenPrimitives.Contains(Mesh.GetPrimitiveSceneId()) == bCapture) return false;
    }
    return true;
}

// 用真实视口和确定的镜震偏角检验画面标记，不依赖窗口激活状态或受击时机。
static bool CheckRenderedProjection(APlayerController& PC, const FGHCamera& Camera, const FGeometry& Geo)
{
    auto* Local = PC.GetLocalPlayer();
    auto* Viewport = GEngine->GameViewport->Viewport;
    FSceneViewInitOptions Init;
    if (!Local || !Viewport || !Local->GetProjectionData(Viewport, Init)) return false;
    FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Viewport, PC.GetWorld()->Scene,
        GEngine->GameViewport->EngineShowFlags));
    Init.ViewFamily = &Family;
    Init.ViewLocation = Init.ViewOrigin;
    FSceneView Scene(Init);
    const FVector Forward = Init.ViewRotationMatrix.GetColumn(2);
    Scene.ViewRotation = (Forward + .1 * Init.ViewRotationMatrix.GetColumn(0)).Rotation();
    Scene.UpdateViewMatrix();

    FGHRenderedView Frame;
    Family.FrameCounter = GFrameCounter;
    Frame.Capture(Scene);
    const FVector WorldPoint = Init.ViewOrigin + Scene.GetViewDirection() * 1000.;
    const FVector2f Center = FVector2f(Geo.GetLocalSize()) * .5f;
    FVector2f Marker;
    FVector Origin, Aim;
    if (!Frame.Projection(Geo).Project(WorldPoint, Marker) || !Marker.Equals(Center, 1.f) ||
        !Camera.Projection().Ray(Geo.LocalToAbsolute(Center), Origin, Aim) || Aim.Dot(Forward) < .99999) return false;
    Family.FrameCounter = GFrameCounter - 1;
    Frame.Capture(Scene);
    return !Frame.Projection(Geo);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTraversalTest, "GalaxyHaven.Network.Traversal",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHTraversalTest::RunTest(const FString&)
{
    // 同一条经线越过北极，前方应始终沿切线连续变化。
    FGHCamera Probe;
    for (double Angle : {-.1, 0., .1})
    {
        const FVector Up(FMath::Sin(Angle),0,FMath::Cos(Angle));
        Probe.AlignToGravity(Up);
        TestTrue(TEXT("过极点保持朝向"), Probe.Forward().Equals(FVector(Up.Z,0,-Up.X),1.e-6));
    }

    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0;
        int32 Step = 0;
        bool bCrouch = false, bSlide = false, bRoll = false;
        bool bRolling = false;
        int32 RollCount = 0;
        double RollStart = 0.;
        FVector Before = FVector::ZeroVector;
    };
    auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        const auto View = PlanetView();
        const auto Fail = [&](const TCHAR* Reason)
        {
            if (View) View->InterruptInput(GH::Planet::EInputLoss::SwitchMode);
            AddError(FString::Printf(TEXT("第三人称步骤 %d，%s，蹲=%d 滑=%d 滚=%d"), Run->Step,
                Reason, Run->bCrouch, Run->bSlide, Run->bRoll));
            return true;
        };
        if (Now - Run->Start > 32) return Fail(TEXT("双端动作超时"));
        if (!Local || !Local->GetPlayerState() || !View || !View->Walker.IsValid() ||
            !View->HasKeyboardFocus() || World->GetNetMode() != NM_Client) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const bool bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
        auto* Pawn = bDriver ? Local : Other;
        const auto Action = Pawn->GetTraversal();
        Run->bCrouch |= Pawn->bIsCrouched && Pawn->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight() < 70;
        Run->bSlide |= Action == EGHTraversal::Slide && Pawn->bIsCrouched && Pawn->GetVelocity().Size() > 400;
        Run->bRoll |= Action == EGHTraversal::Roll && Pawn->GetVelocity().Size() > 400;
        if (Action == EGHTraversal::Roll && !Run->bRolling)
        {
            ++Run->RollCount;
            if (Run->RollCount > 4) return Fail(TEXT("松键后额外翻滚"));
            if (bDriver && Run->RollCount > 1 && Now-Run->RollStart < .80)
                return Fail(TEXT("连续翻滚绕过了冷却"));
            Run->RollStart = Now;
        }
        Run->bRolling = Action == EGHTraversal::Roll;
        if (!bDriver)
        {
            if (!Run->bCrouch || !Run->bSlide || !Run->bRoll || Action != EGHTraversal::None ||
                Run->RollCount != 4 || Now-Run->RollStart < 1.05) return false;
            TestTrue(TEXT("对端恢复站立"), !Pawn->bIsCrouched);
            UE_LOG(LogTemp,Display,TEXT("NetworkTraversal remote OK rolls=%d"),Run->RollCount);
            return true;
        }
        if (Now < Run->Next) return false;
        const auto Tap = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        const FKey Right = EKeys::RightMouseButton;
        const auto PlanetCenter = GH::Planet::FrameFor(World).CenterCm;
        const auto Point = View->AimPoint();
        const auto& Geo = View->GetCachedGeometry();
        double Wait = .35;
        switch (Run->Step)
        {
        case 0:
            if (!View->IsMouseLook() || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            Wait = 2.;
            break;
        case 1:
        {
            auto* Lens = Cast<ACameraActor>(View->Camera.Actor());
            if (!Lens) return Fail(TEXT("缺少本地相机"));
            const FTransform Before = Lens->GetActorTransform();
            View->Camera.ResetOrbit();
            if (!Before.Equals(Lens->GetActorTransform())) return Fail(TEXT("地表跟随误执行全景复位"));
            auto* FX = World->GetSubsystem<UGHImpactRouter>();
            FGHImpactShake Shake{1., .1, .5};
            if (!FX) return Fail(TEXT("缺少战斗反馈"));
            FX->OnImpactShake.Broadcast(*Other, Shake);
            if (Shake.bPlayed) return Fail(TEXT("旁观他人时触发镜震"));
            FX->OnImpactShake.Broadcast(*Local, Shake);
            if (!Shake.bPlayed) return Fail(TEXT("本地跟随未接收镜震"));
            PC->SetViewTarget(Other);
            PC->SetViewTargetWithBlend(Lens,.2f);
            Shake.bPlayed = false;
            FX->OnImpactShake.Broadcast(*Local, Shake);
            if (Shake.bPlayed) return Fail(TEXT("混合切镜尚未完成就接收镜震"));
            PC->PlayerCameraManager->UpdateCamera(.25f);
            View->ToggleLanding();
            const double FollowDistance = View->Camera.TargetDistance;
            View->Camera.FramePlanet();
            if (FollowDistance != View->Camera.TargetDistance) return Fail(TEXT("全景误改跟随距离"));
            Shake.bPlayed = false;
            FX->OnImpactShake.Broadcast(*Local, Shake);
            if (Shake.bPlayed) return Fail(TEXT("全景仍接收地表镜震"));
            const FVector Orbit = Lens->GetActorLocation();
            const double Radius = View->Terrain->Radius()*100.;
            // 用 UE 的实际投影检验方形窗口能容纳整颗星球，不能只比较镜头上的横向 FOV。
            View->Camera.Resize(1.);
            FMinimalViewInfo Info;
            Lens->GetCameraComponent()->GetCameraView(0.f,Info);
            FSceneViewProjectionData Projection;
            const FIntRect Square(0,0,800,800);
            Projection.SetViewRectangle(Square);
            FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(Info,AspectRatio_MaintainYFOV,Square,Projection);
            const double HalfAngle = FMath::Asin(Radius / FVector::Dist(Orbit, PlanetCenter));
            if (FMath::Tan(HalfAngle) * Projection.ProjectionMatrix.M[1][1] >= 1.)
                return Fail(TEXT("方形窗口裁掉了星球边缘"));
            View->Camera.Resize(Geo.GetLocalSize().X / Geo.GetLocalSize().Y);
            View->ZoomCamera(1.);
            if (View->Camera.OnSurface() || Orbit.Equals(Lens->GetActorLocation()) ||
                FVector::Dist(Orbit,Local->GetActorLocation()) < 1000.)
                return Fail(TEXT("全景未立即响应缩放"));
            View->ZoomCamera(80.);
            const double Minimum = FVector::Dist(Lens->GetActorLocation(), PlanetCenter);
            View->ZoomCamera(-1.);
            if (FVector::Dist(Lens->GetActorLocation(), PlanetCenter) <= Minimum + 1.)
                return Fail(TEXT("全景触底后反向一格未拉远"));
            View->ToggleLanding();
            if (!View->Camera.OnSurface() || PC->GetPawn() != Local || PC->GetViewTarget() != Lens ||
                !Before.Equals(Lens->GetActorTransform(),.01))
                return Fail(TEXT("全景返回后未恢复原角色和跟随机位"));

            PC->ClientSetViewTarget(Local);
            if (PC->GetViewTarget() != Lens || PC->bAutoManageActiveCameraTarget)
                return Fail(TEXT("延迟到达的视点同步覆盖了本地相机"));

            // 推进固定时间，让缩放收敛到 8.5 米以外，仰视时地面仍应挡住镜头。
            View->RotateView(FVector2D(0,-400));
            View->ZoomCamera(-4.);
            View->UpdateFollowCamera(2.);
            if (View->Camera.NearView() || FVector::Dist(Lens->GetActorLocation(),Local->GetActorLocation()) > 350.)
                return Fail(TEXT("仰视拉远时镜头穿地"));
            Tap(EKeys::Home);
            View->UpdateFollowCamera(2.);

            // 在镜头臂中间放一块仅阻挡视线的墙，检验收近和恢复。
            auto* Wall = NewObject<UBoxComponent>(Lens);
            Wall->SetBoxExtent(FVector(40.));
            Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
            Wall->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
            Wall->SetWorldLocation((Local->GetActorLocation()+Lens->GetActorLocation())*.5);
            Wall->RegisterComponent();
            View->UpdateFollowCamera(.016);
            if (View->Camera.ArmFraction >= .55) return Fail(TEXT("墙面未挡住镜头"));
            const double VisibleDistance = View->Camera.CurrentDistance * View->Camera.ArmFraction;
            View->ZoomCamera(-3.);
            View->ZoomCamera(1.);
            if (View->Camera.TargetDistance >= VisibleDistance)
                return Fail(TEXT("贴墙后反向一格应从实际可见距离拉近"));
            const double Start = 3500.*FMath::Max(1., View->Terrain->Radius()/30.);
            const FVector Back = -View->Camera.Forward();
            const FVector Origin = Local->GetActorLocation();
            Wall->SetBoxExtent(FVector(20.,400.,400.));
            Wall->SetWorldLocationAndRotation(Origin+Back*220.,Back.Rotation());
            for (const double Range : {Start-10., Start+10., Start*1.07, Start*1.12, Start*1.2, Start*1.12, Start-10.})
            {
                View->Camera.CurrentDistance = View->Camera.TargetDistance = Range;
                View->UpdateFollowCamera(1./60.);
                if ((Lens->GetActorLocation()-Origin).Dot(Back) >= 200.)
                    return Fail(TEXT("整星过渡时镜头穿过墙面"));
            }
            View->Camera.FramePlanet();
            View->UpdateFollowCamera(2.);
            if (FVector::Dist(Lens->GetActorLocation(), PlanetCenter) < Radius*3.)
                return Fail(TEXT("近处遮挡阻止了整星构图"));
            View->Camera.ResetFollow();
            View->UpdateFollowCamera(2.);
            Wall->DestroyComponent();
            const double Blocked = View->Camera.ArmFraction;
            View->UpdateFollowCamera(.005);
            if (View->Camera.ArmFraction <= Blocked || View->Camera.ArmFraction >= 1.)
                return Fail(TEXT("解除遮挡后镜头应逐步拉远"));
            for (const auto Entry : {GH::Pack::EEntry::Empty, GH::Pack::EEntry::Tunnel})
            {
                Local->Hands().EquipEntry(Entry);
                if (Local->Hands().HeldEntry() != uint8(Entry)) return Fail(TEXT("未能切换空手或钻机"));
                View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
                if (View->bAiming) return Fail(TEXT("空手或持钻机时右键误入瞄准"));
                View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            }
            Local->Hands().EquipEntry(GH::Pack::EEntry::Gun);
            if (Local->HeldItem() != EGHHeldItem::BlockGun) return Fail(TEXT("未能装备试射枪"));
            Tap(EKeys::V);
            View->UpdateFollowCamera(2.);
            if (FVector::Dist(Lens->GetActorLocation(), PlanetCenter) < Radius*3.)
                return Fail(TEXT("整星视角未拉远到球外"));
            Shake.bPlayed = false;
            FX->OnImpactShake.Broadcast(*Local, Shake);
            if (Shake.bPlayed) return Fail(TEXT("整星构图仍接收镜震"));
            const double Wide = View->Camera.TargetDistance;
            View->Camera.Resize(.35);
            View->UpdateFollowCamera(2.);
            const double Narrow = View->Camera.TargetDistance;
            constexpr auto Fov = GH::Options::EId::Fov;
            const double Original = View->Preferences->Get(Fov);
            View->Preferences->Set(Fov, 45., false);
            View->UpdateFollowCamera(2.);
            const double Tight = View->Camera.TargetDistance;
            View->Preferences->Set(Fov, Original, false);
            if (Narrow <= Wide || Tight <= Narrow) return Fail(TEXT("整星构图未适配窄屏和视野变化"));
            View->ZoomCamera(1.);
            const double Manual = View->Camera.TargetDistance;
            View->Camera.Resize(Geo.GetLocalSize().X / Geo.GetLocalSize().Y);
            View->UpdateFollowCamera(2.);
            if (Manual >= Tight || View->Camera.TargetDistance != Manual) return Fail(TEXT("手动缩放后仍自动构图"));
            Tap(EKeys::Home);
            View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
            if (View->bAiming) return Fail(TEXT("镜头尚未回到近景就允许瞄准"));
            View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            View->UpdateFollowCamera(2.);
            View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
        }
            break;
        case 2:
            if (!View->bAiming || !View->IsMouseLook() || View->Camera.ArmFraction < .90 || PC->PlayerCameraManager->GetFOVAngle() > 72 ||
                FVector::Dist(View->Camera.Actor()->GetActorLocation(),Local->GetActorLocation()) > 280)
                return Fail(TEXT("右键未进入过肩瞄准"));
            FVector Eye, Ray;
            if (!View->LocalPointer(Point).Equals(FVector2f(Geo.GetLocalSize()) * FVector2f(.5f, SGHPlanetView::RangedReticleY), .5f) ||
                !View->AimRay(Point, Eye, Ray) || Ray.Dot(PC->PlayerCameraManager->GetCameraRotation().RotateVector(FVector::UpVector)) <= 0.)
                return Fail(TEXT("试射枪未沿远程准星瞄准"));
            {
                const auto Visible = View->Camera.Projection();
                const FVector WorldPoint = Eye + Ray * 1000.;
                FVector2D Screen;
                FVector Origin, Direction;
                if (!Visible.ProjectAbsolute(WorldPoint, Screen) || !Screen.Equals(Point, 1.5) ||
                    !Visible.Ray(Screen, Origin, Direction) || Direction.Dot(Ray) < .99999 ||
                    Visible.Depth(WorldPoint) <= 0. || Visible.AbsolutePixelsPerDepth() <= 0. ||
                    Visible.ProjectAbsolute(Visible.Eye - Ray * 100., Screen) ||
                    Visible.Ray(Geo.LocalToAbsolute(FVector2f(-10,-10)), Origin, Direction))
                    return Fail(TEXT("可见视图投影、反投影或边界判断不一致"));
            }
            if (!View->Camera.RenderProjection(Geo)) return Fail(TEXT("当前帧缺少主视图投影"));
            if (!CheckRenderedProjection(*PC, View->Camera, Geo))
                return Fail(TEXT("世界标记未跟随渲染朝向、逻辑射线受镜震影响或重复使用旧帧"));
            CaptureHome(TEXT("ThirdAim"));
            SendWalkKey(EKeys::A,true);
            break;
        case 3:
            SendWalkKey(EKeys::A,false);
            if (Local->GetActorForwardVector().Dot(View->Camera.Forward()) < .95 || Local->GetVelocity().Size() > 325)
                return Fail(TEXT("瞄准侧移改变朝向或超速"));
            View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            Local->Hands().EquipEntry(GH::Pack::EEntry::Empty);
            View->ZoomCamera(9.);
            View->UpdateFollowCamera(2.);
            Tap(EKeys::Tab);
            break;
        case 4:
            if (!CheckCloseViews(*PC, *Local->GetMesh())) return Fail(TEXT("贴身隐藏影响了背包捕获或主视图未隐藏"));
            if (!View->Modes.BagOpen() || View->bAiming || View->IsMouseLook()) return Fail(TEXT("背包未释放鼠标"));
            Tap(EKeys::Tab);
            Tap(EKeys::Home);
            Tap(EKeys::C);
            break;
        case 5:
            if (!View->IsMouseLook() || !Run->bCrouch || PC->PlayerCameraManager->GetFOVAngle() < 88)
                return Fail(TEXT("蹲下或恢复环视失败"));
            if (Local->GetMesh()->GetSocketTransform(TEXT("pelvis"),RTS_Component).GetLocation().Z > 78)
                return Fail(TEXT("蹲伏仅缩小了胶囊，骨盆高度没有下降"));
            CaptureHome(TEXT("ThirdCrouch"));
            Wait = .18;
            break;
        case 6:
            Tap(EKeys::C);
            break;
        case 7:
            if (Local->bIsCrouched) return Fail(TEXT("无法站起"));
            SendWalkKey(EKeys::LeftShift,true);
            SendWalkKey(EKeys::W,true);
            Wait = .65;
            break;
        case 8:
            if (Local->GetVelocity().Size() < 530) return Fail(TEXT("未达到滑铲速度"));
            Tap(EKeys::C);
            Wait = .22;
            break;
        case 9:
            CaptureHome(TEXT("ThirdSlide"));
            SendWalkKey(EKeys::W,false);
            SendWalkKey(EKeys::LeftShift,false);
            Wait = .87;
            break;
        case 10:
            if (!Run->bSlide || !Local->bIsCrouched || Action != EGHTraversal::None) return Fail(TEXT("滑铲未转为蹲伏"));
            Tap(EKeys::C);
            break;
        case 11:
            Run->Before = Local->GetActorLocation();
            Local->Hands().EquipEntry(GH::Pack::EEntry::Tunnel);
            Local->Hands().StartUse(Run->Before+Local->GetActorForwardVector()*400);
            Tap(EKeys::LeftControl);
            Wait = .20;
            break;
        case 12:
        {
            float Phase;
            FVector Target;
            if (Local->Hands().GetUse(Phase,Target)) return Fail(TEXT("翻滚时钻进动作未停止"));
            Local->Hands().EquipEntry(GH::Pack::EEntry::Empty);
            CaptureHome(TEXT("ThirdRoll"));
            Wait = .32;
            break;
        }
        case 13:
            if (Action == EGHTraversal::Roll) return false;
            if (!Run->bRoll || FVector::Dist(Run->Before,Local->GetActorLocation()) < 170)
                return Fail(TEXT("翻滚位移不足"));
            Tap(EKeys::LeftControl);
            if (Local->RollCooldown() > .22f && Local->Actions().View().bHasBuffer)
                return Fail(TEXT("过早轻按不应保留到下一轮"));
            Wait = .14;
            break;
        case 14:
            if (Action != EGHTraversal::None) return Fail(TEXT("翻滚冷却期间再次发动"));
            if (Local->RollCooldown() > .13f) return false;
            Tap(EKeys::LeftControl);
            if (!Local->Actions().View().bHasBuffer || Local->HasPendingRoll())
                return Fail(TEXT("冷却末段轻按未进入闪避缓存"));
            Wait = 0.;
            break;
        case 15:
            if (Run->RollCount < 2) return false;
            if (Local->Actions().View().bHasBuffer) return Fail(TEXT("翻滚后缓存未消费"));
            // 在第二次翻滚中按住，只发一次按下事件，检查后续两次自动续滚。
            SendWalkKey(EKeys::LeftControl,true);
            Wait = 0.;
            break;
        case 16:
            if (Run->RollCount < 4) return false;
            SendWalkKey(EKeys::LeftControl,false);
            Wait = 1.25;
            break;
        default:
            if (Action != EGHTraversal::None || Local->HasPendingRoll() || Local->Actions().View().bHasBuffer)
                return Fail(TEXT("松键后翻滚意图残留"));
            // 临时切镜后，下一帧和退出场景都不能夺回视角。
            PC->SetViewTarget(Other);
            const auto External = FRotator(13.,42.,0.);
            PC->SetControlRotation(External);
            const auto Pose = View->Camera.Actor()->GetActorTransform();
            View->Tick(Geo,Now,.1f);
            View->ZoomCamera(1.);
            View->UpdateFollowCamera(1.);
            FGHImpactShake Inactive{1., .1, .5};
            World->GetSubsystem<UGHImpactRouter>()->OnImpactShake.Broadcast(*Local, Inactive);
            if (PC->GetViewTarget() != Other || View->Camera.Projection() || !PC->GetControlRotation().Equals(External) ||
                !View->Camera.Actor()->GetActorTransform().Equals(Pose) || Inactive.bPlayed)
                return Fail(TEXT("外部镜头接管后仍更新控制方向、镜头或镜震"));
            PC->SetViewTargetWithBlend(View->Camera.Actor(),.2f);
            View->Tick(Geo,Now,0.f);
            if (View->Camera.Active() || View->Camera.Projection() || View->HasMouseCapture())
                return Fail(TEXT("混合切镜完成前提前恢复输入或投影"));
            PC->PlayerCameraManager->UpdateCamera(.25f);
            View->Tick(Geo,Now,.1f);
            if (!View->Camera.Active() || !View->IsMouseLook()) return Fail(TEXT("交还主镜头后未恢复环视"));
            PC->SetViewTarget(Other);
            View->Tick(Geo,Now,.1f);
            const bool bAutoManage = View->Camera.bAutoManage;
            const bool bClientView = View->Camera.bClientView;
            View->RangedFlash = View->RangedFlashDuration = .5f;
            View->NotifyMelee(INVTEXT("靠近后出招"));
            View->LeaveHome();
            if (View->RangedFlash || View->RangedFlashDuration || View->MeleeNoticeUntil)
                return Fail(TEXT("解绑后残留命中准星或距离提示"));
            if (PC->GetViewTarget() != Other || PC->bAutoManageActiveCameraTarget != bAutoManage ||
                PC->PlayerCameraManager->bClientSimulatingViewTarget != bClientView)
                return Fail(TEXT("退出时覆盖了外部镜头或未恢复 UE 视角设置"));
            UE_LOG(LogTemp,Display,TEXT("NetworkTraversal local OK rolls=%d roll=%.1f"),Run->RollCount,
                FVector::Dist(Run->Before,Local->GetActorLocation()));
            return true;
        }
        Run->Next = Now + Wait;
        ++Run->Step;
        return false;
    }));
    return true;
}

// 种子 2026 的初始平原。两人各自在外侧施工，再从两端检查全部六个位置的碰撞。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHNetworkTerrainTest, "GalaxyHaven.Network.Terrain",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHNetworkTerrainTest::RunTest(const FString&)
{
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        bool bWaiting = false;
        FVector TunnelStart, Direction;
        bool bTunnel = false;
        int32 LastTotal = 0;
        uint8 Stored = 0;
        bool bCaptured = false;
        bool bSelected = false;
        bool bOpened = false;
        int32 BeforeStore = 0;
        int32 Moved = 0;
        bool bEarly = FParse::Param(FCommandLine::Get(), TEXT("TerrainFirst"));
        bool bLate = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        using namespace GH::Planet;
        const double Now = FPlatformTime::Seconds();
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        AGHPlanetCharacter* Remote = nullptr;
        if (World)
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Remote = Pawn;
        if (Now - Run->Begin > (Run->bEarly ? 75 : 35))
        {
            AddError(FString::Printf(TEXT("地形同步超时，步骤 %d，等待碰撞 %d"), Run->Step, Run->bWaiting));
            return true;
        }
        if (!Local || !State || !State->Planet().Terrain() || !PlanetView() || (!Remote && !Run->bEarly) ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        using namespace GH::Inventory;
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !Bag->GetSnapshot().Revision || Bag->IsPending()) return false;
        const auto& Stock = Bag->GetSnapshot();
        if (Run->Step == 4)
        {
            if (!Run->bCaptured)
            {
                CaptureHome(TEXT("MaterialInventory"));
                Run->bCaptured = true;
                Run->Next = Now + .25;
                return false;
            }
            FGHChestPreview Preview;
            const auto Option = Bag->ChestOption(&Preview);
            for (uint8 Item = Soil; Item < GH::Inventory::MaterialCount(); ++Item)
                if (Stock.Quantity(Item) > Stock.Quantity(Run->Stored)) Run->Stored = Item;
            if (!Run->bSelected)
            {
                if (!FindWidget(PlanetView().ToSharedRef(),"BagUse"))
                {
                    if (!TestTrue(TEXT("点击新采集的材料格"), ClickButton(FName(*FString::Printf(TEXT("PackResource%d"),Run->Stored))))) return true;
                    if (!TestTrue(TEXT("未建造时没有随身箱子"),!Bag->HasChest() && !Option.Available() && !Preview.Deposit[Run->Stored] &&
                        Stock.Quantity(Wood,false) == 0)) return true;
                }
                if (!UsePackItem("PackChest")) return false;
                Run->bSelected = true;
                Run->Next = Now + .15;
                return false;
            }
            if (!Bag->HasChest() || !Option.Available())
            {
                if (Now - Run->Next < 3.) return false;
                AddError(FString::Printf(TEXT("无法开箱：建造=%d 木材=%d 反馈=%s"),Bag->HasChest(),Stock.Quantity(Wood),
                    *BagNotice().ToString()));
                return true;
            }
            if (!Run->bOpened)
            {
                int32 Visuals = 0;
                for (const auto* Chest : TActorRange<AGHStorageChest>(World))
                    if (Chest->GetOwner() == PC)
                    {
                        TestTrue(TEXT("开箱目标必须是已激活的自有箱子"),
                            Chest->IsAreaActive() && Option.Selected<AGHStorageChest>() == Chest);
                        // 组件挂接时局部坐标经过世界变换反算，贴边点允许双精度舍入误差。
                        const auto Region = Chest->LocalRegionBounds().ExpandBy(UE_DOUBLE_SMALL_NUMBER);
                        for (const auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Chest))
                        {
                            const auto Center = Part->GetRelativeLocation(), Half = Part->GetRelativeScale3D() * 50.;
                            TestTrue(TEXT("订阅范围覆盖箱体、金属条和锁扣"),
                                Region.IsInsideOrOn(Center - Half) && Region.IsInsideOrOn(Center + Half));
                            ++Visuals;
                        }
                    }
                TestEqual(TEXT("本人的箱子只有一套外观"),Visuals,6);
                if (!TestTrue(TEXT("关闭背包后从场景开箱"),ClickButton(TEXT("CloseMaterials")))) return true;
                SendWalkKey(EKeys::E,true);
                SendWalkKey(EKeys::E,false);
                Run->bOpened = true;
                Run->Next = Now + .25;
                return false;
            }
            TestTrue(TEXT("打开箱子时不重放背包页建箱回执"), BagNotice().IsEmpty());
            Run->BeforeStore = Preview.Held[Run->Stored];
            Run->Moved = Preview.Deposit[Run->Stored];
            TestTrue(TEXT("同页材料总量和存取方向与库存一致"),
                Run->BeforeStore == Stock.Quantity(Run->Stored) && Preview.Held[Wood] == Stock.Quantity(Wood) &&
                !Preview.Stored[Run->Stored] && !Preview.Withdraw[Run->Stored]);
            if (!TestTrue(TEXT("点击存入新采集的材料"), Run->Stored != Wood && Run->Moved > 0 &&
                ClickButton(FName(*FString::Printf(TEXT("Store%d"), Run->Stored))))) return true;
            ++Run->Step;
            return false;
        }
        if (Run->Step == 5)
        {
            if (Stock.Revision != 5) return false;
            // 等待背包面板按新库存刷新整页预览后再点击取回。
            const FName Take(*FString::Printf(TEXT("Take%d"), Run->Stored));
            const auto Button = FindWidget(PlanetView().ToSharedRef(), Take);
            if (!Button || !Button->IsEnabled()) return false;
            TestTrue(TEXT("私人箱子与背包守恒"), Stock.Quantity(Run->Stored, false) == Run->Moved &&
                Stock.Quantity(Run->Stored) == Run->BeforeStore - Run->Moved);
            if (!TestTrue(TEXT("取回采集物"), ClickButton(Take))) return true;
            ++Run->Step;
            return false;
        }
        if (Run->Step == 6)
        {
            if (Stock.Revision != 6) return false;
            TestTrue(TEXT("材料取回后数量恢复"), Stock.Quantity(Run->Stored) == Run->BeforeStore &&
                Stock.Quantity(Run->Stored, false) == 0 && Stock.Quantity(Wood) == (Stock.bFreeTerrain ? DefaultLimit(Wood) : 5) - 2 && Stock.Quantity(Wood, false) == 0);
            TestTrue(TEXT("关闭背包回到地表"), ClickButton(TEXT("CloseMaterials")));
            UE_LOG(LogTemp, Display, TEXT("NetworkInventory soil=%d stone=%d iron=%d copper=%d transferred=%d"),
                Stock.Quantity(Soil), Stock.Quantity(Stone), Stock.Quantity(IronOre), Stock.Quantity(CopperOre), Run->Moved);
            return true;
        }
        const auto& Field = *State->Planet().Terrain();
        const auto& Coordinates = State->Planet().Frame();
        const auto Site = [&](AGHPlanetCharacter* Pawn, int32 Step)
        {
            // 第一名玩家可独自施工。按两个落点的间距选侧，晚加入前后使用同一组位置。
            const auto& Slots = Field.Landmarks().Landing;
            const FVector Offset = Coordinates.ToLocal(Pawn->GetActorLocation()) - (Slots[0] + Slots[1]) * .5;
            const double Side = Offset.Dot(Pawn->GetActorRightVector()) < 0 ? -1. : 1.;
            // 填土球限制在台地的禁植区内，避免将合法的树干避让当成预览错误。
            const FVector2D Offsets[] = {{650,135}, {450,565}, {-350,240}};
            const FVector Axis = Coordinates.UpAt(Pawn->GetActorLocation() + Pawn->GetActorForwardVector() * Offsets[Step].X +
                Pawn->GetActorRightVector() * (Side * Offsets[Step].Y));
            return Coordinates.ToWorld(Axis * (Field.Radius() + Field.SurfaceHeight(Axis)));
        };
        const auto Changed = [&](AGHPlanetCharacter* Pawn, int32 Step)
        {
            const FVector P = Site(Pawn, Step);
            const FVector Up = Coordinates.UpAt(P);
            FHitResult Hit;
            // 测量重建后的静态洞壁，正在下落或已停在洞内的独立岩块可能挡住可见性射线。
            if (!World->LineTraceSingleByObjectType(Hit, P + Up * 500, P - Up * 1300,
                FCollisionObjectQueryParams(ECC_WorldStatic)) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return false;
            const double Height = (Hit.ImpactPoint - P).Dot(Up);
            return Step == 2 ? Height > 130 : Height < -130;
        };
        if (Run->Step == 3)
        {
            if (!Remote || State->Planet().Revision() != 6) return false;
            for (int32 I = 0; I < 3; ++I)
                if (!Changed(Local, I) || !Changed(Remote, I)) return false;
            const int32 Rocks = CountReadyRocks(*World);
            if (Rocks == INDEX_NONE) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkTerrain both players collision OK samples=%d crc=%08x rocks=%d"),
                Field.GetChanges().Num(), Checks::EditDigest(Field), Rocks);
            TestEqual(TEXT("普通服和满材料服均只结算两次采集"), Stock.Revision, 3);
            if (Stock.bFreeTerrain)
                TestTrue(TEXT("背包超过原容量仍可采集"), Run->LastTotal > 4 * DefaultLimit(Soil));
            SendWalkKey(EKeys::I, true);
            SendWalkKey(EKeys::I, false);
            Run->Next = Now + .35;
            ++Run->Step;
            return false;
        }
        if (Run->bWaiting)
        {
            if (Local->WasToolRejected())
            {
                AddError(Local->GetToolFeedback().ToString());
                return true;
            }
            const bool bFreeFill = Run->Step == 2;
            if (!Changed(Local, Run->Step) || Stock.Revision < Run->Step + (bFreeFill ? 1 : 2)) return false;
            int32 Total = 0;
            for (int32 I = Soil; I < GH::Inventory::MaterialCount(); ++I) Total += Stock.Quantity(I);
            TestTrue(TEXT("开凿与挖掘入库，填充不消耗材料"),
                bFreeFill ? Total == Run->LastTotal : Total > Run->LastTotal);
            Run->LastTotal = Total;
            if (Run->Step == 0 && Run->bTunnel)
                TestFalse(TEXT("隧道地形为角色胶囊留出五米通道"), World->SweepTestByObjectType(Run->TunnelStart,
                    Run->TunnelStart + Run->Direction * 500, Local->GetActorQuat(), FCollisionObjectQueryParams(ECC_WorldStatic),
                    Local->GetCapsuleComponent()->GetCollisionShape(),
                    FCollisionQueryParams(SCENE_QUERY_STAT(NetworkTunnel), false, Local)));
            Run->Step++;
            if (Run->bEarly && Run->Step == 3)
                UE_LOG(LogTemp, Display, TEXT("NetworkTerrain ready rev=%d"), State->Planet().Revision());
            // 转身在完整地面填土，避开洞口可能脱落的岩块。
            if (Run->Step == 2) PlanetView()->RotateView(FVector2D(UE_PI / .006, 90));
            Run->bWaiting = false;
            Run->Next = Now + .35;
            return false;
        }
        if (PlanetView()->IsMouseLook())
        {
            SendWalkKey(EKeys::Escape, true);
            SendWalkKey(EKeys::Escape, false);
            Run->Next = Now + .2;
            return false;
        }
        // 这组用例检查六次成功施工。按权威修订交替瞄准，同版竞争另由 ResourceRace 覆盖。
        if (!Run->bEarly)
        {
            if (!Local->GetPlayerState() || !Remote->GetPlayerState()) return false;
            const bool bSecond = Local->GetPlayerState()->GetPlayerId() > Remote->GetPlayerState()->GetPlayerId();
            if (Run->Step == 0 && State->Planet().Revision() == 3) Run->bLate = true;
            const int32 Expected = Run->bLate ? 3 + Run->Step : Run->Step * 2 + int32(bSecond);
            if (State->Planet().Revision() != Expected) return false;
        }
        const ETool Tools[] = {ETool::Dig, ETool::Dig, ETool::Fill};
        const auto View = PlanetView();
        const ETool ExpectedTool = Tools[Run->Step];
        const auto Active = TerrainTool(Local->HeldItem());
        if (!Active || *Active != ExpectedTool)
        {
            if (!View->Modes.BagOpen())
            {
                SendWalkKey(EKeys::Tab,true);
                SendWalkKey(EKeys::Tab,false);
            }
            else if (!EquipAndClosePack(ExpectedTool == ETool::Fill ? TEXT("PackFill") : TEXT("PackTunnel"))) return false;
            Run->Next = Now + .12;
            return false;
        }
        // 地形回执可能先于上一次挥动结束。等手持动作空闲，再验证下一次点击的落点。
        float UsePhase;
        FVector UseTarget;
        if (Local->Hands().GetUse(UsePhase, UseTarget)) return false;
        const FVector Target = Site(Local, Run->Step);
        FVector2D Pixel, Size;
        GEngine->GameViewport->GetViewportSize(Size);
        FVector Eye, Aim;
        FHitResult Hit;
        // 等相机管理器完成转身并刷新投影，慢帧下不能只按经过的时间判断。
        if (!PC->ProjectWorldLocationToScreen(Target, Pixel) || Pixel.X < 0 || Pixel.Y < 0 ||
            Pixel.X >= Size.X || Pixel.Y >= Size.Y ||
            !PC->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return false;
        const FTerrainBrush Brush(Tools[Run->Step],5);
        const auto Result = Local->TerrainTool().TraceBrush(Brush, Eye, Aim, Hit);
        UE_LOG(LogTemp, Display, TEXT("NetworkTerrain step=%d pixel=%s preview=%d error=%.1fcm"),
            Run->Step, *(Pixel / Size).ToString(), int32(Result), FVector::Dist(Hit.ImpactPoint, Target));
        if (!TestTrue(TEXT("客户端仅预览施工点"), Result == GH::Interaction::ESiteResult::Ready &&
            Local->TerrainTool().EditTerrain(Brush, Eye, Aim).IsEmpty())) return true;
        if (!Run->Step)
        {
            Run->TunnelStart = Hit.ImpactPoint;
            Run->Direction = Aim;
        }
        if (!TestTrue(TEXT("指向施工位置"), PointAtHome(Pixel / Size, false))) return true;
        const auto At = View->LastPoint;
        const FModifierKeysState Shift(true,false,false,false,false,false,false,false,false);
        const auto Default = View->BrushInput.Settings(Brush.Tool).HalfMeters;
        if (!TestTrue(TEXT("钻机记住当前半径，填土铲独立"),Default ==
            (Run->Step == 1 ? Brush.HalfMeters : FTerrainBrush(Brush.Tool).HalfMeters))) return true;
        for (uint8 Step = Default; Step < Brush.HalfMeters; ++Step)
            View->OnMouseWheel(View->GetCachedGeometry(),FPointerEvent(0,At,At,{},EKeys::MouseWheelAxis,1.f,Shift));
        View->Tick(View->GetCachedGeometry(),Now,0.f);
        if (!TestTrue(TEXT("鼠标预览点与场景射线相交处一致"), View->BrushInput.Ready() && View->BrushInput.Target() &&
            View->BrushInput.Target()->ImpactPoint.Equals(Hit.ImpactPoint, 1.) &&
            View->LocalPointer(View->BrushInput.Target()->Pointer).Equals(
                FVector2f(Pixel / Size * FVector2D(View->GetCachedGeometry().GetLocalSize())), 1.f))) return true;
        const auto Param = [&](FName Name)
        {
            const auto V = View->GroundMaterial->K2_GetVectorParameterValue(Name);
            return FVector(V.R,V.G,V.B);
        };
        auto Expected = Brush;
        Expected.FitSurface(Hit,Aim);
        if (Run->Step == 0) Run->bTunnel = Expected.Tool == ETool::Tunnel;
        const FVector End = Hit.ImpactPoint + (Expected.Tool == ETool::Tunnel ? Aim * (100. * Expected.LengthM) : FVector::ZeroVector);
        if (!TestTrue(TEXT("地表高亮和笔刷的两个端点及半径一致"),View->GroundMaterial.IsValid() &&
            Hit.GetComponent()->GetMaterial(0) == View->GroundMaterial.Get() &&
            Param("StartCm").Equals(Hit.ImpactPoint,1.) && Param("EndCm").Equals(End,1.) &&
            View->GroundMaterial->K2_GetScalarParameterValue("BrushRadius") == Brush.RadiusCm())) return true;
        if (!TestTrue(TEXT("点击施工位置"), PointAtHome(Pixel / Size, true)) ||
            !TestTrue(TEXT("手持动作与预览复用命中点"),Local->Hands().GetUse(UsePhase, UseTarget) &&
                UseTarget.Equals(Hit.ImpactPoint,1.)) ||
            !TestTrue(TEXT("点击标记停在预览位置"), View->BrushInput.ClickUntil > Now && View->BrushInput.LastClick.Equals(Hit.ImpactPoint, 1.))) return true;
        Run->bWaiting = true;
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArrivalTest, "GalaxyHaven.Chart.Arrival",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArrivalTest::RunTest(const FString&)
{
    auto* World = GEngine->GameViewport->GetWorld();
    if (World->GetNetMode() != NM_Standalone) return true;
    auto* PC = World->GetFirstPlayerController();
    const auto Start = MakeShared<FVector>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Time = FPlatformTime::Seconds()]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if ((!Walker || !Walker->GetCharacterMovement()->IsMovingOnGround()) && FPlatformTime::Seconds()-Time < 15)
            return false;
        if (!TestNotNull(TEXT("单机启动后直接控制地表角色"), Walker)) return true;
        const auto* Mesh = Walker->GetMesh();
        TestTrue(TEXT("使用 A6 和第三人称动画蓝图"), Mesh->GetSkeletalMeshAsset() &&
            Mesh->GetSkeletalMeshAsset()->GetName() == TEXT("SKM_A6") &&
            Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->GetClass()->GetName() == TEXT("ABP_Unarmed_C"));
        const auto View = PlanetView();
        TestTrue(TEXT("无需点击即可输入"), View && View->HasKeyboardFocus());
        TestTrue(TEXT("环视捕获鼠标"), View && View->HasMouseCapture());
        if (!View) return true;
        const auto& Geo = View->GetCachedGeometry();
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        UE_LOG(LogTemp, Display, TEXT("Arrival viewport: %.0fx%.0f HUD scale %.3f"), Pixels.X, Pixels.Y,
            Pixels.X/Geo.GetLocalSize().X);
        TestTrue(TEXT("工具栏保留布局空间"), Geo.GetLocalSize().X >= 950 && Geo.GetLocalSize().Y >= 630);
        CaptureHome(TEXT("Arrival"));
        return true;
    }));
    // 高分辨率截图会阻塞渲染帧，等截图完成再开始计时。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([PC, Start]
    {
        if (FScreenshotRequest::IsScreenshotRequested()) return false;
        if (PC->GetPawn()) *Start = PC->GetPawn()->GetActorLocation();
        SendWalkKey(EKeys::LeftShift,true);
        SendWalkKey(EKeys::W,true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.45f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Start]
    {
        SendWalkKey(EKeys::W,false);
        SendWalkKey(EKeys::LeftShift,false);
        const double Travel = PC->GetPawn() ? FVector::Dist(*Start,PC->GetPawn()->GetActorLocation()) : 0;
        UE_LOG(LogTemp,Display,TEXT("Arrival walk: %.1f cm"), Travel);
        TestTrue(TEXT("首次按 Shift + W 移动"), Travel > 25);
        auto View = PlanetView();
        if (!TestTrue(TEXT("默认鼠标环视"), View && View->IsMouseLook())) return true;
        const auto& Geo = View->GetCachedGeometry();
        const auto P = View->AimPoint();
        const FVector2D Delta(180,420);
        const FPointerEvent Motion(0,P+Delta,P,TSet<FKey>{},EKeys::Invalid,0,FModifierKeysState());
        View->OnMouseMove(Geo,Motion);
        TestTrue(TEXT("大幅移动鼠标时俯角止于地表，画面不会倒转"), View->Camera.Elevation == -78.);
        SendWalkKey(EKeys::Home,true);
        SendWalkKey(EKeys::Home,false);
        const FPointerEvent Zoom(0,P,P,TSet<FKey>{},EKeys::MouseScrollUp,6,FModifierKeysState());
        View->OnMouseWheel(Geo,Zoom);
        TestTrue(TEXT("拉近突破旧下限并保留阻尼"), View->Camera.TargetDistance < 200 && View->Camera.CurrentDistance > 300);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.75f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (auto View = PlanetView()) TestTrue(TEXT("滚轮缩放收敛"), View->Camera.CurrentDistance < 150);
        SendWalkKey(EKeys::V,true);
        SendWalkKey(EKeys::V,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,PC]
    {
        auto View = PlanetView();
        TestTrue(TEXT("整星视角保持控制原地表角色"), View && View->Camera.CurrentDistance > 40000 &&
            Cast<AGHPlanetCharacter>(PC->GetPawn()));
        CaptureHome(TEXT("OrbitZoom"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]
    {
        SendWalkKey(EKeys::Home,true);
        SendWalkKey(EKeys::Home,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        SendWalkKey(EKeys::Escape,true);
        SendWalkKey(EKeys::Escape,false);
        auto View = PlanetView();
        TestTrue(TEXT("Home 回到地表，Esc 释放鼠标"), View && FMath::Abs(View->Camera.CurrentDistance - 400) < 2 &&
            !View->IsMouseLook() && !View->HasMouseCapture());
        if (!View) return true;
        auto& Slate = FSlateApplication::Get();
        const auto& Geo = View->GetCachedGeometry();
        const FVector2D P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        const auto Path = Slate.LocateWindowUnderMouse(P, {Slate.FindWidgetWindow(View.ToSharedRef()).ToSharedRef()});
        const auto Mouse = [&](FKey Key, TSet<FKey> Keys, FVector2D Delta = FVector2D::ZeroVector)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, P + Delta, P, Keys, Key, 0, FModifierKeysState());
        };
        const auto CheckLook = [&](const TCHAR* Step)
        {
            const auto Before = View->Camera.Actor()->GetActorQuat();
            Slate.RoutePointerMoveEvent(Path, Mouse(EKeys::Invalid, {}, FVector2D(45,0)), false);
            View->UpdateFollowCamera();
            TestTrue(Step, View->IsMouseLook() && View->HasKeyboardFocus() && View->HasMouseCapture() &&
                View->GetCursor() == EMouseCursor::None && !View->Camera.Actor()->GetActorQuat().Equals(Before));
        };
        const auto Right = EKeys::RightMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Right, {Right}));
        Slate.RoutePointerUpEvent(Path, Mouse(Right, {}));
        CheckLook(TEXT("松开右键后仍能环视"));
        const auto Left = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Left, {Left}));
        SendWalkKey(EKeys::Escape,true);
        SendWalkKey(EKeys::Escape,false);
        Slate.RoutePointerUpEvent(Path, Mouse(Left, {}));
        TestTrue(TEXT("按住左键时 Esc 释放鼠标，松键不重新捕获"),!View->HasMouseCapture() && !View->IsMouseLook());
        Slate.RoutePointerDownEvent(Path, Mouse(Right, {Right}));
        Slate.RoutePointerUpEvent(Path, Mouse(Right, {}));
        CheckLook(TEXT("取消按压后可重新环视"));
        Slate.SetKeyboardFocus(Slate.GetGameViewport());
        TestTrue(TEXT("焦点离开地表时释放鼠标"), !View->HasMouseCapture() && !View->IsMouseLook());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("ResumeLook")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        auto View = PlanetView();
        if (!View) return true;
        const auto Before = View->Camera.Actor()->GetActorQuat();
        const double Distance = View->Camera.TargetDistance;
        TestTrue(TEXT("点击恢复环视取回焦点和鼠标"), ClickButton(TEXT("ResumeLook")) &&
            View->HasKeyboardFocus() && View->IsMouseLook());
        View->UpdateFollowCamera();
        TestTrue(TEXT("恢复环视保留朝向和缩放"), View->Camera.Actor()->GetActorQuat().Equals(Before) &&
            View->Camera.TargetDistance == Distance);
        TestTrue(TEXT("从地表返回星图"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    const auto BeforeDrag = MakeShared<FVector2D>(FVector2D::ZeroVector);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,BeforeDrag]
    {
        auto& Slate = FSlateApplication::Get();
        const auto Title = FindWidget(Slate.GetGameViewport().ToSharedRef(),"PlanetTitle");
        if (!TestTrue(TEXT("星球详情有标题栏"),Title.IsValid())) return true;
        const auto Window = Slate.FindWidgetWindow(Title.ToSharedRef());
        const auto& Geo = Title->GetCachedGeometry();
        const FVector2D A = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f), B = A-FVector2D(75,10);
        *BeforeDrag = A;
        const auto From = Slate.LocateWindowUnderMouse(A,{Window.ToSharedRef()});
        const auto To = Slate.LocateWindowUnderMouse(B,{Window.ToSharedRef()});
        const auto Key = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(From,FPointerEvent(0,A,A,{Key},Key,0,FModifierKeysState()));
        Slate.RoutePointerMoveEvent(To,FPointerEvent(0,B,A,{Key},EKeys::Invalid,0,FModifierKeysState()),false);
        Slate.RoutePointerUpEvent(To,FPointerEvent(0,B,B,{},Key,0,FModifierKeysState()));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,BeforeDrag]
    {
        const auto Title = FindWidget(FSlateApplication::Get().GetGameViewport().ToSharedRef(),"PlanetTitle");
        if (!Title) return true;
        const auto& Geo = Title->GetCachedGeometry();
        const FVector2D End = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
        TestTrue(TEXT("详情在视口中随标题移动"), (*BeforeDrag-End).Equals(FVector2D(75,10),3));
        CaptureHome(TEXT("ArrivalChart"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("可从星图打开背包"), ClickButton(TEXT("ToggleBag")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("ArrivalBag")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("从背包返回星图"), ClickButton(TEXT("ToggleBag")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHChartMouseTest, "GalaxyHaven.Chart.Mouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHChartMouseTest::RunTest(const FString&)
{
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        auto& Slate = FSlateApplication::Get();
        auto Viewport = Slate.GetGameViewport();
        auto Canvas = Viewport ? FindChart(Viewport.ToSharedRef()) : nullptr;
        if (!Canvas)
        {
            AddError(TEXT("未找到当前游戏视口中的星图"));
            return true;
        }
        auto* State = GEngine->GameViewport->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetChart().Planets.Num() != 26 || !State->GetChart().HasFrontier())
        {
            AddError(TEXT("公共星图尚未就绪"));
            return true;
        }
        Canvas->ResetView();
        const auto Geometry = Canvas->GetCachedGeometry();
        const FVector2f Size(Geometry.GetLocalSize());
        const auto& First = State->GetChart().Planets[1];
        const auto Star = FGHChartCamera().Project(First.Position, Size);
        const auto Center = Size * .5f;
        const auto Left = EKeys::LeftMouseButton;
        const auto Window = Slate.FindWidgetWindow(Canvas.ToSharedRef());
        if (!TestTrue(TEXT("星图窗口就绪"), Window.IsValid())) return true;
        const auto PathAt = [&](FVector2f Point)
        {
            return Slate.LocateWindowUnderMouse(Geometry.LocalToAbsolute(Point), {Window.ToSharedRef()});
        };
        if (!PathAt(Star).ContainsWidget(Canvas.Get()))
        {
            AddError(TEXT("首站未命中星图画布"));
            return true;
        }
        const TSet<FKey> Held{Left}, Empty;
        const auto Mouse = [&](FVector2f Point, const TSet<FKey>& Buttons, FKey Key, float Scroll = 0.f)
        {
            const auto Screen = Geometry.LocalToAbsolute(Point);
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Screen, Screen, Buttons,
                                 Key, Scroll, FModifierKeysState());
        };
        const auto Click = [&](FVector2f P)
        {
            Slate.RoutePointerDownEvent(PathAt(P), Mouse(P, Held, Left));
            Slate.RoutePointerUpEvent(PathAt(P), Mouse(P, Empty, Left));
        };

        // 在游戏自己的 Slate 路径分派事件，不移动系统鼠标。
        Click(Center);
        Slate.RouteMouseWheelOrGestureEvent(PathAt(Star), Mouse(Star, Empty, EKeys::MouseScrollUp, 1));
        TestEqual(TEXT("滚轮放大"), Canvas->ZoomPercent(), 120);
        Click(Star);
        TestEqual(TEXT("点击选中初林"), Canvas->Selected().Id, First.Id);
        auto Published = State->GetChart();
        auto& Opened = Published.Planets[1];
        Published.Planets[0].Resources = TEXT("中央主星实时说明");
        Opened.Resources = TEXT("开星后的实际物产");
        Opened.DiameterM = First.DiameterM == 500 ? 510 : 500;
        State->OnChartChanged.Broadcast(Published);
        TestTrue(TEXT("留守玩家收到开星结果，保留选择和缩放"),
            Canvas->Selected().Id == First.Id && Canvas->Selected().Resources == Opened.Resources &&
            Canvas->Selected().DiameterM == Opened.DiameterM && Canvas->ZoomPercent() == 120);
        TestTrue(TEXT("详情列出主星和所选星球"), Canvas->Route().Contains(First.Name) && Canvas->Route().Contains(TEXT("银河中心")));
        Canvas->ResetView();
        Slate.RoutePointerDownEvent(PathAt(Star), Mouse(Star, Held, Left));
        Slate.RoutePointerMoveEvent(PathAt(Center), Mouse(Center, Held, EKeys::Invalid), false);
        Slate.RoutePointerUpEvent(PathAt(Center), Mouse(Center, Empty, Left));
        TestEqual(TEXT("拖动松开不会切换星球"), Canvas->Selected().Id, First.Id);
        Click(Center * 2.f - Star);
        TestEqual(TEXT("点击平移后的主星"), Canvas->Selected().Id, FString(TEXT("C")));
        TestEqual(TEXT("未选中的星球也收到新说明"), Canvas->Selected().Resources, Published.Planets[0].Resources);
        State->OnChartChanged.Broadcast(State->GetChart());
        Canvas->ResetView();
        if (State->Planet().Node())
        {
            Click(FGHChartCamera().Project(State->Planet().Node()->Position, Size));
            TestEqual(TEXT("点击本局星球"), Canvas->Selected().Id, State->GetChart().Generation.PlanetId);
        }
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeTest, "GalaxyHaven.Chart.Home",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHomeTest::RunTest(const FString&)
{
    auto* World = GEngine->GameViewport->GetWorld();
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!State) return false;
    const auto& Home = State->Planet().Node();
    const auto Terrain = State->Planet().Terrain();
    const auto& Generation = State->GetChart().Generation;
    if (!TestTrue(TEXT("当前星球与地形已就绪"), Home && Terrain.IsValid())) return false;
    TestEqual(TEXT("星图显示获选星球"), Home->Id, Generation.PlanetId);
    TestEqual(TEXT("星图直径与生成描述一致"), Home->DiameterM, Generation.DiameterM);
    TestEqual(TEXT("地形半径与生成描述一致"), Terrain->Radius(), Generation.DiameterM * .5);
    const auto& Sites = Terrain->Landmarks();
    TestTrue(TEXT("轨道近景对准本星地标"), Sites.OrbitFocus() ==
        (State->Planet().Role() == EGHPlanetRole::Hub ? Sites.Plateau : Sites.Mouth));
    if (World->GetNetMode() != NM_Standalone) return !HasAnyErrors();
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    auto Canvas = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
    if (!Canvas) return false;
    // 自动化使用独立的地形，离开后恢复玩家的修改。
    const auto SavedTerrain = State->Planet().HomeTerrain;
    const auto SavedPieces = MoveTemp(State->Planet().Structures().HomePieces);
    State->Planet().HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(*Terrain);
    Canvas->SelectHome();
    auto* PC = World->GetFirstPlayerController();
    TWeakObjectPtr<AActor> Original = PC->GetViewTarget();
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeChart")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("点击进入家园"), ClickButton(TEXT("EnterHome")));
        TestTrue(TEXT("切换到家园场景"), FindWidget(FSlateApplication::Get().GetGameViewport().ToSharedRef(),
            TEXT("SGHPlanetView")).IsValid());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, Radius = Terrain->Radius(), Start = FPlatformTime::Seconds()]
    {
        if (!HasAnyErrors() && PC->GetViewTarget() == Original.Get() && FPlatformTime::Seconds() - Start < 25) return false;
        auto* Scene = PC->GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet().Scene();
        if (!TestNotNull(TEXT("游戏层创建家园场景"), Scene)) return true;
        TestFalse(TEXT("相机不再持有地表碰撞"), PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeSurface")) != nullptr);
        TInlineComponentArray<UDynamicMeshComponent*> Components(Scene);
        double Volume = 0;
        for (auto* Surface : Components)
        {
            if (!Surface->ComponentHasTag(TEXT("HomeSurface"))) continue;
            const auto* Mesh = Surface->GetMesh();
            for (const int32 I : Mesh->TriangleIndicesItr())
            {
                Volume += Mesh->GetTriNormal(I).Dot(Mesh->GetTriCentroid(I)) * Mesh->GetTriArea(I) / 3e6;
            }
        }
        const double Sphere = 4. * UE_DOUBLE_PI * FMath::Cube(Radius) / 3.;
        TestTrue(TEXT("表面朝外且体积与生成半径相符"), Volume > .83 * Sphere && Volume < 1.2 * Sphere);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(2));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeOrbit")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Focus = Sites.OrbitFocus().GetSafeNormal()]
    {
        const FVector Before = PC->GetViewTarget()->GetActorLocation();
        if (auto* Surface = HomeSurface(PC))
        {
            FHitResult Hit;
            TestTrue(TEXT("相机向球心的射线命中岩土"), PC->GetWorld()->LineTraceSingleByChannel(Hit, Before,
                Surface->GetComponentLocation(), ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeTerrain), true)));
        }
        TestTrue(TEXT("点击地标视角"), ClickButton(TEXT("LandmarkView")));
        TestTrue(TEXT("观察距离变化"), FVector::Dist(Before, PC->GetViewTarget()->GetActorLocation()) > 10000);
        const auto Direction = GH::Planet::FrameFor(PC->GetWorld()).UpAt(PC->GetViewTarget()->GetActorLocation());
        TestTrue(TEXT("镜头位于本局地标上方"), Direction.Dot(Focus) > .999);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.8f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeCave")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        auto& Slate = FSlateApplication::Get();
        auto Scene = FindWidget(Slate.GetGameViewport().ToSharedRef(), TEXT("SGHPlanetView"));
        if (!Scene) return true;
        auto Window = Slate.FindWidgetWindow(Scene.ToSharedRef());
        const auto& Geo = Scene->GetCachedGeometry();
        const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        const auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
        auto* Camera = PC->GetViewTarget();
        const FVector Before = Camera->GetActorLocation();
        const auto Event = [&](FVector2D Point, FKey Key, TSet<FKey> Keys, float Delta)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Point, P, Keys, Key, Delta, FModifierKeysState());
        };
        const auto Left = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(Path, Event(P, Left, {Left}, 0));
        Slate.RoutePointerMoveEvent(Path, Event(P + FVector2D(80, -55), EKeys::Invalid, {Left}, 0), false);
        Slate.RoutePointerUpEvent(Path, Event(P, Left, {}, 0));
        TestTrue(TEXT("拖动环绕"), FVector::Dist(Before, Camera->GetActorLocation()) > 100);
        const auto Moved = Camera->GetActorLocation();
        Slate.RouteMouseWheelOrGestureEvent(Path, Event(P, EKeys::MouseScrollUp, {}, 12));
        TestTrue(TEXT("滚轮拉近地表"), FVector::Dist(Moved, Camera->GetActorLocation()) > 3000);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeGround")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    const auto StartPoint = MakeShared<FVector>(FVector::ZeroVector);
    const auto Center = MakeShared<FVector>(FVector::ZeroVector);
    const TWeakObjectPtr<APawn> PreviousPawn = PC->GetPawn();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Center]
    {
        auto* Surface = HomeSurface(PC);
        if (!Surface) return true;
        *Center = Surface->GetComponentLocation();
        TestTrue(TEXT("点击降落地表"), ClickButton(TEXT("Land")));
        TestNotNull(TEXT("已控制地表角色"), Cast<AGHPlanetCharacter>(PC->GetPawn()));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.65f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        const auto* Move = Walker->GetCharacterMovement();
        *StartPoint = Walker->GetActorLocation();
        const FVector Up = (*StartPoint - *Center).GetSafeNormal();
        TestTrue(TEXT("站稳地面"), Move->IsMovingOnGround());
        FHitResult Feet;
        const auto Fill = GH::Planet::ETool::Fill;
        TestTrue(TEXT("禁止向脚下填土"), Walker->TerrainTool().TraceBrush(Fill, *StartPoint, -Up, Feet) ==
            GH::Interaction::ESiteResult::Overlap && Walker->TerrainTool().EditTerrain(Fill, *StartPoint, -Up).IsEmpty());
        TestTrue(TEXT("脚下指向球心"), Walker->GetActorUpVector().Dot(Up) > .999);
        TestTrue(TEXT("相机保持局部竖直"), PC->GetViewTarget()->GetActorUpVector().Dot(Up) > .9);
        CaptureHome(TEXT("HomeWalk"));
        SendWalkKey(EKeys::SpaceBar, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.32f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        SendWalkKey(EKeys::SpaceBar, false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        TestTrue(TEXT("沿半径向外起跳"), Walker->GetCharacterMovement()->IsFalling() &&
            FVector::Dist(Walker->GetActorLocation(), *Center) > FVector::Dist(*StartPoint, *Center) + 45);
        CaptureHome(TEXT("HomeJump"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.95f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        TestTrue(TEXT("跳跃后再次着地"), Walker->GetCharacterMovement()->IsMovingOnGround());
        SendWalkKey(EKeys::W, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint, Center]
    {
        SendWalkKey(EKeys::W, false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        const FVector Up = (Walker->GetActorLocation() - *Center).GetSafeNormal();
        TestTrue(TEXT("按 W 移动超过三米"), FVector::Dist(*StartPoint, Walker->GetActorLocation()) > 300);
        TestTrue(TEXT("移动后重力仍指向球心"), Walker->GetCharacterMovement()->GetGravityDirection().Dot(Up) < -.99999);
        TestTrue(TEXT("角色随曲面转动"), Walker->GetActorUpVector().Dot(Up) > .999);
        CaptureHome(TEXT("HomeStride"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        TestTrue(TEXT("单击挖掘，移除原碰撞"), ClickBrush(*PC, GH::Planet::ETool::Dig, TEXT("Dig"), -.2));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        TestTrue(TEXT("单击填充，增加新碰撞"), ClickBrush(*PC, GH::Planet::ETool::Fill, TEXT("Fill"), .21));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    const auto Entrance = MakeShared<FHitResult>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Entrance]
    {
        TestTrue(TEXT("沿视线开凿并容纳角色胶囊"), ClickBrush(*PC, GH::Planet::ETool::Tunnel, TEXT("Tunnel"), -.04, &Entrance.Get()));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeEdits")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this] { TestTrue(TEXT("返回全景"), ClickButton(TEXT("Land"))); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this] { TestTrue(TEXT("继续行走"), ClickButton(TEXT("Land"))); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    // 在南半球的实际网格上复测，排除沿世界 Z 轴起跳或始终朝上的实现。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Center]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        auto* Surface = HomeSurface(PC);
        if (!Walker || !Surface) return true;
        for (int32 I = 0; I < 16; ++I)
        {
            const FVector Up = FRotator(-72, 22.5 * I, 0).Vector();
            FHitResult Hit;
            if (!PC->GetWorld()->LineTraceSingleByChannel(Hit, *Center + Up * 12500, *Center, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(SouthLanding), true)) || Up.Dot(Hit.ImpactNormal) < .96) continue;
            Walker->GetCharacterMovement()->StopMovementImmediately();
            Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
            Walker->SetActorLocationAndRotation(Hit.ImpactPoint + Up * 165,
                FRotationMatrix::MakeFromZX(Up, FVector::ForwardVector).Rotator(), false, nullptr, ETeleportType::TeleportPhysics);
            return true;
        }
        AddError(TEXT("南半球未找到测试落点"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.85f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker) return true;
        *StartPoint = Walker->GetActorLocation();
        TestTrue(TEXT("在南半球站稳"), Walker->GetCharacterMovement()->IsMovingOnGround() &&
            Walker->GetCharacterMovement()->GetGravityDirection().Z > .9 && Walker->GetActorUpVector().Z < -.9);
        SendWalkKey(EKeys::SpaceBar, true);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, StartPoint]
    {
        SendWalkKey(EKeys::SpaceBar, false);
        TestTrue(TEXT("南半球跳跃时世界 Z 减小"), PC->GetPawn() && PC->GetPawn()->GetActorLocation().Z < StartPoint->Z - 45);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.95f));
    // 在赤道搭建岩柱，切断中段。这里的重力沿世界 -X，能区分球形重力和默认 -Z。
    const auto Base = MakeShared<FVector>(FVector::ZeroVector);
    const auto Body = MakeShared<TWeakObjectPtr<UPrimitiveComponent>>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Center, Base]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        TestTrue(TEXT("南半球跳跃后落地"), Walker && Walker->GetCharacterMovement()->IsMovingOnGround());
        auto View = PlanetView();
        if (!View || !ClickButton(TEXT("Land"))) return true;
        auto& Field = *State->Planet().HomeTerrain;
        int32 X = FMath::CeilToInt(Field.Radius() + Field.SurfaceHeight(FVector::ForwardVector));
        while (X > 0 && Field.Density(FIntVector(X,0,0)) >= 0) --X;
        *Base = FVector(X,0,0);
        TSet<FIntVector> Dirty;
        for (int32 I = 0; I <= 10; I += 2)
            Dirty.Append(Field.Apply(GH::Planet::ETool::Fill, *Base + FVector(I,0,0), FVector::ForwardVector));
        State->Planet().Scene()->RefreshTerrain(Dirty.Array());
        const FVector Look = FVector(-.28,-1,0).GetSafeNormal();
        PC->GetViewTarget()->SetActorLocationAndRotation(*Center + *Base * 100 + FVector(1150,2000,0),
            FRotationMatrix::MakeFromXZ(Look, FVector::ForwardVector).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("RockBefore")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Base, Body, StartPoint]
    {
        auto* Scene = State->Planet().Scene();
        if (!TestNotNull(TEXT("岩柱所在场景"), Scene)) return true;
        auto& Field = *State->Planet().HomeTerrain;
        const int32 Old = Field.Rocks().Num();
        const auto Cut = Field.PlanBrush(GH::Planet::ETool::Tunnel, *Base + FVector(6,0,0), -FVector::ForwardVector, 0);
        State->Planet().CommitBrush(Cut, [] { return true; });
        const auto& Rocks = Scene->GetRocks();
        if (!TestTrue(TEXT("断柱后生成岩块"), Rocks.Num() > Old)) return true;
        int32 Largest = Old;
        for (int32 I = Old + 1; I < Rocks.Num(); ++I)
            if (Field.Rocks()[I]->Cells.Num() > Field.Rocks()[Largest]->Cells.Num()) Largest = I;
        *Body = Cast<UPrimitiveComponent>(Rocks[Largest]->GetRootComponent());
        if (!TestTrue(TEXT("岩块启用物理模拟"), Body->IsValid() && Body->Get()->IsSimulatingPhysics())) return true;
        *StartPoint = Body->Get()->GetCenterOfMass();
        UE_LOG(LogTemp, Display, TEXT("Collapse: pieces=%d mass=%.0fkg start=%s"),
            Rocks.Num()-Old, Body->Get()->GetMass(), *StartPoint->ToString());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Body, StartPoint]
    {
        if (!Body->IsValid()) return true;
        const FVector Offset = Body->Get()->GetCenterOfMass() - *StartPoint;
        UE_LOG(LogTemp, Display, TEXT("Collapse: free fall=%s"), *Offset.ToString());
        TestTrue(TEXT("沿球心方向加速下落"), Offset.X < -60 && Offset.X > -220 && FMath::Abs(Offset.Z) < 10);
        CaptureHome(TEXT("RockFall"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(2.2f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Body, Base, Center]
    {
        if (!Body->IsValid()) return true;
        const FVector Position = (Body->Get()->GetCenterOfMass() - *Center) / 100;
        const double Height = Position.Size() - Base->X;
        UE_LOG(LogTemp, Display, TEXT("Collapse: height after impact=%.2fm"), Height);
        TestTrue(TEXT("地面接住岩块"), Height > -2 && Height < 7);
        CaptureHome(TEXT("RockLanded"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, PreviousPawn, Body, StartPoint]
    {
        if (Body->IsValid()) *StartPoint = Body->Get()->GetCenterOfMass();
        TestTrue(TEXT("点击返回"), ClickButton(TEXT("LeaveHome")));
        TestFalse(TEXT("离开后清理岩块刚体"), Body->IsValid());
        TestTrue(TEXT("恢复原角色"), PC->GetPawn() == PreviousPawn.Get());
        TestTrue(TEXT("恢复原视角"), PC->GetViewTarget() == Original.Get());
        auto Restored = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
        TestTrue(TEXT("保留选择"), Restored && Restored->IsActiveSelected());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("重新进入家园"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, Entrance, State, SavedTerrain, SavedPieces, StartPoint, Start = FPlatformTime::Seconds()]
    {
        if (PC->GetViewTarget() == Original.Get() && FPlatformTime::Seconds() - Start < 60) return false;
        const auto Aim = (Entrance->ImpactPoint - Entrance->TraceStart).GetSafeNormal();
        TestTrue(TEXT("重新进入后洞口仍然畅通"), PC->GetViewTarget() != Original.Get() && Entrance->bBlockingHit &&
            !PC->GetWorld()->LineTraceTestByChannel(Entrance->TraceStart, Entrance->ImpactPoint + Aim * 500,
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeRevisit), true, PC->GetPawn())));
        bool bRestored = false;
        if (auto* Scene = State->Planet().Scene())
            for (const auto& Actor : Scene->GetRocks())
                bRestored |= FVector::Dist(CastChecked<UPrimitiveComponent>(Actor->GetRootComponent())->GetCenterOfMass(), *StartPoint) < 80;
        TestTrue(TEXT("再次进入时岩块保留坍塌后的位置"), bRestored);
        TestTrue(TEXT("离开测试家园"), ClickButton(TEXT("LeaveHome")));
        State->Planet().HomeTerrain = SavedTerrain;
        State->Planet().Structures().HomePieces = SavedPieces;
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingInputTest, "GalaxyHaven.Network.PlacementInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBuildingInputTest::RunTest(const FString&)
{
    return FGHStockUITestRun::Start(*this,TEXT("PlacementInput"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHContinuousPlacementTest, "GalaxyHaven.Network.ContinuousPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHContinuousPlacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    // 固定时钟分别送入回执、场景与库存版本，避免靠真实网络制造特定乱序。
    {
        FGHBuildRequest First;
        First.Kind = uint8(EPart::Module);
        First.Spec.Material = 1;
        First.Spec.Shape = EGHShape::Rod1;
        First.Revision = 3;
        First.Aim = FVector::ForwardVector;
        FGHBuildRequest Next = First;
        Next.Aim = FVector::RightVector;
        Next.Hit.X = 100.;
        TestTrue(TEXT("确认时允许准星在同一实际落点内移动"), FPlacementSequence::SamePlacement(First, Next));
        Next.Grip.bManual = true;
        TestFalse(TEXT("自动切换到手动抓取必须重新确认"), FPlacementSequence::SamePlacement(First, Next));
        auto End = Next;
        End.Grip.Local.Z = 1.;
        TestFalse(TEXT("中点改为端部抓取必须重新确认"), FPlacementSequence::SamePlacement(Next, End));
        Next.Grip = {};
        auto Span = First;
        Span.Pattern = EGHBuildPattern::Span;
        Span.SeamsCm = {400.};
        Span.SegmentMaterials = {1,2};
        auto Updated = Span;
        Updated.SeamsCm[0] -= 20.;
        TestFalse(TEXT("移动接缝需重新确认"),FPlacementSequence::SamePlacement(Span,Updated));
        Updated = Span;
        Updated.SegmentMaterials[1] = 1;
        TestFalse(TEXT("单段改材需重新确认"),FPlacementSequence::SamePlacement(Span,Updated));
        Updated = First;
        Updated.Twist = FRotator(30.,0.,0.).Quaternion();
        TestFalse(TEXT("连续旋转需重新确认"),FPlacementSequence::SamePlacement(First,Updated));
        Updated = First;
        Updated.Layers = 2;
        TestTrue(TEXT("拖动增层保留原锚点，确认时须核对新批次"),
            FPlacementSequence::SameAnchor(First,Updated) && !FPlacementSequence::SameBatch(First,Updated));
        TestFalse(TEXT("改变层高需重新确认"),FPlacementSequence::SamePlacement(First,Updated));
        Updated = First;
        Updated.bCutStart = true;
        TestFalse(TEXT("调换保留端需重新确认"),FPlacementSequence::SamePlacement(First,Updated));
        ++Next.InventoryRevision;
        TestFalse(TEXT("库存版本变化需重新确认"), FPlacementSequence::SamePlacement(First, Next));
        ++Next.Revision;
        using EStatus = FPlacementSequence::EStatus;
        FPlacementSequence Sequence;
        const FObjectKey Character(AGHPlanetCharacter::StaticClass());
        const FObjectKey Other(APlayerController::StaticClass());
        FGHBuildReply Reply;
        Reply.Operation = 7;
        Reply.Result = EPlacement::Ready;
        Reply.Revision = 4;
        Sequence.Await(7, 15., Character);
        Sequence.Poll(Reply, 3, 0, 10., Character);
        TestTrue(TEXT("回执先到仍等场景"), Sequence.Pending() == 7);
        Sequence.Poll(Reply, 4, 0, 10., Character);
        TestFalse(TEXT("场景追平立即放行"), Sequence.Pending() != 0);
        Sequence.Await(7, 15., Character);
        --Reply.Operation;
        Sequence.Poll(Reply, 4, 0, 10., Character);
        TestTrue(TEXT("场景先到，旧操作回执不解锁"), Sequence.Pending() == 7);
        ++Reply.Operation;
        Sequence.Poll(Reply, 4, 0, 15., Character);
        TestTrue(TEXT("截止时收到匹配回执可放行"), !Sequence.Pending());
        Sequence.Await(7, 15., Character);
        Reply.Result = EPlacement::Stale;
        Sequence.Poll(Reply, 3, 0, 11., Character);
        TestTrue(TEXT("过期拒绝先同步现场"), Sequence.Pending() == 7);
        Sequence.Poll(Reply, 4, 0, 12., Character);
        TestTrue(TEXT("过期拒绝同步后等待用户重试"), !Sequence.Pending());
        Sequence.Await(7, 15., Character);
        Reply.Result = EPlacement::Ready;
        Sequence.Poll(Reply, 3, 0, 15., Character);
        TestTrue(TEXT("已成功但场景尚未到达时仍锁定"), Sequence.Pending() == 7);
        Reply.Operation = 8;
        TestTrue(TEXT("新回执不能替代原操作，超时仅查询原号"),Sequence.Poll(Reply, 4, 0, 18., Character) && Sequence.Pending() == 7);
        Reply.Operation = 7;
        Sequence.Poll(Reply, 4, 0, 19., Character);
        TestFalse(TEXT("查询后现场已追平，解除锁定"),Sequence.Pending() != 0);
        Sequence.Await(8, 20., Character);
        Sequence.Discard(7, Character);
        TestTrue(TEXT("旧蓝图操作结束不清除新请求"), Sequence.Pending() == 8 && Sequence.Status(7, Character) == EStatus::Replaced);

        // 专服拒绝旧报价时，场景和背包可能分别先于回执到达。收到同号回执后不重发查询。
        Reply.Operation = 8;
        Reply.Action = EGHBuildAction::Blueprint;
        Reply.Result = EPlacement::Stale;
        Reply.InventoryRevision = 8;
        TestTrue(TEXT("过期蓝图只追平现场不可解锁，超时也不重查已知结果"),
            !Sequence.Poll(Reply,4,7,21., Character) && Sequence.Pending() == 8);
        TestTrue(TEXT("已收到旧报价拒绝，等待库存而非显示失败"),
            Sequence.Status(8, Character) == EStatus::Syncing && Sequence.Result() == EPlacement::Stale);
        Sequence.Poll(Reply,4,9,22., Character);
        TestFalse(TEXT("背包跳版仍可放行重新报价"), Sequence.Pending() != 0);
        Sequence.Await(++Reply.Operation, 25., Character);
        Sequence.Poll(Reply,3,8,23., Character);
        TestTrue(TEXT("过期蓝图只追平库存不可解锁"), Sequence.Pending() == 9);
        Sequence.Poll(Reply,4,8,24., Character);
        TestFalse(TEXT("过期后双版本追平才允许重试"), Sequence.Pending() != 0);

        Sequence.Await(++Reply.Operation, 28., Character);
        Reply.bReplay = true;
        Reply.Action = EGHBuildAction::Place;
        Reply.InventoryRevision = 0;
        Sequence.Poll(Reply,INDEX_NONE,INDEX_NONE,26., Character);
        TestTrue(TEXT("未知号查询仍需等待有效现场"), Sequence.Pending() == 10);
        Sequence.Poll(Reply,4,INDEX_NONE,27., Character);
        TestFalse(TEXT("无库存版本的查询回执不会永远等待背包"), Sequence.Pending() != 0);

        Sequence.Await(++Reply.Operation, 31., Character);
        Reply.bReplay = false;
        Reply.Result = EPlacement::Ready;
        Reply.InventoryRevision = 8;
        Sequence.Poll(Reply,4,7,29., Character);
        TestTrue(TEXT("成功放置仍等材料复制"), Sequence.Pending() == 11);
        Sequence.Poll(Reply,4,8,30., Character);
        TestFalse(TEXT("普通放置双版本追平立即放行"), Sequence.Pending() != 0);

        Sequence.Await(++Reply.Operation, 34., Character);
        Reply.InventoryRevision = 0;
        Sequence.Poll(Reply, 4, INDEX_NONE, 33., Character);
        TestTrue(TEXT("零库存版本不占用提交锁，保留结果供面板稍后显示"),
            !Sequence.Pending() && Sequence.Status(12, Character) == EStatus::Finished && Sequence.Result() == EPlacement::Ready);
        Sequence.Await(13, 36., Character);
        TestTrue(TEXT("等待超时只查询原号并限制查询频率"),
            Sequence.Poll(Reply, 4, 9, 36., Character) && Sequence.Status(13, Character) == EStatus::Querying &&
            !Sequence.Poll(Reply, 4, 9, 37., Character) && Sequence.Pending() == 13);
        Reply.Operation = 13;
        TestTrue(TEXT("换角时同号回执不能当作原角色的成功"),
            !Sequence.Poll(Reply, 4, 9, 38., Other) && !Sequence.Pending() && Sequence.Status(13, Other) == EStatus::Replaced);
        Sequence.Await(13, 41., Other);
        Sequence.Discard(13, Character);
        TestTrue(TEXT("旧角色退出不能解除同号新请求"), Sequence.Pending() == 13);
        Reply.Result = EPlacement::Invalid;
        Sequence.Poll(Reply, INDEX_NONE, INDEX_NONE, 39., Other);
        TestTrue(TEXT("无需追平版本的拒绝可立即显示"),
            !Sequence.Pending() && Sequence.Status(13, Other) == EStatus::Finished && Sequence.Result() == EPlacement::Invalid);
        First.Pattern = EGHBuildPattern::Span;
        First.SeamsCm = {100.};
        Next = First;
        Next.SeamsCm[0] = 120.;
        TestFalse(TEXT("接缝变化必须重审"), FPlacementSequence::SamePlacement(First,Next));
        Next = First;
        Next.SegmentMaterials = {1,2};
        TestFalse(TEXT("分段换料必须重审"), FPlacementSequence::SamePlacement(First,Next));
    }
    return FGHStockUITestRun::Start(*this,TEXT("ContinuousPlacement"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFieldPackTest, "GalaxyHaven.Network.FieldPack",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHFieldPackTest::RunTest(const FString&)
{
    return FGHStockUITestRun::Start(*this,TEXT("FieldPack"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPackActionsTest, "GalaxyHaven.Network.PackActions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPackActionsTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    const auto* Definition = FindItem(TEXT("Rifle"));
    if (!TestNotNull(TEXT("背包测试需要步枪"), Definition)) return false;
    const auto RifleEntry = Definition->Entry;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        FVector2D Title = FVector2D::ZeroVector;
        FVector2D EmptyCell = FVector2D::ZeroVector;
        FVector2D SwordAt = FVector2D::ZeroVector;
        int32 OriginalVersion = 0;
        int32 OriginalRevision = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run,RifleEntry]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Start > 28)
        {
            AddError(FString::Printf(TEXT("背包交互超时，步骤 %d"),Run->Step));
            return true;
        }
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = PlanetView();
        if (!View || !Pawn || !Bag || !Bag->GetSnapshot().Revision ||
            !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Layout = Stock.Layout;
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        const auto Center = [&](FName Name) -> FVector2D
        {
            const auto Widget = FindWidget(View.ToSharedRef(),Name);
            if (!Widget) return FVector2D::ZeroVector;
            const auto& Geo = Widget->GetCachedGeometry();
            return Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
        };
        const auto Gesture = [&](FName Name, FVector2D B, bool Shift = false, bool Ctrl = false, bool Right = false)
        {
            const auto A = Center(Name);
            if (!Window || A.IsZero()) return false;
            if (B.IsZero()) B = A;
            auto From = Slate.LocateWindowUnderMouse(A,{Window.ToSharedRef()});
            auto To = Slate.LocateWindowUnderMouse(B,{Window.ToSharedRef()});
            const auto Button = Right ? EKeys::RightMouseButton : EKeys::LeftMouseButton;
            const FModifierKeysState Mods(Shift,false,Ctrl,false,false,false,false,false,false);
            // 与按键和页签点击使用同一鼠标指针，切回背包时才能释放准星捕获。
            const uint32 Cursor = FSlateApplication::CursorPointerIndex;
            Slate.RoutePointerDownEvent(From,FPointerEvent(Cursor,A,A,{Button},Button,0,Mods));
            if (A != B) Slate.RoutePointerMoveEvent(To,FPointerEvent(Cursor,B,A,{Button},EKeys::Invalid,0,Mods),false);
            Slate.RoutePointerUpEvent(To,FPointerEvent(Cursor,B,B,{},Button,0,Mods));
            return true;
        };
        const auto DoubleClickItem = [&](FName Name)
        {
            // 第一次按下并松开完成选中，Slate 用双击事件代替第二次按下。
            if (!Gesture(Name,FVector2D::ZeroVector)) return false;
            const auto P = Center(Name);
            auto Path = Slate.LocateWindowUnderMouse(P,{Window.ToSharedRef()});
            const auto Left = EKeys::LeftMouseButton;
            const uint32 Cursor = FSlateApplication::CursorPointerIndex;
            const auto Reply = Slate.RoutePointerDoubleClickEvent(Path,
                FPointerEvent(Cursor,P,P,{Left},Left,0,FModifierKeysState()));
            Slate.RoutePointerUpEvent(Path,FPointerEvent(Cursor,P,P,{},Left,0,FModifierKeysState()));
            return Reply.IsEventHandled();
        };
        const auto Key = [](FKey K){SendWalkKey(K,true); SendWalkKey(K,false);};
        const FName Rifle(*FString::Printf(TEXT("PackEntry%d"),int32(RifleEntry)));
        switch (Run->Step)
        {
        case 0:
            if (View->IsMouseLook()) Key(EKeys::Escape);
            Key(EKeys::Tab);
            GH::PoseTests::CaptureFrame(TEXT("WeaponBag"),true);
            break;
        case 1:
            Run->Title = Center("BagTitle");
            if (Run->Title.IsZero()) return false;
            TestTrue(TEXT("将标题拖向快捷栏"), Gesture("BagTitle",FVector2D(Run->Title.X-115,Center("Hotbar8").Y)));
            break;
        case 2:
        {
            const auto Pack = FindWidget(View.ToSharedRef(),"BagWindow");
            const auto Bar = FindWidget(View.ToSharedRef(),"Hotbar8");
            if (!TestTrue(TEXT("拖到下边界仍完整显示快捷栏"), Pack && Bar &&
                FMath::IsNearlyEqual(Center("BagTitle").X,Run->Title.X-115,3.) &&
                Pack->GetCachedGeometry().LocalToAbsolute(Pack->GetCachedGeometry().GetLocalSize()).Y <
                Bar->GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector).Y)) return true;
            TestTrue(TEXT("Shift 拖到空格"),Gesture("PackResource0",Center("BagCell29"),true));
            break;
        }
        case 3:
            if (Layout.Slots[29].Count != 2) return false;
            TestTrue(TEXT("拆分不改变材料总量"),Layout.Slots[0].Count == 3 && Stock.Quantity(0)==5 && Stock.Revision==1);
            TestTrue(TEXT("同类拖回合并"),Gesture("BagCell29",Center("PackResource0")));
            break;
        case 4:
            if (Layout.Slots[29].Count) return false;
            TestTrue(TEXT("同类堆恢复"),Layout.Slots[0].Count==5 && Stock.Revision==1);
            TestTrue(TEXT("右键打开头盔菜单"),Gesture("WearSlot0",FVector2D::ZeroVector,false,false,true));
            break;
        case 5:
            if (!TestTrue(TEXT("已穿戴装备只能卸下"),Layout.Worn()==255 && Center("BagDrop").IsZero() &&
                Center("BagDiscard").IsZero() && ClickButton("BagUse"))) return true;
            break;
        case 6:
            if (Pawn->Hands().Worn() != 254 || Layout.Worn() != 254) return false;
            TestTrue(TEXT("拖回对应装备位"),Gesture("Helmet",Center("WearSlot0")));
            break;
        case 7:
            if (Pawn->Hands().Worn() != 255 || Layout.Worn() != 255) return false;
            TestTrue(TEXT("右键打开木材菜单"),Gesture("PackResource0",FVector2D::ZeroVector,false,false,true));
            break;
        case 8:
            if (!TestTrue(TEXT("木材可拆分，默认丢下一份"),!Center("BagSplit").IsZero() && ClickButton("BagDrop"))) return true;
            break;
        case 9:
        {
            const auto* Parcel = Bag->PickupOption().Selected<AGHGroundItem>();
            if (Stock.Quantity(0) != 4 || !Parcel) return false;
            TestTrue(TEXT("包裹只带有一份木材"), Parcel->Contents.Count == 1);
            Key(EKeys::Tab);
            Key(EKeys::F);
            break;
        }
        case 10:
            if (Stock.Quantity(0)!=5) return false;
            Key(EKeys::Tab);
            break;
        case 11:
            TestTrue(TEXT("再次打开材料菜单"),Gesture("PackResource0",FVector2D::ZeroVector,false,false,true));
            break;
        case 12:
            if (!TestTrue(TEXT("请求废弃一份"),ClickButton("BagDiscard"))) return true;
            break;
        case 13:
            TestTrue(TEXT("取消废弃"),ClickButton("CancelDiscard"));
            TestTrue(TEXT("没有扣除"),Stock.Quantity(0)==5);
            break;
        case 14:
            TestTrue(TEXT("取消确认后重新打开菜单"),Gesture("PackResource0",FVector2D::ZeroVector,false,false,true));
            break;
        case 15:
            if (!TestTrue(TEXT("再次请求废弃"),ClickButton("BagDiscard"))) return true;
            break;
        case 16:
            if (!TestTrue(TEXT("确认废弃"),ClickButton("ConfirmDiscard"))) return true;
            break;
        case 17:
        {
            if (Stock.Quantity(0)!=4) return false;
            const auto Before = Pawn->HeldItem();
            if (!TestTrue(TEXT("单击长弓只选中，手持物品不变"),Gesture("PackBow",FVector2D::ZeroVector) &&
                Pawn->HeldItem()==Before && !Center("BagHand").IsZero())) return true;
            TestTrue(TEXT("右键打开长弓菜单"),Gesture("PackBow",FVector2D::ZeroVector,false,false,true));
            break;
        }
        case 18:
            if (!TestTrue(TEXT("通过菜单装备长弓"),ClickButton("BagUse") && Pawn->HeldItem()==EGHHeldItem::Bow)) return true;
            if (!TestTrue(TEXT("菜单装备长弓后仍可操作背包"),View->Modes.BagOpen() && !View->HasMouseCapture())) return true;
            break;
        case 19:
            Run->SwordAt = Center("PackSword");
            Run->OriginalVersion = Layout.Version;
            if (!TestTrue(TEXT("切到装备页"),ClickButton("BagTab3"))) return true;
            break;
        case 20:
        {
            Run->EmptyCell = Center("BagCell29");
            if (!TestTrue(TEXT("装备页仅显示装备和武器，保留可拖放空格"),Center("PackTunnel").IsZero() &&
                Center("PackResource0").IsZero() && Center("Foundation").IsZero() && !Run->EmptyCell.IsZero() &&
                !Center("PackBow").IsZero() && !Center("PackSword").IsZero())) return true;
            if (!TestTrue(TEXT("持弓时点选剑仍然持弓"),Gesture("PackSword",FVector2D::ZeroVector) &&
                Pawn->HeldItem()==EGHHeldItem::Bow)) return true;
            if (!TestTrue(TEXT("在装备页把剑拖到指定空格"),Gesture("PackSword",Run->EmptyCell))) return true;
            break;
        }
        case 21:
            if (!TestTrue(TEXT("装备页移动仅改变本页位置"),Center("PackSword").Equals(Run->EmptyCell,1.) &&
                !Layout.Slots[29].Count && Layout.Version == Run->OriginalVersion)) return true;
            if (!TestTrue(TEXT("将剑拖到手持格换装"),!Center("BagHand").IsZero() && Gesture("PackSword",Center("BagHand")) &&
                Pawn->HeldItem()==EGHHeldItem::Sword)) return true;
            if (!TestTrue(TEXT("拖动换剑后背包保持打开并释放鼠标"),View->Modes.BagOpen() && !View->HasMouseCapture())) return true;
            break;
        case 22:
            if (!TestTrue(TEXT("切到工具页"),ClickButton("BagTab2"))) return true;
            break;
        case 23:
            if (!TestTrue(TEXT("工具页只显示工具，隐藏弓剑"),Center("PackSword").IsZero() &&
                Center("PackBow").IsZero() && !Center("PackTunnel").IsZero() && ClickButton("BagTab0"))) return true;
            break;
        case 24:
            if (!TestTrue(TEXT("全部页保留原来的剑位置"),Center("PackSword").Equals(Run->SwordAt,1.))) return true;
            TestTrue(TEXT("持剑时右键打开弓的操作菜单"),Gesture("PackBow",FVector2D::ZeroVector,false,false,true));
            break;
        case 25:
            if (!TestTrue(TEXT("选装备后换弓"),Pawn->HeldItem()==EGHHeldItem::Sword && !Center("BagBind").IsZero() &&
                Center("BagDiscard").IsZero() && ClickButton("BagUse") && Pawn->HeldItem()==EGHHeldItem::Bow)) return true;
            break;
        case 26:
            Key(EKeys::X);
            TestTrue(TEXT("收起后背包仍打开且保留弓剑"),View->Modes.BagOpen() && Pawn->HeldItem()==EGHHeldItem::Empty &&
                Layout.Has(EEntry::Sword) && Layout.Has(EEntry::Bow));
            break;
        case 27:
            TestTrue(TEXT("右键打开钻机菜单"),Gesture("PackTunnel",FVector2D::ZeroVector,false,false,true));
            break;
        case 28:
            Key(EKeys::Escape);
            break;
        case 29:
            if (!TestTrue(TEXT("Esc 只关闭菜单"),Center("BagUse").IsZero() &&
                Gesture("PackTunnel",FVector2D::ZeroVector,false,false,true))) return true;
            break;
        case 30:
            if (!TestTrue(TEXT("从菜单装备钻机"),ClickButton("BagUse"))) return true;
            if (!TestTrue(TEXT("持钻机时背包保持打开"),View->Modes.BagOpen() && Pawn->HeldItem()==EGHHeldItem::Drill)) return true;
            break;
        case 31:
            // 菜单收起后等待 Slate 更新命中网格，再点装备页。
            if (!TestTrue(TEXT("重新选择装备分类"),ClickButton("BagTab3"))) return true;
            break;
        case 32:
        case 33:
            Key(EKeys::Tab);
            break;
        case 34:
            if (!TestTrue(TEXT("重新开包恢复装备页的空位与剑的位置"),Center("PackTunnel").IsZero() &&
                Center("PackSword").Equals(Run->EmptyCell,1.))) return true;
            if (!TestTrue(TEXT("双击长弓替换钻机，保留背包和光标"),DoubleClickItem("PackBow") &&
                Pawn->HeldItem()==EGHHeldItem::Bow && Layout.Has(EEntry::Tunnel) &&
                View->Modes.BagOpen() && !View->HasMouseCapture())) return true;
            Key(EKeys::K);
            if (!TestTrue(TEXT("快捷键切剑不关包"),View->Modes.BagOpen() && Pawn->HeldItem()==EGHHeldItem::Sword)) return true;
            Key(EKeys::Tab);
            TestFalse(TEXT("手动关闭背包"),View->Modes.BagOpen());
            // 关闭面板后，连续提交两种过期请求。后发的可靠回执到达时，前一条仍应可读。
            Run->OriginalVersion = Layout.Version;
            Run->OriginalRevision = Stock.Revision;
            Bag->ServerDropStock(FGHActorIntent::From(Bag->GetOwner()), 1,EGHShape::Rod1,1,Stock.Revision-1);
            Bag->ServerDrop(FGHActorIntent::From(Bag->GetOwner()), 0,1,Layout.Version-1,false);
            break;
        case 35:
            if (!Bag->ConsumeDropFailure(EGHDropSource::Bag)) return false;
            TestTrue(TEXT("背包与建材仓各自收到拒绝"),Bag->ConsumeDropFailure(EGHDropSource::Stock));
            TestFalse(TEXT("已读的失败回执不会重复消费"),Bag->ConsumeDropFailure(EGHDropSource::Bag) ||
                Bag->ConsumeDropFailure(EGHDropSource::Stock));
            TestTrue(TEXT("过期丢下请求不改变库存"),Layout.Version == Run->OriginalVersion && Stock.Revision == Run->OriginalRevision);
            Key(EKeys::Tab);
            break;
        case 36:
            if (!TestTrue(TEXT("步枪拖到手持格，漏派松键前仍捕获鼠标"),
                SimulateMissedRelease(Rifle,Center("BagHand")) && View->HasMouseCapture() &&
                View->EntryDrag().Moved() && View->EntryDrag().Item == RifleEntry)) return true;
            break;
        case 37:
        {
            if (!TestTrue(TEXT("漏派松键后自动取消，不误换枪或改变库存"),View->Modes.BagOpen() &&
                !View->EntryDrag().Active() && !View->HasMouseCapture() && Pawn->HeldItem()==EGHHeldItem::Sword &&
                Layout.Version == Run->OriginalVersion && Stock.Revision == Run->OriginalRevision)) return true;
            if (!TestTrue(TEXT("恢复后可双击装备步枪再收起"),DoubleClickItem(Rifle) &&
                Pawn->Hands().HeldEntry()==uint8(RifleEntry) && DoubleClickItem(Rifle) &&
                Pawn->HeldItem()==EGHHeldItem::Empty)) return true;
            // 经过完整输入分派更新按键表，验证跨帧按住不会误取消。
            const auto P = Center(Rifle);
            const auto Left = EKeys::LeftMouseButton;
            Slate.ProcessMouseButtonDownEvent(nullptr,FPointerEvent(FSlateApplication::CursorPointerIndex,
                P,P,{Left},Left,0,FModifierKeysState()));
            break;
        }
        case 38:
        {
            const bool Held = View->HasMouseCapture() && View->EntryDrag().Pressed() && View->EntryDrag().Item == RifleEntry;
            const auto P = Center("BagHand");
            Slate.ProcessMouseButtonUpEvent(FPointerEvent(FSlateApplication::CursorPointerIndex,
                P,P,{},EKeys::LeftMouseButton,0,FModifierKeysState()));
            if (!TestTrue(TEXT("跨帧正常松键装备步枪并释放捕获"),Held && !View->HasMouseCapture() &&
                !View->EntryDrag().Active() && Pawn->Hands().HeldEntry()==uint8(RifleEntry))) return true;
            if (!TestTrue(TEXT("能继续切到材料页"),ClickButton("BagTab1"))) return true;
            break;
        }
        case 39:
            if (!TestTrue(TEXT("Shift 单击拆分木材"),Gesture("PackResource0",FVector2D::ZeroVector,true))) return true;
            break;
        case 40:
            TestTrue(TEXT("正常拆堆松手后仍可搬运"),View->EntryDrag().Carrying() && !View->HasMouseCapture());
            Key(EKeys::Escape);
            TestTrue(TEXT("取消搬运后库存不变"),!View->EntryDrag().Active() && View->Modes.BagOpen() &&
                Layout.Version == Run->OriginalVersion && Stock.Revision == Run->OriginalRevision);
            return true;
        }
        Run->Next = Now+.24;
        ++Run->Step;
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBrushTargetTest, "GalaxyHaven.Network.BrushTarget",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBrushTargetTest::RunTest(const FString&)
{
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        FVector2D Point{.66,.40};
        FVector P, Eye, Aim, Locked;
        double NearReach = 0.;
        TArray<FIntVector> Cut;
        int32 Frames = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        using namespace GH::Planet;
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Begin > 30)
        {
            AddError(FString::Printf(TEXT("装备与落点测试超时，步骤 %d"), Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = PlanetView();
        if (Now < Run->Next || !State || !Pawn || !View || !Bag || !Bag->GetSnapshot().Revision ||
            !Pawn->GetCharacterMovement()->IsMovingOnGround() || !View->HasKeyboardFocus()) return false;
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        FVector2D Size;
        GEngine->GameViewport->GetViewportSize(Size);
        const auto Hover = [&](FVector2D Point)
        {
            if (!PointAtHome(Point,false)) return false;
            View->Tick(View->GetCachedGeometry(),Now,0.f);
            return View->BrushInput.Ready() && View->BrushInput.Target();
        };
        const auto HasModel = [&]()
        {
            const auto* Tool = Pawn->FindComponentByTag<UDynamicMeshComponent>(TEXT("HandTool"));
            return Tool && Tool->IsVisible() && !Tool->IsCollisionEnabled() && Tool->GetMesh()->TriangleCount() > 0;
        };
        const auto Wheel = [&](float Delta, bool bShift)
        {
            const FModifierKeysState Mods(bShift,false,false,false,false,false,false,false,false);
            const FVector2D At = View->AimPoint();
            View->OnMouseWheel(View->GetCachedGeometry(), FPointerEvent(0,At,At,{},EKeys::MouseWheelAxis,Delta,Mods));
        };
        // UE 反投影会截断小数像素。远处斜坡上一个像素可跨数厘米，两次远景取点都选最近像素。
        const auto NearestPixel = [](FVector2D P)
        {
            return FVector2D(FMath::RoundToDouble(P.X),FMath::RoundToDouble(P.Y));
        };
        const auto Radius = [&]() { return View->GroundMaterial->K2_GetScalarParameterValue("BrushRadius"); };
        if (Run->Step == 0)
        {
            if (View->IsMouseLook()) Key(EKeys::Escape);
            if (!TestTrue(TEXT("出生空手，无悬浮地形栏"),Pawn->HeldItem() == EGHHeldItem::Empty &&
                !FindWidget(View.ToSharedRef(),"Dig") && !View->BrushInput.Target())) return true;
        }
        else if (Run->Step == 1)
        {
            FHitResult Hit;
            bool bFound = false;
            for (double Y : {.34,.37,.40,.44,.48,.52,.56})
            {
                Run->Point.Y = Y;
                if (PC->DeprojectScreenPositionToWorld(Size.X*Run->Point.X,Size.Y*Y,Run->Eye,Run->Aim) &&
                    Pawn->TerrainTool().TraceBrush(ETool::Dig,Run->Eye,Run->Aim,Hit) == GH::Interaction::ESiteResult::Ready &&
                    FVector::Dist(Pawn->GetActorLocation(),Hit.ImpactPoint) > 380.) { bFound = true; break; }
            }
            if (!TestTrue(TEXT("可见斜坡空手点击"),bFound && PointAtHome(Run->Point,true))) return true;
            Run->P = Hit.ImpactPoint;
        }
        else if (Run->Step == 2)
        {
            if (!TestTrue(TEXT("空手无施工请求"), !State->Planet().Revision() && Pawn->GetToolFeedback().IsEmpty())) return true;
            FGHTerrainRequest Request(*State, FTerrainBrush(ETool::Dig, 3), Run->Eye, Run->Aim, Run->P);
            Request.InventoryRevision = Bag->GetSnapshot().Revision;
            Pawn->TerrainTool().SubmitTerrain(Request);
        }
        else if (Run->Step == 3)
        {
            if (!Pawn->WasToolRejected()) return false;
            if (!TestTrue(TEXT("专服拒绝空手冒用钻机，地形未变"), !State->Planet().Revision())) return true;
            Key(EKeys::Tab);
        }
        else if (Run->Step == 4)
        {
            if (!EquipAndClosePack("PackTunnel")) return false;
            if (!TestTrue(TEXT("从背包拿钻机"),HasModel() &&
                Pawn->GetToolFeedback().IsEmpty())) return true;
        }
        else if (Run->Step == 5)
        {
            if (!TestTrue(TEXT("钻机默认半径 1.5 米"),Hover(Run->Point) && Radius() == 150)) return true;
            const double Zoom = View->Camera.TargetDistance;
            for (int I=0; I<5; ++I) Wheel(1,true);
            if (!TestTrue(TEXT("Shift 滚轮上限 3 米，镜头不动"),Radius() == 300 && Zoom == View->Camera.TargetDistance)) return true;
            for (int I=0; I<5; ++I) Wheel(-1,true);
            if (!TestTrue(TEXT("Shift 滚轮下限 1 米"),Radius() == 100)) return true;
            Wheel(1,true);
            FGHTerrainRequest Request(*State, FTerrainBrush(ETool::Dig, 255), Run->Eye, Run->Aim, Run->P);
            Request.InventoryRevision = Bag->GetSnapshot().Revision;
            Pawn->TerrainTool().SubmitTerrain(Request);
            View->Camera.Elevation = -35;
            if (!TestTrue(TEXT("使用钻机时恢复环视"),ClickButton("ResumeLook") && View->IsMouseLook())) return true;
        }
        else if (Run->Step == 6)
        {
            if (!Pawn->WasToolRejected()) return false;
            if (!TestTrue(TEXT("专服拒绝越界半径，未修改地形"),!State->Planet().Revision())) return true;
            if (!TestTrue(TEXT("锁定时中心准星有高亮"),View->IsMouseLook() && View->BrushInput.Ready() && View->BrushInput.Target() &&
                View->BrushInput.Target()->Pointer.Equals(View->AimPoint(),.5) && Radius() == 150)) return true;
            const double Reach = (View->BrushInput.Target()->ImpactPoint - Pawn->GetActorLocation()).Dot(View->Camera.Forward());
            if (Run->NearReach == 0.)
            {
                // 对同一片坡地、相同俯角做对照，比较原肩高射线与施工镜头的实际命中。
                const FVector Up = -Pawn->GetCharacterMovement()->GetGravityDirection();
                const FVector Aim = View->BrushInput.Target()->Aim;
                if (!FMath::IsNearlyEqual(-Aim.Dot(Up),FMath::Sin(FMath::DegreesToRadians(35.)),.005)) return false;
                const FVector Shoulder = Pawn->GetActorLocation() + Up*25. + Up.Cross(View->Camera.Forward())*50.;
                FHitResult Plain;
                if (!TestTrue(TEXT("原肩高视线命中地面"),
                    Pawn->TerrainTool().TraceBrush(ETool::Dig,Shoulder-Aim*View->Camera.DefaultDistance,Aim,Plain) == GH::Interaction::ESiteResult::Ready)) return true;
                const double Base = (Plain.ImpactPoint-Pawn->GetActorLocation()).Dot(View->Camera.Forward());
                UE_LOG(LogTemp,Display,TEXT("WorkAim pitch=35 original=%.1fcm current=%.1fcm arm=%.2f"),
                    Base,Reach,View->Camera.ArmFraction);
                if (!TestTrue(TEXT("同一俯角下，施工准星比原肩高落点更靠前"),Reach > Base + 70.)) return true;
                Run->NearReach = Reach;
                View->RotateView(FVector2D(0,-24));
                Run->Next = Now + .25;
                return false;
            }
            if (!Pawn->GetToolFeedback().IsEmpty()) return false;
            if (!Run->Frames++)
            {
                UE_LOG(LogTemp,Display,TEXT("WorkAim pitch=%.1f forward=%.1fcm moved=%.1fcm"),
                    -View->Camera.Elevation,Reach,Reach-Run->NearReach);
                if (!TestTrue(TEXT("向前轻推鼠标后落点前移，仍在中心射线上"),
                    Reach > Run->NearReach + 30. && View->Camera.Elevation < -20.)) return true;
                CaptureHome(TEXT("BrushLocked"));
                return false;
            }
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            Run->Frames = 0;
            Run->Locked = View->BrushInput.Target()->ImpactPoint;
            Key(EKeys::Escape);
        }
        else if (Run->Step == 7)
        {
            const auto& Geo = View->GetCachedGeometry();
            const FVector2D Old = Geo.LocalToAbsolute(Geo.GetLocalSize()*.2f);
            View->OnMouseMove(Geo,FPointerEvent(0,Old,Old,{},EKeys::Invalid,0,FModifierKeysState()));
            View->Tick(Geo,Now,0.f);
            if (!TestTrue(TEXT("解锁后静止悬停不覆盖准星"),!View->IsMouseLook() &&
                View->AimPoint().Equals(Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f),1.))) return true;
            if (!TestTrue(TEXT("Esc 归还光标并恢复普通机位，钻机预览随新射线更新"),
                !View->HasMouseCapture() && View->GetCursor() == EMouseCursor::Default && View->BrushInput.Ready() &&
                View->BrushInput.Target() && !Run->Locked.Equals(View->BrushInput.Target()->ImpactPoint,1.) && Radius() == 150)) return true;
            Wheel(-6,false);
            if (!TestTrue(TEXT("普通滚轮拉远镜头，不改半径"),View->Camera.TargetDistance > 900 && Radius() == 150)) return true;
            Run->Next = Now + .65;
            ++Run->Step;
            return false;
        }
        else if (Run->Step == 8)
        {
            FVector2D Screen;
            if (View->Camera.CurrentDistance <= 900 || !PC->ProjectWorldLocationToScreen(Run->Locked,Screen))
            {
                AddError(TEXT("远景未拉远或无法投影原落点"));
                return true;
            }
            if (!TestTrue(TEXT("远镜头仍能指定同一地面，半径不变"),Hover(NearestPixel(Screen)/Size) &&
                View->BrushInput.Target()->ImpactPoint.Equals(Run->Locked,2.) && Radius() == 150)) return true;
            bool bDistant = false;
            for (double Y : {.08,.14,.20,.26,.32,.38,.44,.50,.56,.62,.68,.74,.80,.86,.92})
            {
                Hover({.1,Y});
                if (!View->BrushInput.Target() || !View->BrushInput.Target()->bTerrain ||
                    FVector::Dist(View->BrushInput.Target()->ImpactPoint,Pawn->GetActorLocation()) <= FTerrainBrush::ReachCm) continue;
                bDistant = !View->BrushInput.Ready() && Radius() == 150 &&
                    View->GroundMaterial->K2_GetVectorParameterValue("BrushTint").Equals(GH::UIStyle::Alert);
                break;
            }
            if (!TestTrue(TEXT("超过施工距离只显示红色地表预览"),bDistant)) return true;
            Key(EKeys::Home);
            View->Camera.CurrentDistance = View->Camera.TargetDistance;
        }
        else if (Run->Step == 9)
        {
            if (!TestTrue(TEXT("恢复近景后自由鼠标可以重新选点"),Hover(Run->Point) && Radius() == 150)) return true;
            if (!Pawn->GetToolFeedback().IsEmpty()) return false;
            const auto& Geo = View->GetCachedGeometry();
            const FVector2D Point = View->AimPoint();
            const auto Right = EKeys::RightMouseButton;
            View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
            if (!TestTrue(TEXT("自由光标按住右键临时转镜"),View->Camera.Controls.IsOrbiting() && !View->IsMouseLook())) return true;
            View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            if (!TestTrue(TEXT("松开右键后保留光标和高亮"),!View->Camera.Controls.IsOrbiting() && !View->IsMouseLook() &&
                View->AimPoint().Equals(Point,.5) && Radius() == 150)) return true;
        }
        else if (Run->Step == 10 || Run->Step == 11)
        {
            FVector2D Pixel;
            FVector Expected = Run->P;
            if (Run->Step == 11)
            {
                // 离屏截图可能占用一整帧，等实际视点和反投影都切到远景再比较。
                if (FScreenshotRequest::IsScreenshotRequested() ||
                    FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(),Pawn->GetActorLocation()) < 1000. ||
                    !PC->ProjectWorldLocationToScreen(Run->P,Pixel)) return false;
                Pixel = NearestPixel(Pixel);
                FVector Eye, Aim;
                FHitResult Hit;
                if (!TestTrue(TEXT("远景鼠标像素独立射线命中地面"),
                    PC->DeprojectScreenPositionToWorld(Pixel.X,Pixel.Y,Eye,Aim) &&
                    World->LineTraceSingleByChannel(Hit,Eye,Eye+Aim*3000.,ECC_Visibility,
                        FCollisionQueryParams(SCENE_QUERY_STAT(WorkAimPixel),true,Pawn)) &&
                    Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))) return true;
                Expected = Hit.ImpactPoint;
            }
            const FVector2D Point = Run->Step == 11 ? Pixel / Size : Run->Point;
            if (!Hover(Point) || !Expected.Equals(View->BrushInput.Target()->ImpactPoint,1.))
            {
                AddError(FString::Printf(TEXT("地表预览偏移，步骤 %d，指针 %s，落点误差 %.2f cm，提示 %s"),
                    Run->Step,*Point.ToString(),View->BrushInput.Target() ? FVector::Dist(Expected,View->BrushInput.Target()->ImpactPoint) : -1.,
                    *View->BrushHint.ToString()));
                return true;
            }
            if (++Run->Frames < 5 || FScreenshotRequest::IsScreenshotRequested()) return false;
            if (Run->Step == 10)
            {
                CaptureHome(TEXT("BrushSlope"));
                Run->Frames = 0;
                View->Camera.TargetDistance = View->Camera.CurrentDistance = 1100.;
            }
            else
            {
                Run->P = Expected;
                Run->Cut = State->Planet().Terrain()->PlanBrush(View->BrushInput.Target()->Brush,State->Planet().Frame().ToLocal(Run->P),View->BrushInput.Target()->Aim,0).Cut;
                const FVector2D Jitter = Point + FVector2D(3./Size.X,0);
                if (!TestTrue(TEXT("远景松开抖动三像素仍按原预览投递"),PointAtHome(Point,true,&Jitter) &&
                    View->BrushInput.LastClick.Equals(Run->P,1.))) return true;
            }
        }
        else if (Run->Step == 12)
        {
            if (State->Planet().Revision() < 1) return false;
            View->Camera.CurrentDistance = View->Camera.TargetDistance = View->Camera.DefaultDistance;
            int32 Misses = 0;
            for (const auto& P : Run->Cut)
                if (State->Planet().Terrain()->Density(P) < -.02) ++Misses;
            UE_LOG(LogTemp, Display, TEXT("BrushTarget cut=%d misses=%d"),Run->Cut.Num(),Misses);
            if (!TestTrue(TEXT("原命中点对应挖除采样均已变为空气"), !Run->Cut.IsEmpty() && !Misses)) return true;
            Run->Frames = 0;
        }
        else if (Run->Step == 13)
        {
            const FVector2D Rim(Run->Point.X + .10,Run->Point.Y + .08);
            if (!TestTrue(TEXT("坑沿重新瞄准，使用重建后的地形"),Hover(Rim) &&
                !View->BrushInput.Target()->ImpactPoint.Equals(Run->P,10.))) return true;
            if (++Run->Frames < 5) return false;
            CaptureHome(TEXT("BrushRim"));
        }
        else if (Run->Step == 14)
        {
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            Key(EKeys::Tab);
            if (!TestTrue(TEXT("背包打开清除地表高亮"),View->GroundMaterial->K2_GetScalarParameterValue("BrushRadius") == 0)) return true;
        }
        else if (Run->Step == 15)
        {
            if (!EquipAndClosePack("PackGun")) return false;
            if (!TestTrue(TEXT("装备试射枪"),View->UsingBlockGun() && HasModel())) return true;
        }
        else if (Run->Step == 16)
        {
            if (!TestTrue(TEXT("试射枪对普通地表没有挖掘效果"),PointAtHome(Run->Point,true) && !View->BrushInput.Target())) return true;
            Key(EKeys::X);
        }
        else
        {
            TestTrue(TEXT("X 收起装备，只有装备钻机时挖过一次"),
                Pawn->HeldItem() == EGHHeldItem::Empty && !HasModel() && State->Planet().Revision() == 1);
            return true;
        }
        ++Run->Step;
        Run->Next = Now + .12;
        return false;
    }));
    return true;
}

// 在新服双端执行，驱动端丢下一份木材再捡回，随后进入地基预览并放置。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkPoseTest, "GalaxyHaven.Network.WorkPose",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWorkPoseTest::RunTest(const FString&)
{
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0;
        int32 Step = 0, Wood = 0;
        bool bPickup = false, bCarry = false, bPlace = false;
        GH::PoseTests::FReadyPair Pair;
    };
    auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        using namespace GH::Building;
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Start > 45)
        {
            AddError(FString::Printf(TEXT("施工动作超时 step=%d pickup=%d carry=%d place=%d"),
                Run->Step,Run->bPickup,Run->bCarry,Run->bPlace));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto View = PlanetView();
        if (!Local || !Local->GetPlayerState() || !Bag || !Bag->GetSnapshot().Revision ||
            !View || !State || !State->Planet().Structures().IsReady() || World->GetNetMode() != NM_Client ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Remote = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Remote = P;
        if (!Run->Step && (!Remote || !Remote->GetPlayerState())) return false;
        const bool bDriver = Run->Step || Local->GetPlayerState()->GetPlayerId() < Remote->GetPlayerState()->GetPlayerId();
        auto* Pawn = bDriver ? Local : Remote;
        auto* Mesh = Pawn->GetMesh();
        // 测试不会转动观察端镜头。离屏的角色也要刷新骨骼才能测量手部位置。
        Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        const auto& Hands = Pawn->Hands();
        const auto Hand = Mesh->GetSocketTransform(TEXT("hand_r"),RTS_Component).GetLocation();
        float Age;
        const auto Gesture = Hands.GetGesture(Age);
        if (!Remote || !Run->Pair.Ready(*Local,*Remote,bDriver)) return false;
        if (!Run->bPickup && Gesture == EGHWorkGesture::Pickup && Age < .8f && Hand.Z < 45)
        {
            Run->bPickup = true;
            GH::PoseTests::CaptureFrame(TEXT("Pickup"));
        }
        if (!Run->bCarry && Hands.IsCarrying() && Hand.Z > 114 && Hand.Y > 8)
        {
            Run->bCarry = true;
            GH::PoseTests::CaptureFrame(TEXT("Carry"));
        }
        if (!Run->bPlace && Gesture == EGHWorkGesture::Place && Age < .6f && Hand.Y > 37)
        {
            Run->bPlace = true;
            GH::PoseTests::CaptureFrame(TEXT("Place"));
        }
        if (Run->bPickup && Run->bCarry && Run->bPlace && !Hands.IsCarrying() &&
            State->Planet().Structures().Pieces().Num() == 1 && (!bDriver || (Run->Step == 6 && Now >= Run->Next)))
        {
            Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPose;
            UE_LOG(LogTemp,Display,TEXT("WorkPose %s OK"),bDriver ? TEXT("local") : TEXT("remote"));
            return true;
        }
        if (!bDriver || Now < Run->Next) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        switch (Run->Step)
        {
        case 0:
            Run->Wood = Stock.Quantity(GH::Inventory::Wood);
            for (int32 I = 0; I < GH::Pack::Cells; ++I)
                if (Stock.Layout.Slots[I].Item() == GH::Pack::EEntry::Wood)
                {
                    Bag->ServerDrop(FGHActorIntent::From(Bag->GetOwner()), I,1,Stock.Layout.Version,false);
                    Run->Next = Now + 1.;
                    ++Run->Step;
                    break;
                }
            break;
        case 1:
            if (auto* Item = Bag->PickupOption().Selected<AGHGroundItem>())
            {
                TestEqual(TEXT("新掉落的包裹只有一套外观"),TInlineComponentArray<UStaticMeshComponent*>(Item).Num(),3);
                TestEqual(TEXT("扔出一份木材"),Stock.Quantity(GH::Inventory::Wood),Run->Wood-1);
                Local->ServerPickUp(FGHActionEpoch(*Local), Item);
                ++Run->Step;
            }
            break;
        case 2:
            if (!Run->bPickup || Age < 1.f || Stock.Quantity(GH::Inventory::Wood) != Run->Wood) break;
            ++Run->Step;
            break;
        case 3:
            Key(EKeys::Three);
            Run->Next = Now + .8;
            ++Run->Step;
            break;
        case 4:
        {
            if (!Run->bCarry) break;
            FVector2D Size;
            GEngine->GameViewport->GetViewportSize(Size);
            for (double X : {.68,.32,.58,.42,.76,.24,.5})
            for (int32 I = 0; I < 26; ++I)
            {
                FGHBuildRequest Request;
                FConstructionPlan Plan;
                FGHBuildRequest Intent;
                Intent.Spec.Material = 1;
                Intent.Spec.Shape = EGHShape::Cube;
                if (PC->DeprojectScreenPositionToWorld(X*Size.X,(.32 + I*.016)*Size.Y,Intent.Eye,Intent.Aim) &&
                    Pawn->Construction().PreviewStock(Intent,Plan,Request) == EPlacement::Ready &&
                    Pawn->Construction().SubmitBuild(Request))
                {
                    ++Run->Step;
                    return false;
                }
            }
            break;
        }
        case 5:
            if (!Run->bPlace || Age < .7f) break;
            TestTrue(TEXT("服务端确认放置"),Pawn->Construction().GetBuildReply().Result == EPlacement::Ready);
            // 开包本身保留建造预览，换到钻机后两端才结束搬运动作。
            Key(EKeys::Tab);
            Key(EKeys::Seven);
            Run->Next = Now + 1.;
            ++Run->Step;
            break;
        }
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHToolPoseTest, "GalaxyHaven.Network.ToolPose",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHToolPoseTest::RunTest(const FString&)
{
    using GH::Pack::EEntry;
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0.;
        EEntry Entry = EEntry::Empty;
        int32 Frame = 0;
        bool bStarted = false;
        bool bRecord = FParse::Param(FCommandLine::Get(), TEXT("ToolFrames"));
        FVector Idle, Facing;
        double MaxMotion = 0;
        bool bTurning = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        if (FPlatformTime::Seconds()-Run->Begin > 45.)
        {
            AddError(TEXT("装备动画超时"));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* Camera = PC ? Cast<ACameraActor>(PC->GetViewTarget()) : nullptr;
        const auto View = PlanetView();
        if (!Pawn || !Camera || !View || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            FScreenshotRequest::IsScreenshotRequested()) return false;
        const double Now = World->GetTimeSeconds();
        if (Run->Entry == EEntry::Empty)
        {
            if (View->IsMouseLook()) { SendWalkKey(EKeys::Escape,true); SendWalkKey(EKeys::Escape,false); return false; }
            if (!ClickButton("Land")) return false;
            Run->Facing = Pawn->GetActorForwardVector();
            const FVector Up = Pawn->GetActorUpVector();
            const FVector Focus = Pawn->GetActorLocation() + Up*17 + Run->Facing*18;
            const FVector Offset = Pawn->GetActorRightVector()*322 + Run->Facing*122 + Up*24;
            Camera->SetActorLocationAndRotation(Focus+Offset,FRotationMatrix::MakeFromXZ(-Offset,Up).ToQuat());
            Run->Entry = EEntry::Fill;
            Pawn->Hands().EquipEntry(Run->Entry);
            Run->Next = Now + .35;
            return false;
        }
        auto* Mesh = Pawn->GetMesh();
        auto& Equipment = Pawn->Hands();
        const auto Point = [&](FName Bone)
        {
            return Mesh->GetSocketTransform(Bone,RTS_Component).GetLocation();
        };
        const FVector Hand = Point(TEXT("hand_r"));
        if (Run->bRecord)
            FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("ToolPose%04d"),Run->Frame++),false,false);
        if (Now < Run->Next) return false;
        if (!Run->bStarted)
        {
            if (!TestEqual(TEXT("装备指定工具"),Equipment.HeldEntry(),uint8(Run->Entry))) return true;
            Run->Idle = Hand;
            Equipment.StartUse(Pawn->GetActorLocation()+Run->Facing*435-Pawn->GetActorUpVector()*55);
            Run->bStarted = true;
            Run->MaxMotion = 0;
            return false;
        }
        float Phase;
        FVector Target;
        if (Equipment.GetUse(Phase,Target))
        {
            if (Phase > .10f && Phase < .35f)
            {
                Equipment.StartUse(Target);
                float Continued;
                if (!TestTrue(TEXT("快速连点不会重置起手"), Equipment.GetUse(Continued,Target) && Continued >= Phase))
                    return true;
            }
            Run->MaxMotion = FMath::Max(Run->MaxMotion,FVector::Dist(Run->Idle,Hand));
            const auto ArmLength = [&](FName A, FName B, FName C)
            {
                return FMath::IsNearlyEqual(FVector::Dist(Point(A),Point(B)),27.1,.5) &&
                    FMath::IsNearlyEqual(FVector::Dist(Point(B),Point(C)),26.1,.5);
            };
            if (!TestTrue(TEXT("动作不拉长双臂"),ArmLength("upperarm_r","lowerarm_r","hand_r") &&
                ArmLength("upperarm_l","lowerarm_l","hand_l"))) return true;
            if (Run->Entry == EEntry::Tunnel)
            {
                const auto* Bit = Pawn->FindComponentByTag<UDynamicMeshComponent>(TEXT("DrillBit"));
                if (!TestTrue(TEXT("钻头独立且无碰撞"), Bit && Bit->IsVisible() && !Bit->IsCollisionEnabled())) return true;
                Run->bTurning |= !Bit->GetRelativeRotation().IsNearlyZero(10.);
            }
            return false;
        }
        UE_LOG(LogTemp,Display,TEXT("ToolPose item=%d handTravel=%.1f frame=%d"), int32(Equipment.HeldItem()),Run->MaxMotion,Run->Frame);
        if (!TestTrue(TEXT("实际渲染手骨离开待机位置"),Run->MaxMotion > 24.)) return true;
        if (Run->Entry == EEntry::Tunnel) TestTrue(TEXT("钻进期间钻头旋转"),Run->bTurning);
        if (Run->Entry == EEntry::Gun)
        {
            Equipment.StartUse(Pawn->GetActorLocation()+Run->Facing*400);
            Pawn->Hands().EquipEntry(EEntry::Empty);
            TestFalse(TEXT("收起时立即中断"),Equipment.GetUse(Phase,Target));
            return true;
        }
        Run->bStarted = false;
        Run->Entry = Run->Entry == EEntry::Fill ? EEntry::Tunnel : EEntry::Gun;
        Pawn->Hands().EquipEntry(Run->Entry);
        Run->Next = Now + .3;
        return false;
    }));
    return true;
}
#endif
