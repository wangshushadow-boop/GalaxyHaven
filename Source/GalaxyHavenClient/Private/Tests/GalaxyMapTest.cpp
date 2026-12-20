#include "Galaxy/SGHGalaxyCanvas.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Building/GHPlacementSequence.h"
#include "Building/GHWinch.h"
#include "Galaxy/GHChartStyle.h"
#include "Misc/Crc.h"
#include "Inventory/GHInventoryComponent.h"
#include "Tests/GHSlateTest.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerState.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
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
#include "Planet/GHFallenRock.h"
#include "Planet/SGHPlanetView.h"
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
    const auto Anchor = View.Project(Chart.Planets[1].Position, Size);
    TestTrue(TEXT("中心和纵轴方向"), Anchor.Equals(FVector2f(469, 162), .01f));
    View.ZoomAt(2, Anchor, Size);
    TestTrue(TEXT("缩放保持指针下的星球位置"), View.Project(Chart.Planets[1].Position, Size).Equals(Anchor, .01f));
    const FVector2f Shift(83, -32);
    View.Pan(Shift, Size);
    TestEqual(TEXT("平移后仍能点选"), View.Hit(Chart, Anchor + Shift, Size), 1);
    TestEqual(TEXT("原位置变为空白"), View.Hit(Chart, Anchor, Size), INDEX_NONE);
    View.ZoomAt(100, Anchor, Size);
    TestEqual(TEXT("最大倍率"), View.Zoom, 6.f);
    View.ZoomAt(-100, Anchor, Size);
    TestEqual(TEXT("最小倍率"), View.Zoom, .65f);
    View.Pan(FVector2f(1e5f), Size);
    TestTrue(TEXT("平移受限"), View.Offset.Equals(FVector2f(1.f)));
    return true;
}

namespace
{
    using namespace GH::SlateTests;

    // 未绑定的构件和施工命令从背包选取。关包后等待跟随相机、投影和命中网格同步。
    struct FBagChoice
    {
        int32 Step = INDEX_NONE;
        uint64 ReadyFrame = 0;

        bool Waiting(int32 Current, FName Tag)
        {
            if (Step != Current)
            {
                Step = Current;
                ReadyFrame = 0;
                SendWalkKey(EKeys::Tab, true);
                SendWalkKey(EKeys::Tab, false);
                return true;
            }
            if (!ReadyFrame)
            {
                if (UsePackItem(Tag)) ReadyFrame = GFrameCounter + 3;
                return true;
            }
            return GFrameCounter < ReadyFrame;
        }
    };

    TSharedPtr<SGHGalaxyCanvas> FindChart(const TSharedRef<SWidget>& Widget)
    {
        return StaticCastSharedPtr<SGHGalaxyCanvas>(FindWidget(Widget, TEXT("SGHGalaxyCanvas")));
    }

    UDynamicMeshComponent* HomeSurface(APlayerController* PC)
    {
        auto* Scene = PC->GetWorld()->GetGameState<AGHGalaxyGameState>()->GetHomeScene();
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
                Screen = Geo.LocalToAbsolute(*DragEnd * FVector2D(Geo.GetLocalSize()));
                Slate.RoutePointerMoveEvent(Path, Mouse({Left}), false);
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
            if (Walker->TraceBrush(Tool, Eye, Aim, Before) != GH::Planet::EBrushResult::Ready ||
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
            const FVector Up = (P - GH::Planet::HomeCenter).GetSafeNormal();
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTraversalTest, "GalaxyHaven.Network.Traversal",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHTraversalTest::RunTest(const FString&)
{
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0;
        int32 Step = 0;
        bool bCrouch = false, bSlide = false, bRoll = false;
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
            if (View) View->ClearWalkInput();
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
        if (!bDriver)
        {
            if (!Run->bCrouch || !Run->bSlide || !Run->bRoll || Action != EGHTraversal::None) return false;
            TestTrue(TEXT("对端恢复站立"), !Pawn->bIsCrouched);
            UE_LOG(LogTemp,Display,TEXT("NetworkTraversal remote OK"));
            return true;
        }
        if (Now < Run->Next) return false;
        const auto Tap = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        const FKey Right = EKeys::RightMouseButton;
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
            // 在镜头臂中间放一块仅阻挡视线的墙，检验收近和恢复。
            auto* Wall = NewObject<UBoxComponent>(View->Camera.Get());
            Wall->SetBoxExtent(FVector(40.));
            Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
            Wall->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
            Wall->SetWorldLocation((Local->GetActorLocation()+View->Camera->GetActorLocation())*.5);
            Wall->RegisterComponent();
            View->FollowCharacter(.016);
            Wall->DestroyComponent();
            if (View->ArmFraction >= .55) return Fail(TEXT("墙面未挡住镜头"));
            for (const auto Item : {EGHHeldItem::Empty, EGHHeldItem::Drill})
            {
                Local->Equip(Item);
                if (Local->HeldItem() != Item) return Fail(TEXT("未能切换空手或钻机"));
                View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
                if (View->bAiming) return Fail(TEXT("空手或持钻机时右键误入瞄准"));
                View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            }
            Local->Equip(EGHHeldItem::BlockGun);
            if (Local->HeldItem() != EGHHeldItem::BlockGun) return Fail(TEXT("未能装备试射枪"));
            View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
        }
            break;
        case 2:
            if (!View->bAiming || !View->IsMouseLook() || View->ArmFraction < .90 || PC->PlayerCameraManager->GetFOVAngle() > 72 ||
                FVector::Dist(View->Camera->GetActorLocation(),Local->GetActorLocation()) > 280)
                return Fail(TEXT("右键未进入过肩瞄准"));
            FVector Eye, Ray;
            if (!View->LocalPointer(Point).Equals(FVector2f(Geo.GetLocalSize() * .5f), .5f) ||
                !View->AimRay(Point, Eye, Ray) || Ray.Dot(PC->PlayerCameraManager->GetCameraRotation().Vector()) < .99999)
                return Fail(TEXT("锁定准星未对准视口中心"));
            CaptureHome(TEXT("ThirdAim"));
            SendWalkKey(EKeys::A,true);
            break;
        case 3:
            SendWalkKey(EKeys::A,false);
            if (Local->GetActorForwardVector().Dot(View->Heading) < .95 || Local->GetVelocity().Size() > 325)
                return Fail(TEXT("瞄准侧移改变朝向或超速"));
            View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            Local->Equip(EGHHeldItem::Empty);
            Tap(EKeys::Tab);
            break;
        case 4:
            if (!View->bBagOpen || View->bAiming || View->IsMouseLook()) return Fail(TEXT("背包未释放鼠标"));
            Tap(EKeys::Tab);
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
            Local->Equip(EGHHeldItem::Drill);
            Local->Hands().StartUse(Run->Before+Local->GetActorForwardVector()*400);
            Tap(EKeys::LeftControl);
            Wait = .20;
            break;
        case 12:
        {
            float Phase;
            FVector Target;
            if (Local->Hands().GetUse(Phase,Target)) return Fail(TEXT("翻滚时钻进动作未停止"));
            Local->Equip(EGHHeldItem::Empty);
            CaptureHome(TEXT("ThirdRoll"));
            Wait = .32;
            break;
        }
        case 13:
            if (Action == EGHTraversal::Roll) return false;
            if (!Run->bRoll || FVector::Dist(Run->Before,Local->GetActorLocation()) < 170)
                return Fail(TEXT("翻滚位移不足"));
            Tap(EKeys::LeftControl);
            Wait = .14;
            break;
        default:
            if (Action != EGHTraversal::None) return Fail(TEXT("翻滚冷却期间再次发动"));
            UE_LOG(LogTemp,Display,TEXT("NetworkTraversal local OK roll=%.1f"),FVector::Dist(Run->Before,Local->GetActorLocation()));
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
        if (Now - Run->Begin > 28)
        {
            AddError(FString::Printf(TEXT("地形同步超时，步骤 %d，等待碰撞 %d"), Run->Step, Run->bWaiting));
            return true;
        }
        if (!Local || !State || !State->GetHomeTerrain() || !PlanetView() || (!Remote && !Run->bEarly) ||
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
            for (uint8 Item = Soil; Item < ResourceCount; ++Item)
                if (Stock.Quantity(Item) > Stock.Quantity(Run->Stored)) Run->Stored = Item;
            if (!Run->bSelected)
            {
                if (!FindWidget(PlanetView().ToSharedRef(),"BagUse"))
                {
                    if (!TestTrue(TEXT("点击新采集的材料格"), ClickButton(FName(*FString::Printf(TEXT("PackResource%d"),Run->Stored))))) return true;
                    if (!TestTrue(TEXT("未建造时没有随身箱子"),!Bag->HasChest() && !Bag->PreviewTransfer(Run->Stored,true) &&
                        Stock.Quantity(Wood,false) == 0)) return true;
                }
                if (!UsePackItem("PackChest")) return false;
                Run->bSelected = true;
                Run->Next = Now + .15;
                return false;
            }
            if (!Bag->HasChest() || !Bag->CanAccessChest())
            {
                if (Now - Run->Next < 3.) return false;
                AddError(FString::Printf(TEXT("无法开箱：建造=%d 木材=%d 反馈=%s"),Bag->HasChest(),Stock.Quantity(Wood),
                    *Bag->GetTransferFeedback().ToString()));
                return true;
            }
            if (!Run->bOpened)
            {
                if (!TestTrue(TEXT("关闭背包后从场景开箱"),ClickButton(TEXT("CloseMaterials")))) return true;
                SendWalkKey(EKeys::E,true);
                SendWalkKey(EKeys::E,false);
                Run->bOpened = true;
                Run->Next = Now + .25;
                return false;
            }
            Run->BeforeStore = Stock.Quantity(Run->Stored);
            Run->Moved = Bag->PreviewTransfer(Run->Stored, true);
            if (!TestTrue(TEXT("点击存入新采集的材料"), Run->Stored != Wood && Run->Moved > 0 &&
                ClickButton(FName(*FString::Printf(TEXT("Store%d"), Run->Stored))))) return true;
            ++Run->Step;
            return false;
        }
        if (Run->Step == 5)
        {
            if (Stock.Revision != 5) return false;
            TestTrue(TEXT("私人箱子与背包守恒"), Stock.Quantity(Run->Stored, false) == Run->Moved &&
                Stock.Quantity(Run->Stored) == Run->BeforeStore - Run->Moved);
            if (!TestTrue(TEXT("取回采集物"), ClickButton(FName(*FString::Printf(TEXT("Take%d"), Run->Stored))))) return true;
            ++Run->Step;
            return false;
        }
        if (Run->Step == 6)
        {
            if (Stock.Revision != 6) return false;
            TestTrue(TEXT("材料取回后数量恢复"), Stock.Quantity(Run->Stored) == Run->BeforeStore &&
                Stock.Quantity(Run->Stored, false) == 0 && Stock.Quantity(Wood) == (Stock.bFreeTerrain ? Resources[Wood].Capacity : 5) - 2 && Stock.Quantity(Wood, false) == 0);
            TestTrue(TEXT("关闭背包回到地表"), ClickButton(TEXT("CloseMaterials")));
            UE_LOG(LogTemp, Display, TEXT("NetworkInventory soil=%d stone=%d iron=%d copper=%d transferred=%d"),
                Stock.Quantity(Soil), Stock.Quantity(Stone), Stock.Quantity(IronOre), Stock.Quantity(CopperOre), Run->Moved);
            return true;
        }
        const auto& Field = *State->GetHomeTerrain();
        const auto Site = [&](AGHPlanetCharacter* Pawn, int32 Step)
        {
            auto* Other = Pawn == Local ? Remote : Local;
            const double Side = Other && (Other->GetActorLocation() - Pawn->GetActorLocation()).Dot(Pawn->GetActorRightVector()) > 0 ? -1. : 1.;
            const FVector2D Offsets[] = {{650,135}, {450,565}, {-350,380}};
            const FVector Axis = (Pawn->GetActorLocation() - HomeCenter + Pawn->GetActorForwardVector() * Offsets[Step].X +
                Pawn->GetActorRightVector() * (Side * Offsets[Step].Y)).GetSafeNormal();
            return HomeCenter + Axis * ((Field.Radius() + Field.SurfaceHeight(Axis)) * 100);
        };
        const auto Changed = [&](AGHPlanetCharacter* Pawn, int32 Step)
        {
            const FVector P = Site(Pawn, Step);
            const FVector Up = (P - HomeCenter).GetSafeNormal();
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
            if (!Remote) return false;
            for (int32 I = 0; I < 3; ++I)
                if (!Changed(Local, I) || !Changed(Remote, I)) return false;
            int32 Rocks = 0;
            for (auto* Rock : TActorRange<AGHFallenRock>(World))
            {
                const auto* Shape = Cast<UDynamicMeshComponent>(Rock->GetRootComponent());
                if (!Rock->HasAuthority() && Rock->GetRock() && Shape && Shape->IsCollisionEnabled() &&
                    Shape->GetMesh()->TriangleCount() > 0) ++Rocks;
            }
            if (Rocks == 0) return false;
            TArray<FIntVector> Keys;
            Field.GetChanges().GenerateKeyArray(Keys);
            Keys.Sort([](const FIntVector& A, const FIntVector& B)
            {
                if (A.X != B.X) return A.X < B.X;
                return A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
            });
            uint32 CRC = 0;
            for (const auto& Key : Keys)
            {
                CRC = FCrc::MemCrc32(&Key, sizeof(Key), CRC);
                const float Value = Field.GetChanges().FindChecked(Key);
                CRC = FCrc::MemCrc32(&Value, sizeof(Value), CRC);
                const uint8 Material = Field.FillAt(Key);
                CRC = FCrc::MemCrc32(&Material, sizeof(Material), CRC);
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkTerrain both players collision OK samples=%d crc=%08x rocks=%d"),
                Keys.Num(), CRC, Rocks);
            TestEqual(TEXT("普通服和满材料服均只结算两次采集"), Stock.Revision, 3);
            if (Stock.bFreeTerrain)
                TestTrue(TEXT("背包超过原容量仍可采集"), Run->LastTotal > 4 * Resources[Soil].Capacity);
            SendWalkKey(EKeys::I, true);
            SendWalkKey(EKeys::I, false);
            Run->Next = Now + .35;
            ++Run->Step;
            return false;
        }
        if (Run->bWaiting)
        {
            if (Local->WasBrushRejected())
            {
                AddError(Local->GetBrushFeedback().ToString());
                return true;
            }
            const bool bFreeFill = Run->Step == 2;
            if (!Changed(Local, Run->Step) || Stock.Revision < Run->Step + (bFreeFill ? 1 : 2)) return false;
            int32 Total = 0;
            for (int32 I = Soil; I < ResourceCount; ++I) Total += Stock.Quantity(I);
            TestTrue(TEXT("开凿与挖掘入库，填充不消耗材料"),
                bFreeFill ? Total == Run->LastTotal : Total > Run->LastTotal);
            Run->LastTotal = Total;
            if (Run->Step == 0 && Run->bTunnel)
                TestFalse(TEXT("隧道地形为角色胶囊留出五米通道"), World->SweepTestByObjectType(Run->TunnelStart,
                    Run->TunnelStart + Run->Direction * 500, Local->GetActorQuat(), FCollisionObjectQueryParams(ECC_WorldStatic),
                    Local->GetCapsuleComponent()->GetCollisionShape(),
                    FCollisionQueryParams(SCENE_QUERY_STAT(NetworkTunnel), false, Local)));
            Run->Step++;
            // 转身在完整地面填土，避开洞口可能脱落的岩块。
            if (Run->Step == 2) PlanetView()->RotateView(FVector2D(UE_PI / .006, 90));
            Run->bWaiting = false;
            Run->Next = Now + .35;
            return false;
        }
        if (PlanetView()->IsMouseLook())
        {
            SendWalkKey(EKeys::P, true);
            SendWalkKey(EKeys::P, false);
            Run->Next = Now + .2;
            return false;
        }
        const ETool Tools[] = {ETool::Dig, ETool::Dig, ETool::Fill};
        const auto View = PlanetView();
        const ETool ExpectedTool = Tools[Run->Step];
        const auto Active = TerrainTool(Local->HeldItem());
        if (!Active || *Active != ExpectedTool)
        {
            if (!View->bBagOpen)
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
        const auto Result = Local->TraceBrush(Brush, Eye, Aim, Hit);
        UE_LOG(LogTemp, Display, TEXT("NetworkTerrain step=%d pixel=%s preview=%d error=%.1fcm"),
            Run->Step, *(Pixel / Size).ToString(), int32(Result), FVector::Dist(Hit.ImpactPoint, Target));
        if (!TestTrue(TEXT("客户端仅预览施工点"), Result == EBrushResult::Ready &&
            Local->EditTerrain(Brush, Eye, Aim).IsEmpty())) return true;
        if (!Run->Step)
        {
            Run->TunnelStart = Hit.ImpactPoint;
            Run->Direction = Aim;
        }
        if (!TestTrue(TEXT("指向施工位置"), PointAtHome(Pixel / Size, false))) return true;
        const auto At = View->LastPoint;
        const FModifierKeysState Shift(true,false,false,false,false,false,false,false,false);
        const auto Default = View->Brushes[uint8(Brush.Tool)].HalfMeters;
        if (!TestTrue(TEXT("钻机记住当前半径，填土铲独立"),Default ==
            (Run->Step == 1 ? Brush.HalfMeters : FTerrainBrush(Brush.Tool).HalfMeters))) return true;
        for (uint8 Step = Default; Step < Brush.HalfMeters; ++Step)
            View->OnMouseWheel(View->GetCachedGeometry(),FPointerEvent(0,At,At,{},EKeys::MouseWheelAxis,1.f,Shift));
        View->Tick(View->GetCachedGeometry(),Now,0.f);
        if (!TestTrue(TEXT("鼠标预览点与场景射线相交处一致"), View->bCanBrush && View->BrushHit &&
            View->BrushHit->ImpactPoint.Equals(Hit.ImpactPoint, 1.) &&
            View->LocalPointer(View->BrushHit->Pointer).Equals(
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
            !TestTrue(TEXT("点击标记停在预览位置"), View->ClickUntil > Now && View->LastClick.Equals(Hit.ImpactPoint, 1.))) return true;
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
        TestTrue(TEXT("使用 Quinn 和第三人称动画蓝图"), Mesh->GetSkeletalMeshAsset() &&
            Mesh->GetSkeletalMeshAsset()->GetName() == TEXT("SKM_Quinn_Simple") &&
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
        TestTrue(TEXT("大幅移动鼠标时俯角止于地表，画面不会倒转"), View->Elevation == -78.);
        SendWalkKey(EKeys::Home,true);
        SendWalkKey(EKeys::Home,false);
        const FPointerEvent Zoom(0,P,P,TSet<FKey>{},EKeys::MouseScrollUp,6,FModifierKeysState());
        View->OnMouseWheel(Geo,Zoom);
        TestTrue(TEXT("拉近突破旧下限并保留阻尼"), View->CameraDistance < 200 && View->CurrentDistance > 300);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.75f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        if (auto View = PlanetView()) TestTrue(TEXT("滚轮缩放收敛"), View->CurrentDistance < 150);
        SendWalkKey(EKeys::V,true);
        SendWalkKey(EKeys::V,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,PC]
    {
        auto View = PlanetView();
        TestTrue(TEXT("整星视角保持控制原地表角色"), View && View->CurrentDistance > 40000 &&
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
        TestTrue(TEXT("Home 回到地表，Esc 释放鼠标"), View && FMath::Abs(View->CurrentDistance - 400) < 2 &&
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
        const auto TogglePointer = []
        {
            SendWalkKey(EKeys::P,true);
            SendWalkKey(EKeys::P,false);
        };
        const auto CheckLook = [&](const TCHAR* Step)
        {
            const auto Before = View->Camera->GetActorQuat();
            Slate.RoutePointerMoveEvent(Path, Mouse(EKeys::Invalid, {}, FVector2D(45,0)), false);
            View->FollowCharacter();
            TestTrue(Step, View->IsMouseLook() && View->HasKeyboardFocus() && View->HasMouseCapture() &&
                View->GetCursor() == EMouseCursor::None && !View->Camera->GetActorQuat().Equals(Before));
        };
        TogglePointer();
        CheckLook(TEXT("再次按 P 恢复无按键环视"));
        TogglePointer();
        const auto Right = EKeys::RightMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Right, {Right}));
        Slate.RoutePointerUpEvent(Path, Mouse(Right, {}));
        CheckLook(TEXT("松开右键后仍能环视"));
        if (View->IsMouseLook()) TogglePointer();
        const auto Left = EKeys::LeftMouseButton;
        Slate.RoutePointerDownEvent(Path, Mouse(Left, {Left}));
        TogglePointer();
        Slate.RoutePointerUpEvent(Path, Mouse(Left, {}));
        CheckLook(TEXT("按住左键期间用 P 恢复环视"));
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
        const auto Before = View->Camera->GetActorQuat();
        const double Distance = View->CameraDistance;
        TestTrue(TEXT("点击恢复环视取回焦点和鼠标"), ClickButton(TEXT("ResumeLook")) &&
            View->HasKeyboardFocus() && View->IsMouseLook());
        View->FollowCharacter();
        TestTrue(TEXT("恢复环视保留朝向和缩放"), View->Camera->GetActorQuat().Equals(Before) &&
            View->CameraDistance == Distance);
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
        const auto* State = GEngine->GameViewport->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetChart().Planets.Num() != 25)
        {
            AddError(TEXT("公共星图尚未就绪"));
            return true;
        }
        Canvas->ResetView();
        const auto Geometry = Canvas->GetCachedGeometry();
        const FVector2f Size(Geometry.GetLocalSize());
        const auto& First = State->GetChart().Planets[1];
        const auto Star = FGHStarView().Project(First.Position, Size);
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
        TestTrue(TEXT("详情列出主星和所选星球"), Canvas->Route().Contains(First.Name) && Canvas->Route().Contains(TEXT("银河中心")));
        Canvas->ResetView();
        Slate.RoutePointerDownEvent(PathAt(Star), Mouse(Star, Held, Left));
        Slate.RoutePointerMoveEvent(PathAt(Center), Mouse(Center, Held, EKeys::Invalid), false);
        Slate.RoutePointerUpEvent(PathAt(Center), Mouse(Center, Empty, Left));
        TestEqual(TEXT("拖动松开不会切换星球"), Canvas->Selected().Id, First.Id);
        Click(Center * 2.f - Star);
        TestEqual(TEXT("点击平移后的主星"), Canvas->Selected().Id, FString(TEXT("C")));
        Canvas->ResetView();
        if (State->GetLocalHome())
        {
            Click(FGHStarView().Project(State->GetLocalHome()->Position, Size));
            TestEqual(TEXT("点击私人家园"), Canvas->Selected().Id, FString(TEXT("H1")));
        }
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildTest, "GalaxyHaven.Chart.Building",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBuildTest::RunTest(const FString&)
{
    using namespace GH::Building;
    auto* World = GEngine->GameViewport->GetWorld();
    if (World->GetNetMode() != NM_Standalone) return true;
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    auto* PC = World->GetFirstPlayerController();
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    auto Chart = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
    if (!State || !PC || !Chart || !State->GetLocalHome()) return false;
    Chart->SelectHome();
    const auto Saved = State->HomeTerrain;
    const auto Parts = MoveTemp(State->HomePieces);
    const auto& Home = *State->GetLocalHome();
    State->HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(*Home.HomeSeed, Home.DiameterM);
    const auto Original = PC->GetViewTarget();
    const auto WaitForHouse = [PC, Original, Start = FPlatformTime::Seconds()]
    {
        return PC->GetViewTarget() != Original || FPlatformTime::Seconds() - Start > 30;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("进入测试家园"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("降落"), ClickButton(TEXT("Land")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.7f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("打开建造栏"), ClickButton(TEXT("BuildMode")));
        return true;
    }));
    const auto Point = MakeShared<FVector2D>(FVector2D::ZeroVector);
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Point, Angle = 0, Next = 0.]() mutable
    {
        if (FPlatformTime::Seconds() < Next) return false;
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || !ClickButton(TEXT("Foundation")))
        {
            AddError(TEXT("未能选择地基"));
            return true;
        }
        FVector2D Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        FPiece Plan;
        const FVector Body = Walker->GetActorLocation();
        TestTrue(TEXT("禁止覆盖角色"), Walker->Build(Body, -Walker->GetActorUpVector(), EPart::Foundation,
            0, Plan, true) != EPlacement::Ready && State->GetHomePieces().IsEmpty());
        for (double X : {.67,.33,.58,.42,.76,.24,.5,.83,.17})
        for (int32 Row = 0; Row < 26; ++Row)
        {
            const FVector2D P(X, .44 + .015 * ((Row+1)/2) * (Row%2 ? 1 : -1));
            FVector Eye, Aim;
            if (!PC->DeprojectScreenPositionToWorld(P.X*Pixels.X, P.Y*Pixels.Y, Eye, Aim)) continue;
            const auto Preview = Walker->Build(Eye, Aim, EPart::Foundation, 1, Plan, false);
            // 四角与屋顶也要在角色 12 米的施工范围内。
            if (Preview != EPlacement::Ready || !FMath::IsWithinInclusive(FVector::Dist(Body, Plan.Floor.GetLocation()), 420., 830.) ||
                (Plan.Floor.GetLocation()-Body).Dot(Walker->GetActorUpVector()) > 10) continue;
            TestTrue(TEXT("没有地基不能悬空放墙"), Walker->Build(Eye, Aim, EPart::Wall, 0, Plan, true) == EPlacement::NeedFloor);
            *Point = P;
            SendWalkKey(EKeys::R, true);
            SendWalkKey(EKeys::R, false);
            PointAtHome(P, false);
            return true;
        }
        // 着陆后可能正对山坡，转向其他方向寻找平地。
        if (++Angle < 8)
        {
            const auto View = PlanetView();
            View->Heading = View->Heading.RotateAngleAxis(45, Walker->GetActorUpVector());
            View->Elevation = -28;
            Next = FPlatformTime::Seconds() + .15;
            return false;
        }
        AddError(TEXT("未找到可建造的地面"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]
    {
        TestTrue(TEXT("预览不修改建造数据"), State->GetHomePieces().IsEmpty());
        CaptureHome(TEXT("BuildPreview"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State, Point]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || Point->IsZero()) return true;
        const auto& Placed = State->GetHomePieces();
        PointAtHome(*Point, true);
        if (!TestEqual(TEXT("单击放置地基"), Placed.Num(), 1)) return true;
        const auto Floor = Placed[0].Floor;
        const auto Up = Floor.GetUnitAxis(EAxis::Z);
        const auto Surface = HomeSurface(PC);
        TestTrue(TEXT("地基朝向与当地径向一致"), Surface && Up.Dot((Floor.GetLocation() -
            Surface->GetComponentLocation()).GetSafeNormal()) > .99999);
        FVector2D Pixels, Screen;
        GEngine->GameViewport->GetViewportSize(Pixels);
        if (!PC->ProjectWorldLocationToScreen(Floor.TransformPosition(FVector(40,20,0)), Screen)) return true;
        *Point = Screen / Pixels;
        FVector Eye, Aim;
        PC->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Eye, Aim);
        FPiece Plan;
        const auto Adjacent = Walker->Build(Eye,Aim,EPart::Foundation,0,Plan,false);
        TestTrue(TEXT("邻接地基预览保持同一平面，间距四米"), Adjacent != EPlacement::Miss &&
            FMath::IsNearlyEqual(FVector::Dist(Plan.Floor.GetLocation(), Floor.GetLocation()),400.,.1) &&
            FMath::Abs(Up.Dot(Plan.Floor.GetLocation() - Floor.GetLocation())) < .1);
        TestTrue(TEXT("屋顶需要支撑"), Walker->Build(Eye,Aim,EPart::Roof,0,Plan,true) == EPlacement::NeedSupport);
        TestEqual(TEXT("拒绝后状态不变"), Placed.Num(), 1);
        const auto Place = [&](FName Name, EPart Kind, int32 Slot)
        {
            if (!ClickButton(Name)) return false;
            for (int32 I = 0; I < 4; ++I)
            {
                const auto Result = Walker->Build(Eye,Aim,Kind,I,Plan,false);
                if (Result == EPlacement::Ready && Plan.Slot == Slot)
                {
                    const int32 Before = Placed.Num();
                    PointAtHome(*Point, true);
                    return Placed.Num() == Before + 1 && Placed.Last().Kind == Kind &&
                        Placed.Last().Slot == Slot && Placed.Last().Floor.Equals(Floor,.01);
                }
                SendWalkKey(EKeys::R, true);
                SendWalkKey(EKeys::R, false);
            }
            return false;
        };
        for (int32 Slot = 0; Slot < 4; ++Slot)
            TestTrue(TEXT("放置四角立柱"), Place(TEXT("Post"),EPart::Post,Slot));
        TestTrue(TEXT("重复放置被拒绝"), Walker->Build(Eye,Aim,EPart::Post,0,Plan,true) == EPlacement::Occupied);
        const FVector Local = Floor.InverseTransformPosition(Walker->GetActorLocation());
        const int32 Back = FMath::Abs(Local.X) > FMath::Abs(Local.Y) ? (Local.X<0 ? 0 : 2) : (Local.Y<0 ? 1 : 3);
        TestTrue(TEXT("放置后墙"), Place(TEXT("Wall"),EPart::Wall,Back));
        for (int32 Slot = 0; Slot < 4; ++Slot)
            TestTrue(TEXT("放置四边横梁"), Place(TEXT("Beam"),EPart::Beam,Slot));
        TestTrue(TEXT("放置屋顶"), Place(TEXT("Roof"),EPart::Roof,0));
        TestEqual(TEXT("完整模块数量"), Placed.Num(), 11);
        UE_LOG(LogTemp, Display, TEXT("Build test: placed=%d"), Placed.Num());
        if (auto View = PlanetView())
        {
            const auto BodyUp = Walker->GetActorUpVector();
            View->Heading = FVector::VectorPlaneProject(Floor.GetLocation() - Walker->GetActorLocation(),
                BodyUp).GetSafeNormal().RotateAngleAxis(-10,BodyUp);
            View->Elevation = -8;
            View->CameraDistance = 740;
            PointAtHome(FVector2D(.06,.3), false);
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildHouse")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        SendWalkKey(EKeys::B,true);
        SendWalkKey(EKeys::B,false);
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || State->GetHomePieces().Num() != 11) return true;
        const auto Floor = State->GetHomePieces()[0].Floor;
        Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Walker->SetActorLocationAndRotation(Floor.TransformPosition(FVector(0,0,125)), Floor.GetRotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.65f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        if (!Walker || State->GetHomePieces().Num() != 11) return true;
        const auto* Move = Walker->GetCharacterMovement();
        TestTrue(TEXT("角色可以站稳在地基上"), Move->IsMovingOnGround() &&
            Cast<UGHBuildingBox>(Move->CurrentFloor.HitResult.GetComponent()) != nullptr);
        if (!ClickButton(TEXT("Land"))) return true;
        const auto& Wall = State->GetHomePieces()[5];
        const auto Up = Wall.Floor.GetUnitAxis(EAxis::Z);
        const auto Target = Wall.Floor.GetLocation() + Up * 130;
        const auto Eye = Target + Wall.Pose().TransformVector(FVector(-850,470,350));
        PC->GetViewTarget()->SetActorLocationAndRotation(Eye, FRotationMatrix::MakeFromXZ(Target - Eye, Up).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildOverview")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("建造后离开家园"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("重进建筑场景"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, State]
    {
        TInlineComponentArray<UGHBuildingBox*> Boxes(State->GetHomeScene());
        TestEqual(TEXT("重建全部碰撞"), Boxes.Num(), 11);
        if (State->GetHomePieces().Num() == 11)
        {
            const auto& Floor = State->GetHomePieces()[0].Floor;
            FHitResult Hit;
            TestTrue(TEXT("屋顶可挡住角色"), PC->GetWorld()->LineTraceSingleByChannel(Hit,
                Floor.TransformPosition(FVector(0,0,450)),Floor.GetLocation(),ECC_Pawn) &&
                Cast<UGHBuildingBox>(Hit.GetComponent()) && CastChecked<UGHBuildingBox>(Hit.GetComponent())->PieceIndex == 10);
        }
        TestTrue(TEXT("重进后降落"), ClickButton(TEXT("Land")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.4f));
    // 先拆一根立柱，剩余支撑仍能承重。再移除其余支撑，验证真实碰撞和球形重力。
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        auto View = PlanetView();
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        const auto& House = State->GetHomePieces();
        if (!View || !Walker || House.Num() != 11) return true;
        const auto& Floor = House[0].Floor;
        Walker->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Walker->SetActorLocationAndRotation(Floor.TransformPosition(FVector(0,0,105)), Floor.GetRotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
        const auto Post = House[1+(House[5].Slot+2)%4].Pose();
        View->Heading = FVector::VectorPlaneProject(Post.GetLocation()-Floor.GetLocation(),
            Floor.GetUnitAxis(EAxis::Z)).GetSafeNormal();
        View->Elevation = 0;
        View->CameraDistance = 230;
        SendWalkKey(EKeys::Seven,true);
        SendWalkKey(EKeys::Seven,false);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.55f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11) return true;
        const auto* Pawn = Cast<AGHPlanetCharacter>(PC->GetPawn());
        TestTrue(TEXT("选中钻机"), Pawn && Pawn->HeldItem() == EGHHeldItem::Drill);
        FVector2D Screen, Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        const auto& Post = House[1+(House[5].Slot+2)%4];
        if (PC->ProjectWorldLocationToScreen(Post.Pose().GetLocation(), Screen))
            PointAtHome(Screen / Pixels, false);
        TestTrue(TEXT("瞄准不拆除"), Post.Fixed());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.16f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("BuildRemove")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11) return true;
        const auto& Post = House[1+(House[5].Slot+2)%4];
        FVector2D Screen, Pixels;
        GEngine->GameViewport->GetViewportSize(Pixels);
        if (PC->ProjectWorldLocationToScreen(Post.Pose().GetLocation(), Screen))
            PointAtHome(Screen / Pixels, true);
        TestTrue(TEXT("立柱仅命中处被切除，保留其余碰撞"), Post.Fixed() && Post.Body.IsValid() &&
            Post.Drill.Edited() && Post.Drill.Remaining > 0.f);
        TestTrue(TEXT("剩余支撑仍能承重"), House[10].Fixed() && House[10].Body.IsValid() &&
            !House[10].Body->IsSimulatingPhysics());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        auto* Walker = Cast<AGHPlanetCharacter>(PC->GetPawn());
        auto View = PlanetView();
        if (!View || !Walker || House.Num() != 11) return true;
        auto* Surface = HomeSurface(PC);
        if (!TestNotNull(TEXT("拆除场景包含星球表面"), Surface)) return true;
        const auto& Wall = House[5];
        const auto Up = Wall.Floor.GetUnitAxis(EAxis::Z);
        const FVector Eye = Walker->GetActorLocation() + Up * 50;
        FPiece Selected;
        TestTrue(TEXT("远端虚假视点无效"), Walker->Dismantle(Eye + Up * 3000,-Up,Selected,true) == EPlacement::Miss);
        for (int32 I = 5; I >= 1; --I)
        {
            if (House[I].bRemoved) continue;
            const auto Aim = (House[I].Body->GetComponentLocation() - Eye).GetSafeNormal();
            TestTrue(TEXT("拆除剩余墙柱"), Walker->Dismantle(Eye,Aim,Selected,true) == EPlacement::Ready && House[I].bRemoved);
        }
        TestTrue(TEXT("屋顶转为刚体"), House[10].Motion.IsValid() && House[10].Body.IsValid() &&
            House[10].Body->IsSimulatingPhysics());
        TestTrue(TEXT("地基保持静态"), House[0].Fixed());
        // 移开测试角色，观察失稳的梁和屋顶落到地板上。
        Walker->SetActorLocation(Wall.Floor.TransformPosition(FVector(0,2000,600)),false,nullptr,ETeleportType::TeleportPhysics);
        ClickButton(TEXT("Land"));
        const auto Target = Wall.Floor.GetLocation() + Up * 130;
        const auto Camera = Target + Wall.Pose().TransformVector(FVector(-850,470,350));
        PC->GetViewTarget()->SetActorLocationAndRotation(Camera, FRotationMatrix::MakeFromXZ(Target - Camera, Up).Rotator());
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.45f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11 || !House[10].Body.IsValid()) return true;
        const auto Offset = House[10].Body->GetComponentLocation() - House[10].Pose().GetLocation();
        const double Fall = -Offset.Dot(House[10].Floor.GetUnitAxis(EAxis::Z));
        UE_LOG(LogTemp, Display, TEXT("Structure test: radial drop %.1f cm"), Fall);
        TestTrue(TEXT("屋顶朝球心下落"), Fall > 45 && Fall < 190);
        CaptureHome(TEXT("BuildFalling"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.7f));
    const auto Fallen = MakeShared<FVector>(FVector::ZeroVector);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Fallen]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() != 11 || !House[10].Body.IsValid()) return true;
        *Fallen = House[10].Body->GetComponentLocation();
        const double Z = House[0].Floor.InverseTransformPosition(*Fallen).Z;
        UE_LOG(LogTemp, Display, TEXT("Structure test: roof above floor %.1f cm"), Z);
        TestTrue(TEXT("地板接住屋顶"), Z > 0 && Z < 150 && House[0].Fixed());
        CaptureHome(TEXT("BuildLanded"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.25f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("坍塌后返回"), ClickButton(TEXT("LeaveHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.35f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]
    {
        TestTrue(TEXT("坍塌后重进"), ClickButton(TEXT("EnterHome")));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(WaitForHouse));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Fallen, PC]
    {
        const auto& House = State->GetHomePieces();
        TInlineComponentArray<UGHBuildingBox*> Remaining(State->GetHomeScene());
        TestEqual(TEXT("已拆除的墙柱不会恢复"), Remaining.Num(),6);
        if (House.Num() == 11)
        {
            TestTrue(TEXT("落地姿态保留"), House[10].Body.IsValid() &&
                FVector::Dist(House[10].Body->GetComponentLocation(), *Fallen) < 60);
            auto View = PlanetView();
            auto* Surface = HomeSurface(PC);
            if (!View || !Surface) return true;
            // 从四个位置向下开凿，覆盖地基下方的九个支点。
            const auto Center = Surface->GetComponentLocation();
            const auto& Floor = House[0].Floor;
            const auto Up = Floor.GetUnitAxis(EAxis::Z);
            TSet<FIntVector> Dirty;
            for (double X : {-130.,130.})
            for (double Y : {-130.,130.})
            {
                const auto P = Floor.TransformPosition(FVector(X,Y,0));
                Dirty.Append(State->HomeTerrain->Apply(GH::Planet::ETool::Tunnel,(P-Center)/100.,-Up));
            }
            State->GetHomeScene()->RefreshTerrain(Dirty.Array());
            TestTrue(TEXT("开挖掏空地基，地基失去锚定"), House[0].Contacts == 0 &&
                House[0].Motion.IsValid() && House[0].Body.IsValid() && House[0].Body->IsSimulatingPhysics());
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.6f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, PC]
    {
        const auto& House = State->GetHomePieces();
        if (House.Num() == 11 && House[0].Body.IsValid())
        {
            const auto Drop = (House[0].Pose().GetLocation() - House[0].Body->GetComponentLocation()).Dot(
                House[0].Floor.GetUnitAxis(EAxis::Z));
            UE_LOG(LogTemp, Display, TEXT("Structure test: footing drop %.1f cm"), Drop);
            TestTrue(TEXT("地基真实落入坑中"), Drop > 60);
            // 独立的双柱试件，避开地面和之前的残件。用同质量的自由刚体横向撞击一根柱。
            auto View = PlanetView();
            auto* Surface = HomeSurface(PC);
            if (!View || !Surface) return true;
            auto Floor = House[0].Floor;
            const auto Up = Floor.GetUnitAxis(EAxis::Z);
            Floor.AddToTranslation(Up * 2500);
            const auto Add = [State, Floor](EPart Kind, int32 Slot)
            {
                auto& Piece = State->HomePieces.AddDefaulted_GetRef();
                Piece.Kind = Kind;
                Piece.Slot = Slot;
                Piece.Floor = Floor;
            };
            Add(EPart::Foundation,0);
            Add(EPart::Post,0);
            Add(EPart::Post,2);
            Add(EPart::Roof,0);
            Add(EPart::Post,0);
            auto& Hammer = State->HomePieces.Last();
            Hammer.Motion = MakeShared<FMotion>();
            Hammer.Motion->Pose = Hammer.Pose();
            const auto Axis = Floor.GetUnitAxis(EAxis::X);
            Hammer.Motion->Pose.AddToTranslation(Axis * 250);
            Hammer.Motion->Velocity = Axis * -1100;
            State->GetHomeScene()->SyncBuildings();
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.55f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Saved, Parts]
    {
        const auto& House = State->GetHomePieces();
        TestTrue(TEXT("刚体撞断立柱后，单柱承受不住屋顶，基座和另一根柱保持稳定"),
            House.Num() == 16 && House[11].Fixed() && House[12].Motion && House[13].Fixed() && House[14].Motion);
        TestTrue(TEXT("结束建筑测试"), ClickButton(TEXT("LeaveHome")));
        State->HomeTerrain = Saved;
        State->HomePieces = Parts;
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeTest, "GalaxyHaven.Chart.Home",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHomeTest::RunTest(const FString&)
{
    auto* World = GEngine->GameViewport->GetWorld();
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!State) return false;
    if (World->GetNetMode() != NM_Standalone)
    {
        return TestTrue(TEXT("联机接收共享星球"), State->GetLocalHome().IsSet() && State->GetHomeTerrain().IsValid());
    }
    const auto& Home = State->GetLocalHome();
    if (!TestTrue(TEXT("单机提供 H1"), Home && Home->HomeSeed)) return false;
    TestEqual(TEXT("基准直径"), Home->DiameterM, 200);
    const GH::Planet::FHomeTerrain Field(*Home->HomeSeed, Home->DiameterM);
    TestTrue(TEXT("球心实心"), Field.Density(FIntVector::ZeroValue) < 0);
    TestTrue(TEXT("外部为空气"), Field.Density(FIntVector(120, 0, 0)) > 0);
    TestTrue(TEXT("岩洞内部"), Field.Density(FIntVector(84, 0, 10)) > 0);
    TestTrue(TEXT("洞底存在岩层"), Field.Density(FIntVector(74, 0, 10)) < 0);
    if (PlanetView() && !ClickButton(TEXT("LeaveHome"))) return false;
    auto Canvas = FindChart(FSlateApplication::Get().GetGameViewport().ToSharedRef());
    if (!Canvas) return false;
    // 自动化使用独立的地形，离开后恢复玩家的修改。
    const auto SavedTerrain = State->HomeTerrain;
    const auto SavedPieces = MoveTemp(State->HomePieces);
    State->HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(Field);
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
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC, Original, Start = FPlatformTime::Seconds()]
    {
        if (!HasAnyErrors() && PC->GetViewTarget() == Original.Get() && FPlatformTime::Seconds() - Start < 25) return false;
        auto* Scene = PC->GetWorld()->GetGameState<AGHGalaxyGameState>()->GetHomeScene();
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
        TestTrue(TEXT("表面朝外且体积对应百米半径"), Volume > 3.5e6 && Volume < 5e6);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(2));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { CaptureHome(TEXT("HomeOrbit")); return true; }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, PC]
    {
        const FVector Before = PC->GetViewTarget()->GetActorLocation();
        if (auto* Surface = HomeSurface(PC))
        {
            FHitResult Hit;
            TestTrue(TEXT("相机向球心的射线命中岩土"), PC->GetWorld()->LineTraceSingleByChannel(Hit, Before,
                Surface->GetComponentLocation(), ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(HomeTerrain), true)));
        }
        TestTrue(TEXT("点击岩洞视角"), ClickButton(TEXT("CaveView")));
        TestTrue(TEXT("观察距离变化"), FVector::Dist(Before, PC->GetViewTarget()->GetActorLocation()) > 10000);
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
        TestTrue(TEXT("禁止向脚下填土"), Walker->TraceBrush(Fill, *StartPoint, -Up, Feet) ==
            GH::Planet::EBrushResult::Overlap && Walker->EditTerrain(Fill, *StartPoint, -Up).IsEmpty());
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
        auto& Field = *State->HomeTerrain;
        int32 X = 116;
        while (X > 50 && Field.Density(FIntVector(X,0,0)) >= 0) --X;
        *Base = FVector(X,0,0);
        TSet<FIntVector> Dirty;
        for (int32 I = 0; I <= 10; I += 2)
            Dirty.Append(Field.Apply(GH::Planet::ETool::Fill, *Base + FVector(I,0,0), FVector::ForwardVector));
        State->GetHomeScene()->RefreshTerrain(Dirty.Array());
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
        auto* Scene = State->GetHomeScene();
        if (!TestNotNull(TEXT("岩柱所在场景"), Scene)) return true;
        auto& Field = *State->HomeTerrain;
        const int32 Old = Field.Rocks().Num();
        auto Dirty = Field.Apply(GH::Planet::ETool::Tunnel, *Base + FVector(6,0,0), -FVector::ForwardVector);
        Scene->RefreshTerrain(Dirty);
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
        TestTrue(TEXT("保留选择"), Restored && Restored->Selected().HomeSeed.IsSet());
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
        if (auto* Scene = State->GetHomeScene())
            for (const auto& Actor : Scene->GetRocks())
                bRestored |= FVector::Dist(CastChecked<UPrimitiveComponent>(Actor->GetRootComponent())->GetCenterOfMass(), *StartPoint) < 80;
        TestTrue(TEXT("再次进入时岩块保留坍塌后的位置"), bRestored);
        TestTrue(TEXT("离开测试家园"), ClickButton(TEXT("LeaveHome")));
        State->HomeTerrain = SavedTerrain;
        State->HomePieces = SavedPieces;
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(.3f));
    return true;
}

// 在一个新空服中放置朝向相机的墙。按下和松开在同一帧完成，检验快速拖动不漏格。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallDragTest, "GalaxyHaven.Network.DragWall",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWallDragTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        int32 Step = 0;
        FBagChoice Choice;
        FVector FloorAim = FVector::ZeroVector;
        int32 Edge = 0;
        int32 BlastId = 0;
        uint64 PreviewFrame = 0;
        bool bResultShot = false;
        bool bRopeShot = false;
        FTransform BlastWall = FTransform::Identity;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 40)
        {
            AddError(FString::Printf(TEXT("墙体拖动输入超时，步骤 %d"), Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto View = PlanetView();
        if (!Pawn || !State || World->GetNetMode() != NM_Client || !View || !View->HasKeyboardFocus() ||
            !Cast<ACameraActor>(PC->GetViewTarget()) || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        const auto& Parts = State->GetHomePieces();
        const auto& Reply = Pawn->GetBuildReply();
        if (Reply.Operation < Run->Step) return false;
        if (Run->Step && !TestTrue(TEXT("每一步只发一次请求，服务端接受"), Reply.Operation == Run->Step &&
            Reply.Result == EPlacement::Ready && !Reply.bReplay)) return true;
        if (State->GetBuildRevision() < FMath::Min(9, Run->Step)) return false;
        if (Run->Step == 3 && Run->Choice.Waiting(3, "PatchWall")) return false;
        if (Run->Step == 4 && Run->Choice.Waiting(4, "GridWall")) return false;
        if (Run->Step == 8 && Run->Choice.Waiting(8, "Blast")) return false;
        const auto Key = [](FKey K) { SendWalkKey(K, true); SendWalkKey(K, false); };
        FVector2D Size;
        GEngine->GameViewport->GetViewportSize(Size);
        if (Run->Step == 9)
        {
            const FVector Center = Run->BlastWall.GetLocation();
            const FVector Across = Run->BlastWall.GetUnitAxis(EAxis::X) * 20;
            if (!TestTrue(TEXT("爆破回执确认原墙，墙心碰撞已移除"), State->GetBuildRevision() == 9 &&
                Reply.Action == EGHBuildAction::Blast && Reply.PieceId == Run->BlastId &&
                !World->LineTraceTestByChannel(Center - Across, Center + Across, ECC_Visibility))) return true;
            if (!Run->PreviewFrame) Run->PreviewFrame = GFrameCounter + 3;
            if (GFrameCounter < Run->PreviewFrame) return false;
            if (!Run->bResultShot)
            {
                CaptureHome(TEXT("NetworkBlastResult"));
                Run->bResultShot = true;
            }
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkBlastInput OK id=%d radius=%.1f rev=9"), Run->BlastId, State->GetBlastRadius());
            Key(EKeys::T);
        }
        if (Run->Step >= 9)
        {
            // 绞盘操作沿用玩家的请求序号，不额外提交建筑版本。角色复制与操作回执可先后到达。
            const auto& Winch = Pawn->GetWinch();
            FVector A, B;
            const int32 Count = Pawn->GetWinchPoints(A, B);
            if (Count != (Run->Step == 12 ? 0 : Run->Step - 9)) return false;
            const auto Refresh = [&] { View->Tick(View->GetCachedGeometry(), FPlatformTime::Seconds(), 0.f); };
            const auto Visual = [&](FName Tag)
            {
                return PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(Tag);
            };
            if (Run->Step <= 10)
            {
                // 在爆破后保留的墙边与地基朝向玩家的一面，分别选择能看到的命中点。
                const bool bFirst = Run->Step == 9;
                FVector2D Point;
                FGHBuildRequest Pick;
                for (double Y : {138., -138., 122., -122., 150., -150.})
                {
                    const FVector Offset = bFirst ? FVector(10,Y,55) : FVector(16,-Y,-140);
                    FVector2D Pixel;
                    FVector Eye, Aim;
                    if (!PC->ProjectWorldLocationToScreen(Run->BlastWall.TransformPosition(Offset), Pixel) ||
                        !PC->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim) ||
                        Pawn->PreviewWinch(Eye, Aim, Pick) != EPlacement::Ready ||
                        Pick.TargetId != (bFirst ? Run->BlastId : Parts[0].Id) || !PointAtHome(Pixel / Size, false)) continue;
                    Point = Pixel / Size;
                    break;
                }
                if (!TestTrue(TEXT("找到可见的绞盘锚点"), !Point.IsZero())) return true;
                Refresh();
                const auto* Marker = Visual(TEXT("HomeBuildingPreview"));
                const auto* Guide = Visual(TEXT("HomeWinchPreview"));
                if (!TestTrue(TEXT("锚点预览位置正确，选 B 时显示无碰撞引导线"),
                    Marker && Marker->IsVisible() && !Marker->IsCollisionEnabled() &&
                    Marker->GetComponentLocation().Equals(Pick.Hit, 1.) &&
                    (bFirst || (Guide && Guide->IsVisible() && !Guide->IsCollisionEnabled() &&
                    Guide->GetComponentLocation().Equals((A+Pick.Hit)*.5, 1.))))) return true;
                if (!TestTrue(TEXT("左键确认绞盘锚点"), PointAtHome(Point, true))) return true;
                ++Run->Step;
                Run->PreviewFrame = 0;
                return false;
            }
            Refresh();
            const auto* Rope = Visual(TEXT("HomeWinchRope"));
            if (Run->Step == 11)
            {
                if (!Run->PreviewFrame) Run->PreviewFrame = GFrameCounter + 3;
                if (GFrameCounter < Run->PreviewFrame) return false;
                const auto Reel = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
                const auto Release = FindWidget(View.ToSharedRef(), TEXT("ReleaseWinch"));
                if (!TestTrue(TEXT("两点绑定后默认暂停，R 和 X 可用，实绳无碰撞"),
                    Reply.Action == EGHBuildAction::Winch && !Winch.bReeling && Reel && Reel->IsEnabled() &&
                    Release && Release->IsEnabled() && Rope && Rope->IsVisible() && !Rope->IsCollisionEnabled() &&
                    Rope->GetComponentLocation().Equals((A+B)*.5, 1.) &&
                    FMath::IsNearlyEqual(Rope->GetComponentTransform().GetScale3D().X * 2, FVector::Distance(A,B), 1.)))
                    return true;
                if (!Run->bRopeShot)
                {
                    CaptureHome(TEXT("NetworkWinchBound"));
                    Run->bRopeShot = true;
                }
                if (FScreenshotRequest::IsScreenshotRequested()) return false;
                Key(EKeys::Three);
                Refresh();
                if (!TestTrue(TEXT("换工具保留已绑定绳索"), Rope->IsVisible())) return true;
                Key(EKeys::T);
                Key(EKeys::X);
                ++Run->Step;
                return false;
            }
            if (!TestTrue(TEXT("X 解除后锚点与实绳消失，建筑版本保持"),
                Reply.Action == EGHBuildAction::Release && !Winch.A.Id && !Winch.B.Id &&
                (!Rope || !Rope->IsVisible()) && State->GetBuildRevision() == 9)) return true;
            Key(EKeys::B);
            UE_LOG(LogTemp, Display, TEXT("NetworkWinchInput OK points=2 released=1 rev=9"));
            return true;
        }
        if (!TestTrue(TEXT("在独立空服按顺序执行"), State->GetBuildRevision() == Run->Step &&
            Parts.Num() == FMath::Min(2, Run->Step))) return true;
        FGHBuildRequest Request;
        FPiece Plan;
        if (!Run->Step)
        {
            // 初始视野正对陡坡。在周围寻找能看见地板和墙脚的位置，再转动相机。
            const FVector Up = Pawn->GetActorUpVector();
            const FVector Front = FVector::VectorPlaneProject(PC->GetViewTarget()->GetActorForwardVector(), Up).GetSafeNormal();
            const FVector Sight = Pawn->GetActorLocation() + Up * 50;
            for (int32 Angle = 0; Angle < 360; Angle += 15)
            for (double Range : {480., 560., 650., 400.})
            {
                const FVector Eye = Sight + Front.RotateAngleAxis(Angle, Up) * Range + Up * 200;
                if (Pawn->PreviewBuild(Eye, -Up, EPart::Foundation, 0, Plan, Request) != EPlacement::Ready) continue;
                const FVector Local = Plan.Floor.InverseTransformPosition(Sight);
                if (Local.Z < 40 || Local.Z > 220) continue;
                Run->Edge = (4 + FMath::RoundToInt(FMath::Atan2(Local.Y, Local.X) / UE_HALF_PI)) % 4;
                Plan.Kind = EPart::Wall;
                Plan.Slot = Run->Edge;
                Run->FloorAim = Plan.Pose().TransformPosition(FVector(0,0,-130));
                if (World->LineTraceTestByChannel(Sight, Run->FloorAim, ECC_Visibility,
                    FCollisionQueryParams(SCENE_QUERY_STAT(WallInput), true, Pawn)))
                    continue;
                const FVector Toward = Plan.Pose().GetLocation() - Sight;
                const double Yaw = FMath::Atan2(Up.Dot(Front.Cross(Toward)), Front.Dot(Toward));
                if (!View->IsMouseLook()) Key(EKeys::P);
                const FVector2D Move(Yaw / .006, 0);
                View->OnMouseMove(View->GetCachedGeometry(),
                    FPointerEvent(0, Move, FVector2D::ZeroVector, TSet<FKey>{}, EKeys::Invalid, 0, FModifierKeysState()));
                Key(EKeys::P);
                Key(EKeys::B);
                Run->Step = Pawn->SubmitBuild(Request);
                return false;
            }
            AddError(TEXT("周围没有合适的地基位置"));
            return true;
        }
        if (Run->Step == 1)
        {
            const FVector Up = Parts[0].Floor.GetUnitAxis(EAxis::Z);
            if (!TestTrue(TEXT("放置朝向相机的墙"), Pawn->PreviewBuild(Run->FloorAim + Up * 195,
                -Up, EPart::Wall, 0, Plan, Request) == EPlacement::Ready && Plan.Slot == Run->Edge)) return true;
            Run->Step = Pawn->SubmitBuild(Request);
            return false;
        }
        const auto& WallPart = Parts[1];
        if (Run->Step == 3 || Run->Step == 4)
        {
            const bool bCut = Run->Step == 3;
            if (!TestTrue(TEXT("拖动命中整段且保持墙体编号"),
                Reply.Action == (bCut ? EGHBuildAction::Cut : EGHBuildAction::Patch) &&
                Reply.PieceId == WallPart.Id && WallPart.WallId == WallPart.Id &&
                FMath::IsNearlyEqual(Wall::Fraction(WallPart.Cells) * Wall::OriginalCount, bCut ? 168. : 221.))) return true;
            if (bCut) CaptureHome(TEXT("NetworkWallDoor"));
        }
        // 在右边缘点建一格，跨过第 8 行块边界向上连铺，再框填两列，最终框擦还原。
        if (Run->Step >= 5)
        {
            const auto Action = Run->Step <= 6 ? EGHBuildAction::Line :
                Run->Step == 7 ? EGHBuildAction::Fill : EGHBuildAction::Erase;
            if (!TestTrue(TEXT("墙格编辑回执仍对应原墙"), Reply.Action == Action && Reply.PieceId == WallPart.Id &&
                WallPart.WallId == WallPart.Id && WallPart.Body.IsValid() &&
                (WallPart.Cells.IsEmpty() || WallPart.Cells.Num() == Wall::Count))) return true;
            for (int32 I = 0; I < Wall::Count; ++I)
            {
                const int32 Col = I % Wall::Columns, Row = I / Wall::Columns;
                const bool bLine = Run->Step < 8 && Col == 25 && Row >= 5 && Row <= (Run->Step == 5 ? 5 : 9);
                const bool bFill = Run->Step == 7 && Col >= 26 && Col <= 27 && Row >= 6 && Row <= 8;
                const bool bSolid = WallPart.Cells.IsEmpty() ? Wall::Original(I) : WallPart.Cells[I] != 0;
                if (bSolid != (Wall::Original(I) || bLine || bFill))
                {
                    AddError(FString::Printf(TEXT("墙格输入步骤 %d，列 %d 行 %d 材料不符"), Run->Step, Col, Row));
                    return true;
                }
            }
            if (Run->Step == 8)
            {
                const bool bFirst = !Run->BlastId;
                if (bFirst)
                {
                    UE_LOG(LogTemp, Display, TEXT("NetworkWallDrag OK cut=53 patch=53 point=1 line=4 fill=6 erase=11 rev=8"));
                    Run->BlastId = WallPart.Id;
                    Run->BlastWall = WallPart.Pose();
                }
                FVector2D Pixel;
                FVector Eye, Aim;
                if (!TestTrue(TEXT("选择爆破后瞄准已恢复的墙心"), PC->ProjectWorldLocationToScreen(
                    Run->BlastWall.GetLocation(), Pixel) && PC->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim) &&
                    Pawn->PreviewBlast(Eye, Aim, Plan, Request) == EPlacement::Ready &&
                    Request.TargetId == Run->BlastId && PointAtHome(Pixel / Size, false))) return true;
                View->Tick(View->GetCachedGeometry(), FPlatformTime::Seconds(), 0.f);
                const auto* Sphere = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeBuildingPreview"));
                if (!TestTrue(TEXT("爆破预览球心与半径准确，无碰撞且尚未提交"), Sphere && Sphere->IsVisible() &&
                    !Sphere->IsCollisionEnabled() && Sphere->GetComponentLocation().Equals(Request.Hit, 1.) &&
                    Sphere->GetComponentTransform().GetScale3D().Equals(FVector(State->GetBlastRadius()), .01) &&
                    Reply.Operation == 8 && State->GetBuildRevision() == 8)) return true;
                // 组件注册后要经过渲染线程才能出现在画面中，不能在同一帧请求截图。
                if (bFirst) Run->PreviewFrame = GFrameCounter + 3;
                if (GFrameCounter < Run->PreviewFrame) return false;
                if (Run->PreviewFrame)
                {
                    CaptureHome(TEXT("NetworkBlastPreview"));
                    Run->PreviewFrame = 0;
                }
                if (FScreenshotRequest::IsScreenshotRequested()) return false;
                if (!TestTrue(TEXT("单击预览位置引爆"), PointAtHome(Pixel / Size, true))) return true;
                ++Run->Step;
                return false;
            }
            if (Run->Step == 7) CaptureHome(TEXT("NetworkWallGrid"));
        }
        const auto Cell = [](int32 Col, int32 Row) { return Wall::CellCenter(Row * Wall::Columns + Col); };
        FVector From(0,0,-110), To(0,0,34);
        switch (Run->Step)
        {
        case 2:
            if (!Run->PreviewFrame)
            {
                if (!UsePackItem("CutWall")) return false;
                // 开包时相机冻结。关包后先让跟随视角、投影和 Slate 命中网格同时更新。
                Run->PreviewFrame = GFrameCounter + 3;
                return false;
            }
            if (GFrameCounter < Run->PreviewFrame) return false;
            Run->PreviewFrame = 0;
            View->OnMouseWheel(View->GetCachedGeometry(), FPointerEvent(0, FVector2D::ZeroVector,
                FVector2D::ZeroVector, TSet<FKey>{}, EKeys::MouseScrollDown, -1, FModifierKeysState()));
            break;
        case 4: From = To = Cell(25,5); break;
        case 5: From = Cell(25,5); To = Cell(25,9); break;
        case 6: Key(EKeys::R); From = Cell(25,6); To = Cell(27,8); break;
        case 7: Key(EKeys::R); From = Cell(25,5); To = Cell(27,9); break;
        }
        FVector2D Start, End;
        if (!TestTrue(TEXT("投影墙面两端"), PC->ProjectWorldLocationToScreen(
            WallPart.Pose().TransformPosition(From), Start) && PC->ProjectWorldLocationToScreen(
            WallPart.Pose().TransformPosition(To), End))) return true;
        Start /= Size;
        End /= Size;
        bool bCaptured = false;
        if (!TestTrue(TEXT("派发单击或拖动"), PointAtHome(Start, true, Run->Step == 4 ? nullptr : &End,
            [&] { bCaptured = View->HasMouseCapture(); }))) return true;
        if (!TestTrue(*FString::Printf(TEXT("墙面起点由地表捕获，步骤 %d，位置 %s"),Run->Step,*Start.ToString()), bCaptured))
            return true;
        ++Run->Step;
        return false;
    }));
    return true;
}

// 单个图形客户端。用真实键鼠放置、拆除、切换柱脚接头并敲断一侧。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingInputTest, "GalaxyHaven.Network.PlacementInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBuildingInputTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const auto Key = [](FKey K) { SendWalkKey(K, true); SendWalkKey(K, false); };
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        FVector2D Point = FVector2D::ZeroVector;
        FPiece Floor;
        TWeakObjectPtr<USceneComponent> Model;
        int32 InitialCount = 0;
        int32 InitialRevision = 0;
        int32 InitialOperation = 0;
        FVector LockedFloor;
        bool bCaptured = false;
        int32 SlotSearch = 0;
        int32 CatalogStep = 0;
        FBagChoice Choice;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run, Key]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Start > 45)
        {
            const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
            AddError(FString::Printf(TEXT("联机建造输入超时，步骤 %d，选件步骤 %d，当前焦点 %s"),
                Run->Step, Run->CatalogStep, Focus ? *Focus->GetType().ToString() : TEXT("无")));
            return true;
        }
        // 切到钻机时持续悬停，保证截图前的渲染帧已显示切削范围。
        if (Now < Run->Next && Run->Step != 8) return false;
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto View = PlanetView();
        if (!Pawn || !State || World->GetNetMode() != NM_Client || !View ||
            !Cast<ACameraActor>(PC->GetViewTarget()) || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        // 分类按钮和背包都是地表视图的子控件。选择模板后必须重新由地表接收按键。
        if (!View->HasKeyboardFocus() && !(View->bBagOpen && View->HasFocusedDescendants())) return false;
        const auto& Parts = State->GetHomePieces();
        const auto& Reply = Pawn->GetBuildReply();
        FName Choice;
        switch (Run->Step)
        {
        case 6: Choice = "Beam"; break;
        case 7: Choice = "Roof"; break;
        case 8:
            if (View->bBuilding) Key(EKeys::Seven);
            if (Pawn->HeldItem() != EGHHeldItem::Drill) return false;
            break;
        case 10: case 12: Choice = "CutWall"; break;
        case 11: case 13: Choice = "PatchWall"; break;
        case 14: Choice = "GridWall"; break;
        case 18: Choice = "Blast"; break;
        }
        if (!Choice.IsNone() && Run->Choice.Waiting(Run->Step, Choice)) return false;
        // 离屏窗口仍会收到桌面光标的合成悬停。路由鼠标后在同一帧更新视图并读取实际组件。
        if (Run->Step == 2 || (Run->Step >= 4 && Run->Step <= 8))
        {
            if (!TestTrue(TEXT("鼠标在建造视口内"), PointAtHome(Run->Point, false))) return true;
            View->Tick(View->GetCachedGeometry(), Now, 0.f);
        }
        if (Now < Run->Next) return false;
        const auto* Preview = PC->GetViewTarget()->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeBuildingPreview"));
        const auto Shows = [Preview](const FPiece& Piece)
        {
            return Preview && Preview->IsVisible() && !Preview->IsCollisionEnabled() &&
                Preview->GetComponentLocation().Equals(Piece.Pose().GetLocation(), 1.) &&
                Preview->GetComponentQuat().Equals(Piece.Pose().GetRotation(), .002);
        };
        FVector2D Size;
        GEngine->GameViewport->GetViewportSize(Size);
        if (Run->Step == 0)
        {
            if (!TestTrue(TEXT("场内没有建筑或残件"), !Parts.ContainsByPredicate(
                [](const FPiece& P) { return !P.bRemoved || P.GroupId != 0; }))) return true;
            Run->InitialCount = Parts.Num();
            Run->InitialRevision = State->GetBuildRevision();
            Run->InitialOperation = Reply.Operation;
            if (!View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::B);
            if (!TestFalse(TEXT("从环视打开建造菜单释放光标"), View->IsMouseLook())) return true;
        }
        else if (Run->Step == 1)
        {
            if (Run->CatalogStep == 0)
            {
                // 右键菜单弹出后独占输入，数字键只在浏览列表时切换快捷栏。
                if (!FindWidget(View.ToSharedRef(), "BagUse"))
                {
                    for (const FKey& Digit : {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
                        EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero})
                    {
                        Key(Digit);
                        if (!TestTrue(TEXT("背包内数字键不关包、不捕获鼠标、不施工"), View->bBagOpen &&
                            !View->HasMouseCapture() && !View->BuildPreview && Reply.Operation == Run->InitialOperation &&
                            State->GetBuildRevision() == Run->InitialRevision)) return true;
                        if (Digit == EKeys::Four && !TestTrue(TEXT("数字键 4 选中墙体"),
                            View->ActiveEntry() == GH::Pack::EEntry::Wall)) return true;
                    }
                }
                // B 直接显示建造分类，不需要先点击分类按钮。
                for (const auto* Tag : {TEXT("Deck"),TEXT("StairDeck"),TEXT("Stairs"),TEXT("Fence"),TEXT("Decor")})
                {
                    const auto Item = FindWidget(View.ToSharedRef(), Tag);
                    if (!TestTrue(Tag, Item && Item->GetCachedGeometry().GetLocalSize().X > 0)) return true;
                }
                if (!UsePackItem("StairDeck")) return false;
                if (!TestTrue(TEXT("选择楼梯口板"),
                    View->Part == EPart::StairDeck && View->bBuilding && !View->bBagOpen &&
                    View->HasKeyboardFocus() && View->IsMouseLook())) return true;
                Key(EKeys::R);
                if (!TestTrue(TEXT("楼梯口原地转向，未发起施工"),View->Placement.Rotation == 6 &&
                    Reply.Operation == Run->InitialOperation && State->GetBuildRevision() == Run->InitialRevision)) return true;
                Key(EKeys::Tab);
                ++Run->CatalogStep;
                Run->Next = Now + .2;
                return false;
            }
            for (const auto* Tag : {TEXT("CloseMaterials"), TEXT("Foundation"), TEXT("Wall"), TEXT("Post"),
                TEXT("Beam"), TEXT("Roof"), TEXT("Block"), TEXT("CutWall"), TEXT("PatchWall"),
                TEXT("GridWall"), TEXT("Blast"), TEXT("Winch")})
            {
                const auto Button = FindWidget(View.ToSharedRef(), Tag);
                if (!TestTrue(Tag, Button && Button->GetCachedGeometry().GetLocalSize().X > 0)) return true;
            }
            if (Run->CatalogStep == 1)
            {
                Key(EKeys::Seven);
                if (!TestTrue(TEXT("Tab 恢复建造页，数字键 7 切换钻机且保留光标"), View->bBagOpen &&
                    !View->bBuilding && Pawn->HeldItem() == EGHHeldItem::Drill && !View->HasMouseCapture() &&
                    !FindWidget(View.ToSharedRef(), TEXT("PackTunnel")) && FindWidget(View.ToSharedRef(), TEXT("StairDeck"))))
                    return true;
                if (!UsePackItem("Foundation")) return false;
                if (!TestTrue(TEXT("预览地基后恢复中心准星"),
                    View->IsMouseLook() && View->Part == EPart::Foundation)) return true;
                ++Run->CatalogStep;
                Run->Next = Now + .2;
                return false;
            }
            if (Run->CatalogStep == 2)
            {
                if (!TestTrue(TEXT("从工具栏点换件，回到建造页"), ClickButton(TEXT("ChooseBuildItem")) &&
                    View->bBagOpen && FindWidget(View.ToSharedRef(), TEXT("StairDeck")))) return true;
                ++Run->CatalogStep;
                Run->Next = Now + .2;
                return false;
            }
            if (!UsePackItem("Foundation")) return false;
            if (!TestTrue(TEXT("鼠标换件后保留自由光标，不立即施工"),
                !View->bBagOpen && View->bBuilding && !View->IsMouseLook() && View->Part == EPart::Foundation &&
                State->GetBuildRevision() == Run->InitialRevision && Reply.Operation == Run->InitialOperation)) return true;
            const auto Wheel = [&](float Step)
            {
                View->OnMouseWheel(View->GetCachedGeometry(), FPointerEvent(0, FVector2D::ZeroVector,
                    FVector2D::ZeroVector, TSet<FKey>{}, EKeys::MouseWheelAxis, Step, FModifierKeysState()));
            };
            Wheel(-1);
            Wheel(1);
            Wheel(1);
            // 通过相机反投影寻找地板和四角都在施工范围内的像素。
            for (double X : {.66, .34, .57, .43, .72, .28, .5})
            {
                for (int32 I = 0; I < 24; ++I)
                {
                    const FVector2D P(X, .31 + I * .018);
                    FVector Eye, Aim;
                    if (!PC->DeprojectScreenPositionToWorld(P.X * Size.X, P.Y * Size.Y, Eye, Aim)) continue;
                    if (Pawn->Build(Eye, Aim, EPart::Foundation, 1, Run->Floor, false) == EPlacement::Ready &&
                        FMath::IsWithinInclusive(FVector::Dist(Pawn->GetActorLocation(), Run->Floor.Floor.GetLocation()), 420., 820.) &&
                        PointAtHome(P, false)) { Run->Point = P; break; }
                }
                if (!Run->Point.IsZero()) break;
            }
            if (!TestTrue(TEXT("找到可建造的屏幕位置"), !Run->Point.IsZero())) return true;
        }
        else if (Run->Step == 2)
        {
            if (!Shows(Run->Floor))
            {
                AddError(FString::Printf(TEXT("地基预览异常：鼠标锁定 %d，位置 %s，期望 %s，实际 %s，可见 %d，碰撞 %d"),
                    View->IsMouseLook(), *Run->Point.ToString(), *Run->Floor.Pose().ToString(),
                    Preview ? *Preview->GetComponentTransform().ToString() : TEXT("无"),
                    Preview && Preview->IsVisible(), Preview && Preview->IsCollisionEnabled()));
                return true;
            }
            if (!TestTrue(TEXT("旋转和预览尚未提交"), Parts.Num() == Run->InitialCount &&
                State->GetBuildRevision() == Run->InitialRevision && Reply.Operation == Run->InitialOperation)) return true;
            // 截图要等下一次绘制完成，避免同帧的左键提交先清掉预览。
            if (!Run->bCaptured && FParse::Param(FCommandLine::Get(), TEXT("HomeScreenshots")))
            {
                Run->bCaptured = true;
                CaptureHome(TEXT("NetworkBuildPreview"));
                return false;
            }
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            if (!TestTrue(TEXT("确认前有可施工请求"), View->BuildPreview.IsSet())) return true;
            // 模拟预览后同帧更换落点。第一击只重绘，第二击才能提交。
            View->BuildPreview->ExpectedFloor.X += 400.;
            View->AimBrush(View->AimPoint(), true);
            if (!TestTrue(TEXT("落点已变，先更新预览且不发请求"), !View->Placements.Pending() &&
                View->BuildPreview && View->BuildPreview->ExpectedFloor.Equals(Run->Floor.Floor.GetLocation(), 1.))) return true;
            if (!TestTrue(TEXT("点击已预览位置"), PointAtHome(Run->Point, true))) return true;
        }
        else if (Run->Step == 3)
        {
            if (Reply.Operation == Run->InitialOperation) return false;
            if (!TestTrue(TEXT("收到一次放置成功回执"), Reply.Operation == Run->InitialOperation + 1 &&
                Reply.Result == EPlacement::Ready && Reply.Action == EGHBuildAction::Place && !Reply.bReplay)) return true;
            if (State->GetBuildRevision() == Run->InitialRevision) return false;
            if (!TestTrue(TEXT("服务端放置的地基与预览一致"), Parts.Num() == Run->InitialCount + 1 &&
                Parts.Last().Id == Reply.PieceId && Parts.Last().Body.IsValid() &&
                Parts.Last().Floor.Equals(Run->Floor.Floor, .01))) return true;
            Run->Floor = Parts.Last();
            for (USceneComponent* Child : Run->Floor.Body->GetAttachChildren())
                if (Child && Child->ComponentHasTag(TEXT("HomeBuildingVisual"))) Run->Model = Child;
            if (!TestTrue(TEXT("地基外观已挂接"), Run->Model.IsValid())) return true;
            CaptureHome(TEXT("NetworkBuildPlaced"));
            Run->bCaptured = false;
            FVector2D Pixel;
            if (!TestTrue(TEXT("投影地基上的吸附目标"), PC->ProjectWorldLocationToScreen(
                Run->Floor.Floor.TransformPosition(FVector(60, 30, 0)), Pixel))) return true;
            Run->Point = Pixel / Size;
            Key(EKeys::Four);
            if (!TestTrue(TEXT("瞄准已复制的地基"), PointAtHome(Run->Point, false))) return true;
        }
        else if (Run->Step <= 7)
        {
            const EPart Kinds[] = {EPart::Wall, EPart::Post, EPart::Beam, EPart::Roof};
            const int32 Index = Run->Step - 4;
            const auto Rotate = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
            const auto Pixel = Run->Point * Size;
            FVector Eye, Aim;
            FPiece Part;
            const auto Expected = Index < 2 ? EPlacement::Ready : EPlacement::NeedSupport;
            if (!TestTrue(FString::Printf(TEXT("第 %d 步的构件模型与换位开关"), Run->Step),
                Rotate && Rotate->GetVisibility().IsVisible() &&
                PC->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim) &&
                Pawn->Build(Eye, Aim, Kinds[Index], 0, Part, false) == Expected && Shows(Part))) return true;
            if (!Index)
            {
                if (!TestTrue(TEXT("墙体工具栏可改石墙、门框并返回放置，选中不扣费"),
                    ClickButton("Reinforce") && View->ActionMode == EGHBuildAction::Reinforce &&
                    ClickButton("DoorFrame") && View->ActionMode == EGHBuildAction::DoorFrame &&
                    ClickButton("DoorFrame") && View->ActionMode == EGHBuildAction::Place &&
                    State->GetBuildRevision() == Run->InitialRevision + 1)) return true;
                if (!PointAtHome(Run->Point, false)) return true;
                View->Tick(View->GetCachedGeometry(), Now, 0.f);
            }
            if (Index < 2)
            {
                const auto& Geo = View->GetCachedGeometry();
                const FModifierKeysState Shift(true,false,false,false,false,false,false,false,false);
                View->OnMouseWheel(Geo, FPointerEvent(0, FVector2D::ZeroVector, FVector2D::ZeroVector,
                    TSet<FKey>{}, EKeys::MouseWheelAxis, 1, Shift));
                View->Tick(Geo, Now, 0.f);
                if (!TestTrue(TEXT("Shift 滚轮让墙沿地基换边、立柱原地转向"),
                    View->BuildPreview && View->BuildPreview->Slot == (Index ? Part.Slot : (Part.Slot + 1) % 4) &&
                    View->BuildPreview->Rotation == (Index ? 6 : 0) &&
                    Preview->GetComponentLocation().Equals(Part.Pose().GetLocation(), 1.) == (Index != 0) &&
                    !Preview->GetComponentQuat().Equals(Part.Pose().GetRotation(), .002))) return true;
                Key(EKeys::R);
                View->Tick(Geo, Now, 0.f);
                if (!TestTrue(TEXT("R 只切换接点，保留朝向，不发起施工"),
                    View->Placement.PreferredSlot == (Part.Slot / 4) * 4 + (Part.Slot + (Index ? 1 : 2)) % 4 &&
                    View->Placement.Rotation == (Index ? 6 : 0) &&
                    Reply.Operation == Run->InitialOperation + 1 && State->GetBuildRevision() == Run->InitialRevision + 1))
                    return true;
            }
            if (Run->Step == 7)
            {
                // 在地基上按住左键切到另一构件。旧点击松开时不能提交新预览。
                if (!TestTrue(TEXT("按住左键切换到地基"), PointAtHome(Run->Point, true, nullptr, [&]
                {
                    Key(EKeys::Three);
                    View->Tick(View->GetCachedGeometry(), Now, 0.f);
                }) && View->Part == EPart::Foundation && !View->Placements.Held())) return true;
            }
            if (Run->Step == 4) Key(EKeys::Six);
        }
        else if (Run->Step == 8)
        {
            if (!TestTrue(TEXT("钻机自动瞄准原地基"), !View->bBuilding && View->bCanBrush &&
                View->BrushHit && View->BrushHit->TargetPiece == Run->Floor.Id)) return true;
            if (!TestTrue(TEXT("拆除预览保留原构件、碰撞和版本"), Run->Floor.Body.IsValid() &&
                Run->Floor.Body->IsCollisionEnabled() && Run->Model.IsValid() &&
                State->GetBuildRevision() == Run->InitialRevision + 1 && Reply.Operation == Run->InitialOperation + 1))
                return true;
            if (!Run->bCaptured && FParse::Param(FCommandLine::Get(), TEXT("HomeScreenshots")))
            {
                Run->bCaptured = true;
                CaptureHome(TEXT("NetworkDismantlePreview"));
                return false;
            }
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            if (!TestTrue(TEXT("点击局部切削地基"), PointAtHome(Run->Point, true))) return true;
        }
        else if (Run->Step == 9)
        {
            if (State->GetBuildRevision() < Run->InitialRevision + 2) return false;
            if (!TestTrue(TEXT("钻机走工具请求，地基保留未命中部分并重建碰撞"), Parts.Num() == Run->InitialCount + 1 &&
                Parts.Last().Id == Run->Floor.Id && Parts.Last().Fixed() && Parts.Last().Body.IsValid() &&
                Parts.Last().Drill.Edited() && Parts.Last().Drill.Remaining > 0.f &&
                !Run->Floor.Body.IsValid() && !Run->Model.IsValid() && !View->bDrillHeld)) return true;
        }
        else if (Run->Step <= 13)
        {
            const bool bCut = Run->Step == 10 || Run->Step == 12;
            const auto Rotate = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
            using namespace GH::ChartStyle;
            if (!TestTrue(bCut ? TEXT("开洞显示形状切换") : TEXT("补墙隐藏形状切换"),
                Rotate && Rotate->GetVisibility().IsVisible() == bCut &&
                View->ActionMode == (bCut ? EGHBuildAction::Cut : EGHBuildAction::Patch) &&
                (!Preview || !Preview->IsVisible()) && Reply.Operation == Run->InitialOperation + 1 &&
                State->GetBuildRevision() == Run->InitialRevision + 2)) return true;
            if (Run->Step == 10)
            {
                const auto Door = FindWidget(View.ToSharedRef(), TEXT("Door"));
                if (!TestTrue(TEXT("默认门洞，能点选方窗"), Door &&
                    Door->GetForegroundColor().GetSpecifiedColor().Equals(Ink) && ClickButton(TEXT("Window"))))
                    return true;
            }
            else if (Run->Step == 12)
            {
                const auto Window = FindWidget(View.ToSharedRef(), TEXT("Window"));
                if (!TestTrue(TEXT("重新选择开洞保留方窗"), Window &&
                    Window->GetForegroundColor().GetSpecifiedColor().Equals(Ink))) return true;
            }
        }
        else if (Run->Step <= 17)
        {
            using namespace GH::ChartStyle;
            const EGHBuildAction GridModes[] = {EGHBuildAction::Line,EGHBuildAction::Fill,EGHBuildAction::Erase,EGHBuildAction::Line};
            const auto Rotate = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
            if (!TestTrue(TEXT("墙格切换，R 循环至框擦时使用删除色"), Rotate && Rotate->IsEnabled() &&
                View->ActionMode == GridModes[Run->Step - 14] &&
                Rotate->GetForegroundColor().GetSpecifiedColor().Equals(Run->Step == 16 ? Gold : Cyan) &&
                (!Preview || !Preview->IsVisible()) && Reply.Operation == Run->InitialOperation + 1 &&
                State->GetBuildRevision() == Run->InitialRevision + 2)) return true;
            if (Run->Step == 14)
            {
                if (!TestTrue(TEXT("点击 R 切换到框填"), ClickButton(TEXT("RotateBuild")))) return true;
            }
            else if (Run->Step < 17) Key(EKeys::R);
        }
        else if (Run->Step == 18)
        {
            const auto Rotate = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
            if (!TestTrue(TEXT("爆破选中，空场不产生预览或请求"), Rotate && !Rotate->GetVisibility().IsVisible() &&
                View->ActionMode == EGHBuildAction::Blast &&
                (!Preview || !Preview->IsVisible()) && Reply.Operation == Run->InitialOperation + 1 &&
                State->GetBuildRevision() == Run->InitialRevision + 2)) return true;
            Key(EKeys::T);
        }
        else if (Run->Step == 19)
        {
            const auto Reel = FindWidget(View.ToSharedRef(), TEXT("RotateBuild"));
            const auto Release = FindWidget(View.ToSharedRef(), TEXT("ReleaseWinch"));
            if (!TestTrue(TEXT("绞盘选中，空场不能收绳和解除"), Reel && Release &&
                View->ActionMode == EGHBuildAction::Winch &&
                !Reel->IsEnabled() && !Release->IsEnabled() && Release->GetCachedGeometry().GetLocalSize().X > 0 &&
                Reply.Operation == Run->InitialOperation + 1)) return true;
            Key(EKeys::G);
        }
        else if (Run->Step == 20)
        {
            const auto Place = FindWidget(View.ToSharedRef(), TEXT("BlockPlace"));
            if (!TestTrue(TEXT("G 打开积木栏，默认单格放置"), Place &&
                Place->GetCachedGeometry().GetLocalSize().X > 0 &&
                Place->GetForegroundColor().GetSpecifiedColor().Equals(GH::ChartStyle::Ink))) return true;
            Key(EKeys::C);
            Key(EKeys::R);
        }
        else if (Run->Step == 21)
        {
            const auto Line = FindWidget(View.ToSharedRef(), TEXT("BlockLine"));
            if (!TestTrue(TEXT("切换积木工具和材料"), Line &&
                Line->GetForegroundColor().GetSpecifiedColor().Equals(GH::ChartStyle::Ink) &&
                ClickButton(TEXT("BlockMaterial")) && ClickButton(TEXT("BlockRepair")))) return true;
        }
        else if (Run->Step == 22)
        {
            const auto Repair = FindWidget(View.ToSharedRef(), TEXT("BlockRepair"));
            if (!TestTrue(TEXT("选中修复，空场不产生请求"), Repair &&
                Repair->GetForegroundColor().GetSpecifiedColor().Equals(GH::ChartStyle::Ink) &&
                Reply.Operation == Run->InitialOperation + 1 && ClickButton(TEXT("BackToParts")))) return true;
            auto& Slate = FSlateApplication::Get();
            const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
            if (!TestTrue(TEXT("找到转镜窗口"), Window.IsValid())) return true;
            const auto& Geo = View->GetCachedGeometry();
            const FVector2D Point = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
            auto Path = Slate.LocateWindowUnderMouse(Point, {Window.ToSharedRef()});
            const auto Left = EKeys::LeftMouseButton, Right = EKeys::RightMouseButton;
            const auto Mouse = [&](FKey Button, TSet<FKey> Held)
            {
                return FPointerEvent(FSlateApplication::CursorPointerIndex, Point, Point, Held, Button, 0, {});
            };
            Slate.RoutePointerDownEvent(Path, Mouse(Right, {Right}));
            TestTrue(TEXT("按住右键临时转镜并捕获鼠标"), View->PointerState.IsOrbiting() && View->HasMouseCapture());
            Slate.RoutePointerDownEvent(Path, Mouse(Left, {Left, Right}));
            Slate.RoutePointerUpEvent(Path, Mouse(Left, {Right}));
            TestTrue(TEXT("转镜期间单击左键不归还捕获、不施工"), View->PointerState.IsOrbiting() &&
                View->HasMouseCapture() && !View->Placements.Held() && Reply.Operation == Run->InitialOperation + 1);
            Slate.RoutePointerUpEvent(Path, Mouse(Right, {}));
            if (!TestTrue(TEXT("松开右键才结束转镜"), !View->PointerState.IsOrbiting() && !View->HasMouseCapture())) return true;
        }
        else if (Run->Step == 23)
        {
            TestTrue(TEXT("右键转镜后保留构件工具"), !View->IsMouseLook() &&
                View->bBuilding && Pawn->HeldItem() == EGHHeldItem::Empty && !FindWidget(View.ToSharedRef(),"Dig"));
            Key(EKeys::Seven);
            TestTrue(TEXT("主动换钻机后隐藏预览，其他构件未提交"), !View->bBuilding && !View->BuildPreview &&
                Parts.Num() == Run->InitialCount + 1 && State->GetBuildRevision() == Run->InitialRevision + 2);
            Key(EKeys::P);
            Key(EKeys::Three);
        }
        else if (Run->Step == 24)
        {
            if (!TestTrue(TEXT("环视时按 3 直接预览地基，未提交施工"), View->IsMouseLook() &&
                View->bBuilding && !View->bBagOpen && View->Part == EPart::Foundation &&
                Reply.Operation == Run->InitialOperation + 1 && State->GetBuildRevision() == Run->InitialRevision + 2)) return true;
            View->Elevation = -20.;
        }
        else if (Run->Step == 25)
        {
            if (!View->BuildPreview)
            {
                View->RotateView(FVector2D(36,0));
                Run->Next = Now + .15;
                return false;
            }
            Run->LockedFloor = View->BuildPreview->ExpectedFloor;
            // 传入偏离中心的鼠标位置，确认锁定模式按准星而非桌面光标放置。
            if (!TestTrue(TEXT("锁定时左键按中心准星放置"),View->IsMouseLook() &&
                View->PreviewPoint.Equals(View->AimPoint(),1.) && PointAtHome({.29,.68},true))) return true;
        }
        else if (Run->Step == 26)
        {
            if (Reply.Operation < Run->InitialOperation + 2 || State->GetBuildRevision() < Run->InitialRevision + 3) return false;
            if (!TestTrue(TEXT("锁定时服务端落点与中心预览一致"), Reply.Result == EPlacement::Ready && View->IsMouseLook() &&
                Parts.Last().Floor.GetLocation().Equals(Run->LockedFloor,1.))) return true;
            Key(EKeys::Six);
        }
        else if (Run->Step == 27)
        {
            if (!View->BuildPreview && Run->SlotSearch++ < 3)
            {
                Key(EKeys::R);
                Run->Next = Now + .15;
                return false;
            }
            if (!TestTrue(TEXT("在新地基上点击立柱"), View->BuildPreview && View->BuildPreview->Kind == uint8(EPart::Post) &&
                PointAtHome({.5,.5}, true))) return true;
        }
        else if (Run->Step == 28)
        {
            if (Reply.Operation < Run->InitialOperation + 3 || State->GetBuildRevision() < Run->InitialRevision + 4) return false;
            if (!TestTrue(TEXT("立柱已复制"), Reply.Result == EPlacement::Ready && Parts.Last().Kind == EPart::Post &&
                Parts.Last().Id == Reply.PieceId && Parts.Last().Body.IsValid())) return true;
            Key(EKeys::P);
            Key(EKeys::Y);
        }
        else
        {
            const int32 Hits = FMath::Min(2, Run->Step - 29);
            const int32 Changes = 4 + Hits;
            if (Reply.Operation < Run->InitialOperation + Changes - 1 || State->GetBuildRevision() < Run->InitialRevision + Changes)
                return false;
            const auto& Post = Parts.Last();
            if (!TestTrue(TEXT("切换和无效点击不发请求，只有 B 受损，立柱仍固定"),
                View->ActionMode == EGHBuildAction::StrikeJoint && Reply.Operation == Run->InitialOperation + Changes - 1 &&
                State->GetBuildRevision() == Run->InitialRevision + Changes && Reply.Result == EPlacement::Ready &&
                (!Hits || Reply.Action == EGHBuildAction::StrikeJoint) && Post.Id == Reply.PieceId && Post.Fixed() &&
                Post.JointDamage(0) == 0 && Post.JointDamage(1) == Hits * 50)) return true;
            // 按实际柱身投影路由鼠标。换接头只应移动无碰撞标记，不改变瞄准的立柱。
            const auto AimJoint = [&](uint8 Index)
            {
                for (double Height : {0., -80., 80.})
                {
                    FVector2D Pixel;
                    if (!PC->ProjectWorldLocationToScreen(Post.Pose().TransformPosition(FVector(0,0,Height)), Pixel) ||
                        !PointAtHome(Pixel / Size, false)) continue;
                    View->Tick(View->GetCachedGeometry(), Now, 0.f);
                    if (!Preview || !Preview->IsVisible()) continue;
                    Run->Point = Pixel / Size;
                    const auto Local = Post.Pose().InverseTransformPosition(Preview->GetComponentLocation());
                    const int32 Health = JointHealth - Post.JointDamage(Index);
                    const auto& Pick = View->BuildPreview;
                    return !Preview->IsCollisionEnabled() && FMath::IsNearlyEqual(Local.X, Index ? PostJointOffset : -PostJointOffset, .1) &&
                        FMath::IsNearlyZero(Local.Y, .1) && FMath::Abs(Local.Z + Post.Extent().Z) < 16. &&
                        View->BrushHint.ToString().Contains(FString::Printf(TEXT("%d/%d"), Health, int32(JointHealth))) &&
                        (Health ? Pick && Pick->JointIndex == Index && Pick->TargetId == Post.Id && Pick->LowerId == Post.FloorId :
                            !Pick && View->BrushHint.ToString().Contains(PlacementMessage(EPlacement::BrokenJoint).ToString()));
                }
                return false;
            };
            if (!Hits)
            {
                if (!TestTrue(TEXT("Y 进入柱脚模式并预览 A"), AimJoint(0))) return true;
                Key(EKeys::R);
                if (!TestTrue(TEXT("R 切到 B"), !View->BuildPreview && AimJoint(1))) return true;
                View->OnMouseWheel(View->GetCachedGeometry(), FPointerEvent(0, FVector2D::ZeroVector,
                    FVector2D::ZeroVector, TSet<FKey>{}, EKeys::MouseWheelAxis, -1.f, FModifierKeysState()));
                if (!TestTrue(TEXT("滚轮切回 A，点击按钮切到 B"), AimJoint(0) && ClickButton(TEXT("RotateBuild")))) return true;
            }
            if (Run->Step == 32)
            {
                if (!TestTrue(TEXT("已断接头不再提交，A 仍可预览"), AimJoint(0))) return true;
                UE_LOG(LogTemp, Display, TEXT("NetworkBuildingInput keys=B,1-8,R,Y cursor=1 locked=1 dismantled=1 joint=B rev=%d"),
                    State->GetBuildRevision());
                return true;
            }
            if (!TestTrue(TEXT("核对 B 的耐久并单击"), AimJoint(1) && PointAtHome(Run->Point, true))) return true;
            if (Hits == 2) Key(EKeys::R);
        }
        ++Run->Step;
        Run->Next = Now + .25;
        return false;
    }));
    return true;
}

// 按住左键跨过服务器回执，静止时不加盖。主动移向第二处时才发第二笔请求。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHContinuousPlacementTest, "GalaxyHaven.Network.ContinuousPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHContinuousPlacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    // 固定时钟分别送入回执与场景版本，避免靠真实网络制造特定乱序。
    {
        FGHBuildRequest First;
        First.Kind = uint8(EPart::Foundation);
        First.Revision = 3;
        First.Aim = FVector::ForwardVector;
        FGHBuildRequest Next = First;
        Next.Aim = FVector::RightVector;
        Next.Hit.X = 100.;
        TestTrue(TEXT("初次确认允许同一吸附槽内移动"), FPlacementSequence::SamePlacement(First, Next));
        ++Next.InventoryRevision;
        TestFalse(TEXT("库存版本变化需重新确认"), FPlacementSequence::SamePlacement(First, Next));
        ++Next.Revision;
        FPlacementSequence Sequence;
        FGHBuildReply Reply;
        Reply.Operation = 7;
        Reply.Result = EPlacement::Ready;
        Reply.Revision = 4;
        const auto Begin = [&] { Sequence.Await(7, 15.); Sequence.Hold(First, 11.); };
        Begin();
        Sequence.Poll(Reply, 3, 10.);
        TestTrue(TEXT("回执先到仍等场景"), Sequence.Pending() == 7 && !Sequence.Ready(Reply, Next, 11.));
        Sequence.Poll(Reply, 4, 10.);
        TestTrue(TEXT("场景追平仍须等待间隔"), !Sequence.Pending() && !Sequence.Ready(Reply, Next, 10.99));
        TestTrue(TEXT("到达间隔边界，旧预览仍不可用"), !Sequence.Ready(Reply, First, 11.) && Sequence.Ready(Reply, Next, 11.));
        TestFalse(TEXT("只变版本不能在原槽连放"), Sequence.Moved(Next, 100.));
        Next.ExpectedFloor.X = 200.;
        Next.Aim = First.Aim;
        TestFalse(TEXT("准星静止，命中新构件也不连放"), Sequence.Moved(Next, 100.));
        Next.Aim = FVector::RightVector;
        TestTrue(TEXT("地基移动恰好达到阈值才连放"), !Sequence.Moved(Next, 101.) && Sequence.Moved(Next, 100.));
        Begin();
        --Reply.Operation;
        Sequence.Poll(Reply, 4, 11.);
        TestTrue(TEXT("场景先到，旧操作回执不解锁"), Sequence.Pending() == 7 && !Sequence.Ready(Reply, Next, 11.));
        ++Reply.Operation;
        Sequence.Poll(Reply, 4, 15.);
        TestTrue(TEXT("截止时收到匹配回执仍可续放"), Sequence.Ready(Reply, Next, 15.));
        ++Reply.Operation;
        TestTrue(TEXT("更新的回执终止上一操作连放"), !Sequence.Ready(Reply, Next, 15.) && !Sequence.Held());
        --Reply.Operation;
        Begin();
        Sequence.Release();
        TestTrue(TEXT("松手或切换工具只结束连放，仍等原回执"), !Sequence.Held() && Sequence.Pending() == 7);
        Sequence.Poll(Reply, 4, 11.);
        TestTrue(TEXT("松手后到达的回执不能续放"), !Sequence.Pending() && !Sequence.Ready(Reply, Next, 11.));
        Begin();
        Reply.Result = EPlacement::Stale;
        Sequence.Poll(Reply, 3, 11.);
        TestTrue(TEXT("拒绝结束本轮连放"), !Sequence.Ready(Reply, Next, 11.) && !Sequence.Held() && !Sequence.Pending());
        Begin();
        Reply.Result = EPlacement::Ready;
        Sequence.Poll(Reply, 3, 15.);
        TestTrue(TEXT("场景等待超时结束本轮连放"), !Sequence.Held() && !Sequence.Pending());
        Sequence.Await(8, 20.);
        Sequence.Finish(7);
        TestTrue(TEXT("旧蓝图操作结束不清除新请求"), Sequence.Pending() == 8 && Sequence.Deadline() == 20.);
    }
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Pressed = 0;
        int32 Step = 0;
        int32 InventoryRevision = 0;
        TArray<int32> Materials;
        FVector2D Point = FVector2D::ZeroVector;
        FPiece Floor;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Start > 45)
        {
            AddError(FString::Printf(TEXT("按住连放超时，步骤 %d"), Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto View = PlanetView();
        if (!Pawn || !State || World->GetNetMode() != NM_Client || !View || !View->HasKeyboardFocus() ||
            !Pawn->GetCharacterMovement()->IsMovingOnGround() || !State->IsBuildingReady()) return false;
        const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !Bag->GetSnapshot().Revision) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Geo = View->GetCachedGeometry();
        const auto Left = EKeys::LeftMouseButton;
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        const auto Press = [&](bool bDown)
        {
            auto& Slate = FSlateApplication::Get();
            const auto P = Geo.LocalToAbsolute(Run->Point * FVector2D(Geo.GetLocalSize()));
            const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
            auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
            const FPointerEvent Event(FSlateApplication::CursorPointerIndex, P, P,
                bDown ? TSet<FKey>{Left} : TSet<FKey>{}, Left, 0, FModifierKeysState());
            if (bDown) Slate.RoutePointerDownEvent(Path,Event);
            else Slate.RoutePointerUpEvent(Path,Event);
        };
        if (!Run->Step)
        {
            if (!View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::B);
            ++Run->Step;
            return false;
        }
        if (Run->Step == 1)
        {
            if (!UsePackItem("Foundation")) return false;
            if (!TestTrue(TEXT("可用鼠标选择地基并恢复中心准星"),View->IsMouseLook())) return true;
            Key(EKeys::P);
            const FModifierKeysState Shift(true,false,false,false,false,false,false,false,false);
            View->OnMouseWheel(Geo, FPointerEvent(0, FVector2D::ZeroVector, FVector2D::ZeroVector,
                TSet<FKey>{}, EKeys::MouseScrollUp, 1, Shift));
            ++Run->Step;
            return false;
        }
        const auto& Reply = Pawn->GetBuildReply();
        if (Run->Step == 3)
        {
            SendWalkKey(EKeys::LeftAlt,true);
            // 离屏窗口也会收到桌面合成的悬停事件。整个按住阶段保持测试指针不动。
            if (!TestTrue(TEXT("保持准星在首次按下位置"),PointAtHome(Run->Point,false))) return true;
            if (State->GetBuildRevision() < 1 || Now < Run->Pressed + .65) return false;
            if (!TestTrue(TEXT("原地按住一轮只放一块，高度与 Shift + 滚轮预览一致"),
                Reply.Operation == 1 && State->GetHomePieces().Num() == 1 &&
                State->GetHomePieces()[0].Floor.Equals(Run->Floor.Floor,.01))) return true;
        }
        if (Run->Step <= 3)
        {
            FVector2D Size;
            GEngine->GameViewport->GetViewportSize(Size);
            for (double X : {.68,.32,.58,.42,.76,.24,.5,.84,.16})
            for (int32 I = 0; I < 26; ++I)
            {
                const FVector2D Point(X,.32 + I * .016);
                FVector Eye, Aim;
                FGHBuildRequest Request;
                FPiece Plan;
                if (!PC->DeprojectScreenPositionToWorld(Point.X*Size.X,Point.Y*Size.Y,Eye,Aim) ||
                    Pawn->PreviewBuild(Eye,Aim,EPart::Foundation,0,Plan,Request,false,1) != EPlacement::Ready ||
                    (Run->Step == 3 && FMath::Abs(X - Run->Point.X) < .15) || !PointAtHome(Point,false)) continue;
                Run->Point = Point;
                Run->Floor = Plan;
                View->Tick(Geo, Now, 0.f);
                if (Run->Step == 2)
                {
                    Run->InventoryRevision = Stock.Revision;
                    Run->Materials = Stock.Bag;
                    Press(true);
                    Run->Pressed = Now;
                }
                ++Run->Step;
                return false;
            }
            AddError(FString::Printf(TEXT("找不到第 %d 块地基位置"), Run->Step - 1));
            return true;
        }
        if (State->GetBuildRevision() < 2 || Reply.Operation < 2) return false;
        Press(false);
        SendWalkKey(EKeys::LeftAlt,false);
        TestTrue(TEXT("移动准星后只放第二块，基础构件不扣料"), Reply.Operation == 2 && !Reply.bReplay &&
            Reply.Result == EPlacement::Ready && Reply.Revision == 2 && State->GetBuildRevision() == 2 &&
            State->GetHomePieces().Num() == 2 && State->GetHomePieces()[1].Floor.Equals(Run->Floor.Floor,.01) &&
            Stock.Revision == Run->InventoryRevision && Stock.Bag == Run->Materials);
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFieldPackTest, "GalaxyHaven.Network.FieldPack",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHFieldPackTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        FVector2D Target = FVector2D::ZeroVector;
        FPiece Floor;
        int32 Revision = 0;
        int32 Material = 0;
        int32 Heading = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Begin > 35)
        {
            AddError(FString::Printf(TEXT("背包拖放超时，步骤 %d"),Run->Step));
            return true;
        }
        if (Run->Next > Now || FScreenshotRequest::IsScreenshotRequested()) return false;
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = PlanetView();
        if (!Pawn || !State || !Bag || !View || !View->HasKeyboardFocus() || !State->IsBuildingReady() ||
            !Pawn->GetCharacterMovement()->IsMovingOnGround() || !Bag->GetSnapshot().Revision) return false;
        const auto& Stock = Bag->GetSnapshot();
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Remote : TActorRange<AGHPlanetCharacter>(World))
            if (Remote->GetLocalRole() == ROLE_SimulatedProxy) Other = Remote;
        if (!Other || !Other->GetPlayerState() || !Pawn->GetPlayerState()) return false;
        const auto HasAllMaterials = [&]
        {
            uint32 Mask = 0;
            for (const auto& Piece : State->GetHomePieces())
                if (Piece.Fixed() && Piece.Kind == EPart::Block)
                    for (int32 I = 0; I < Piece.Cells.Num(); I += 2)
                        Mask |= 1u << Block::MatAt(Piece.Cells,I);
            return Mask == 0b11110;
        };
        if (Pawn->GetPlayerState()->GetPlayerId() > Other->GetPlayerState()->GetPlayerId())
        {
            if (State->GetBuildRevision() < 5 || State->GetTerrainRevision() <= 0 ||
                Other->HeldItem() != EGHHeldItem::BlockGun) return false;
            float Phase;
            FVector Aim;
            if (!Other->Hands().GetUse(Phase,Aim)) return false;
            UE_LOG(LogTemp,Display,TEXT("RemoteGun phase=%.2f target=%s"),Phase,*Aim.ToString());
            const auto* Gun = Other->FindComponentByTag<UDynamicMeshComponent>(TEXT("HandTool"));
            TestTrue(TEXT("旁观端收到手持枪模型，不影响射线或碰撞"), Gun && Gun->IsVisible() &&
                Gun->GetAttachParent() == Other->GetMesh() && !Gun->IsCollisionEnabled());
            TestTrue(TEXT("旁观端收到四种积木和回填，私人库存不变"),HasAllMaterials() && Stock.Revision == 1);
            return true;
        }
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        const auto& Geo = View->GetCachedGeometry();
        FVector2D Size;
        GEngine->GameViewport->GetViewportSize(Size);
        // 从物品格路由到场景。拖动时背包会收起，松开和取消都必须由捕获的地表视图处理。
        const auto Drag = [&](FName Tag, FVector2D Target, bool bCancel = false)
        {
            const auto Tile = FindWidget(View.ToSharedRef(),Tag);
            if (!Tile || !Window) return false;
            const auto& TileGeo = Tile->GetCachedGeometry();
            const auto A = TileGeo.LocalToAbsolute(TileGeo.GetLocalSize() * .5f);
            const auto B = Geo.LocalToAbsolute(Target * FVector2D(Geo.GetLocalSize()));
            auto From = Slate.LocateWindowUnderMouse(A,{Window.ToSharedRef()});
            if (!From.ContainsWidget(Tile.Get())) return false;
            const uint32 Cursor = FSlateApplication::CursorPointerIndex;
            const auto Left = EKeys::LeftMouseButton;
            const auto Right = EKeys::RightMouseButton;
            Slate.RoutePointerDownEvent(From,FPointerEvent(Cursor,A,A,{Left},Left,0,FModifierKeysState()));
            // 先移出竖向背包，再指向包含原窗口区域的任意世界点。
            const auto Exit = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize()) * FVector2D(.04,.54));
            auto Outside = Slate.LocateWindowUnderMouse(Exit,{Window.ToSharedRef()});
            Slate.RoutePointerMoveEvent(Outside,FPointerEvent(Cursor,Exit,A,{Left},EKeys::Invalid,0,FModifierKeysState()),false);
            auto To = Slate.LocateWindowUnderMouse(B,{Window.ToSharedRef()});
            Slate.RoutePointerMoveEvent(To,FPointerEvent(Cursor,B,Exit,{Left},EKeys::Invalid,0,FModifierKeysState()),false);
            if (!TestTrue(TEXT("拖出时隐藏背包并捕获指针"), View->bPulling && View->HasMouseCapture())) return false;
            View->Tick(Geo,Now,0);
            if (Run->Step == 6 && Tag == TEXT("Foundation") && View->BuildPreview)
                ++View->BuildPreview->Turns;
            if (bCancel)
            {
                if (!TestTrue(TEXT("取消前能看到有效的地基预览"),View->BuildPreview.IsSet())) return false;
                // 同帧隐藏的背包仍可能留在命中网格中。和真实鼠标按下一样，交给捕获者。
                Slate.ProcessMouseButtonDownEvent(nullptr,FPointerEvent(Cursor,B,B,{Left,Right},Right,0,FModifierKeysState()));
                Slate.ProcessMouseButtonUpEvent(FPointerEvent(Cursor,B,B,{Left},Right,0,FModifierKeysState()));
            }
            Slate.RoutePointerUpEvent(To,FPointerEvent(Cursor,B,B,{},Left,0,FModifierKeysState()));
            return !View->bPulling && !View->PressedEntry && !View->HasMouseCapture();
        };

        const uint8 Materials[] = {Block::Wood,Block::Stone,Block::Iron,Block::Copper};
        const uint8 Items[] = {GH::Inventory::Wood,GH::Inventory::Stone,GH::Inventory::IronOre,GH::Inventory::CopperOre};
        if (Run->Step == 0)
        {
            if (!TestTrue(TEXT("需要空场满材料测试服"),Stock.bFreeTerrain && !State->GetBuildRevision())) return true;
            if (View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::Tab);
        }
        else if (Run->Step == 1)
        {
            if (View->bBagOpen)
            {
                if (!EquipAndClosePack("PackTunnel")) return false;
                if (!TestTrue(TEXT("从背包拿出钻机"),Pawn->HeldItem() == EGHHeldItem::Drill)) return true;
                Run->Next = Now + .2;
                return false;
            }
            for (double X : {.68,.32,.58,.42,.76,.24,.5,.84,.16})
            {
                for (int32 I = 0; I < 26; ++I)
                {
                    const FVector2D P(X,.32 + I * .016);
                    FVector Eye,Aim;
                    FGHBuildRequest Request;
                    if (PC->DeprojectScreenPositionToWorld(P.X*Size.X,P.Y*Size.Y,Eye,Aim) &&
                        Pawn->PreviewBuild(Eye,Aim,EPart::Foundation,0,Run->Floor,Request) == EPlacement::Ready &&
                        Run->Floor.Floor.InverseTransformPosition(Eye).Z > 80 &&
                        Run->Floor.Floor.InverseTransformPosition(Pawn->GetActorLocation() + Pawn->GetActorUpVector()*50).Z > 25 &&
                        PointAtHome(P,false))
                    {
                        Run->Target = P;
                        break;
                    }
                }
                if (!Run->Target.IsZero()) break;
            }
            // 第二个玩家的落点可能占住首个视角下的缓坡。转动镜头寻找能从上方看见地基的空地。
            if (Run->Target.IsZero() && Run->Heading < 12)
            {
                View->RotateView(FVector2D(UE_PI / (.006 * 6), Run->Heading++ == 0 ? 48 : 0));
                Run->Next = Now + .15;
                return false;
            }
            if (!TestFalse(TEXT("找到可见且无其他玩家的地基位置"), Run->Target.IsZero())) return true;
            View->Tick(Geo,Now,0);
            if (!TestTrue(TEXT("地形显示可开挖中心"),View->BrushHit && View->bCanBrush)) return true;
            CaptureHome(TEXT("FieldPackDig"));
        }
        else if (Run->Step == 2) Key(EKeys::Tab);
        else if (Run->Step == 3)
        {
            if (!TestTrue(TEXT("Tab 打开背包并选中石材"), View->bBagOpen && ClickButton(TEXT("PackResource2")))) return true;
        }
        else if (Run->Step == 4) CaptureHome(TEXT("FieldPackUI"));
        else if (Run->Step == 5)
        {
            if (!TestTrue(TEXT("右键取消有效落点，回到背包"),Drag("Foundation",Run->Target,true) &&
                View->bBagOpen && !View->BuildPreview)) return true;
        }
        else if (Run->Step == 6)
        {
            if (!TestTrue(TEXT("松开时朝向与预览不同，返回背包且无提交"), Drag("Foundation",Run->Target) &&
                View->bBagOpen && !View->Placements.Pending() && !View->PackNotice().IsEmpty())) return true;
            if (!TestTrue(TEXT("空场无法直接放墙并显示原因"),Drag("Wall",Run->Target) &&
                View->bBagOpen && !View->PackNotice().IsEmpty())) return true;
        }
        else if (Run->Step == 7)
        {
            if (!TestTrue(TEXT("取消与非法松开无扣料无提交"),Stock.Revision == 1 && !Pawn->GetBuildReply().Operation &&
                !State->GetBuildRevision())) return true;
            if (!TestTrue(TEXT("松开地基后退出背包并保留光标"),Drag("Foundation",Run->Target) &&
                !View->bBagOpen && View->bBuilding)) return true;
        }
        else if (Run->Step == 8)
        {
            if (!State->GetBuildRevision() || !Pawn->GetBuildReply().Operation) return false;
            if (!TestTrue(TEXT("地基只放一块，位置与松开点相同"), State->GetHomePieces().Num() == 1 &&
                State->GetHomePieces()[0].Floor.Equals(Run->Floor.Floor,.01))) return true;
            Key(EKeys::Tab);
        }
        else if (Run->Step == 9)
        {
            // 地基可能部分埋在坡面里，取一个可见且可施工的格心，避开格线。
            FVector2D Pixel;
            bool bReady = false;
            EPlacement Result = EPlacement::Miss;
            for (int32 I = 0; I < 100 && !bReady; ++I)
            {
                const FVector Cell((I%10)*20-90,(I/10)*20-90,0);
                FVector Eye, Aim;
                FPiece Plan;
                FGHBuildRequest Request;
                if (!PC->ProjectWorldLocationToScreen(Run->Floor.Floor.TransformPosition(Cell),Pixel) ||
                    !PC->DeprojectScreenPositionToWorld(Pixel.X,Pixel.Y,Eye,Aim)) continue;
                Result = Pawn->PreviewBlock(Eye,Aim,Aim,Block::ETool::Place,Materials[Run->Material],Plan,Request);
                bReady = Result == EPlacement::Ready;
            }
            const FName Tag(*FString::Printf(TEXT("PackResource%d"),Items[Run->Material]));
            if (!bReady || !Drag(Tag,Pixel/Size) || View->bBagOpen)
            {
                AddError(FString::Printf(TEXT("拖动 %s 失败，预览 %d，提示 %s"),*Tag.ToString(),int32(Result),*View->PackNotice().ToString()));
                return true;
            }
        }
        else if (Run->Step == 10)
        {
            const int32 Expected = Run->Material + 2;
            if (State->GetBuildRevision() < Expected || Stock.Revision < Expected) return false;
            const uint8 Item = Items[Run->Material];
            if (!TestTrue(TEXT("对应材料只扣一份"),Stock.Revision == Expected &&
                Stock.Quantity(Item) == GH::Inventory::Resources[Item].Capacity - 1)) return true;
            Run->Revision = State->GetTerrainRevision();
            Key(EKeys::Tab);
            if (++Run->Material < UE_ARRAY_COUNT(Materials)) Run->Step = 8;
        }
        else if (Run->Step == 11)
        {
            bool bReady = false;
            for (int32 I = 0; I < 80 && !bReady; ++I)
            {
                const FVector2D P(.14 + .08 * (I % 10), .38 + .055 * (I / 10));
                FVector Eye,Aim;
                FHitResult Hit;
                if (PC->DeprojectScreenPositionToWorld(P.X*Size.X,P.Y*Size.Y,Eye,Aim) &&
                    Pawn->TraceBrush(GH::Planet::ETool::Fill,Eye,Aim,Hit) == GH::Planet::EBrushResult::Ready)
                {
                    bReady = Drag("PackResource1",P) && !View->bBagOpen && View->LastClick.Equals(Hit.ImpactPoint,1.);
                    break;
                }
            }
            if (!TestTrue(TEXT("泥土松开点与填充命中一致"),bReady)) return true;
        }
        else if (Run->Step == 12)
        {
            if (State->GetTerrainRevision() <= Run->Revision) return false;
            if (!TestTrue(TEXT("拖土自动换铲，回填不扣料，地基和四种积木各建一次"),Stock.Revision == 5 &&
                Pawn->HeldItem() == EGHHeldItem::Shovel && Pawn->GetBuildReply().Operation == 5 &&
                !View->bBuilding && HasAllMaterials())) return true;
            Run->Revision = State->GetTerrainRevision();
            Key(EKeys::Tab);
        }
        else if (Run->Step == 13)
        {
            if (!EquipAndClosePack("PackGun")) return false;
            if (!TestTrue(TEXT("换枪不进入建造模式"),View->IsShooting())) return true;
            Key(EKeys::R);
            TestTrue(TEXT("试射枪切到炮击"), View->bShell && !View->BuildPreview);
            Key(EKeys::R);
            TestFalse(TEXT("返回单发"), View->bShell);
        }
        else if (Run->Step == 14)
        {
            // 按复制回来的格心投影到屏幕，从真正的左键路径试射，不直接构造射击请求。
            for (const auto& Piece : State->GetHomePieces())
            {
                if (!Piece.Fixed() || Piece.Kind != EPart::Block) continue;
                for (int32 I = 0; I < Piece.Cells.Num(); I += 2)
                {
                    const auto Cell = Block::Coord(Block::KeyAt(Piece.Cells,I));
                    FVector2D Pixel;
                    if (!PC->ProjectWorldLocationToScreen(Piece.Floor.TransformPosition(Block::Center(Cell)),Pixel) ||
                        !PointAtHome(Pixel/Size,false)) continue;
                    View->Tick(Geo,Now,0);
                    if (!View->BuildPreview || View->BuildPreview->BlockTool != uint8(Block::ETool::Shoot)) continue;
                    // 模拟移动与点击落在同一帧，不能依赖 Tick 预先为本次点击生成射线。
                    View->BuildPreview.Reset();
                    if (!TestTrue(TEXT("试射枪左键即时取点，只提交积木射击"),
                        !View->BrushHit && PointAtHome(Pixel/Size,true) && View->PendingShot == 6)) return true;
                    ++Run->Step;
                    return false;
                }
            }
            AddError(TEXT("未找到可供试射的积木"));
            return true;
        }
        else
        {
            const auto& Reply = Pawn->GetBuildReply();
            if (Reply.Operation < 6) return false;
            TestTrue(TEXT("专服确认试射，没有填土或扣建造材料"),
                Reply.Operation == 6 && Reply.Result == EPlacement::Ready && Stock.Revision == 5 &&
                State->GetTerrainRevision() == Run->Revision);
            return true;
        }
        // 两个客户端的自动化发现时间可能不同，预留旁观端加入短动作断言的时间。
        Run->Next = Now + (Run->Step == 0 ? 5. : .16);
        ++Run->Step;
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPackActionsTest, "GalaxyHaven.Network.PackActions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPackActionsTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Next = 0;
        int32 Step = 0;
        FVector2D Title = FVector2D::ZeroVector;
        FVector2D EmptyCell = FVector2D::ZeroVector;
        FVector2D SwordAt = FVector2D::ZeroVector;
        int32 OriginalVersion = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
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
        switch (Run->Step)
        {
        case 0:
            if (View->IsMouseLook()) Key(EKeys::P);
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
            if (Stock.Quantity(0)!=4 || !Bag->NearestItem()) return false;
            TestTrue(TEXT("包裹只带有一份木材"),Bag->NearestItem()->Contents.Count==1);
            Key(EKeys::Tab);
            Key(EKeys::F);
            break;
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
            if (!TestTrue(TEXT("菜单装备长弓后仍可操作背包"),View->bBagOpen && !View->HasMouseCapture())) return true;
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
            if (!TestTrue(TEXT("拖动换剑后背包保持打开并释放鼠标"),View->bBagOpen && !View->HasMouseCapture())) return true;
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
            TestTrue(TEXT("收起后背包仍打开且保留弓剑"),View->bBagOpen && Pawn->HeldItem()==EGHHeldItem::Empty &&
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
            if (!TestTrue(TEXT("持钻机时背包保持打开"),View->bBagOpen && Pawn->HeldItem()==EGHHeldItem::Drill)) return true;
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
                View->bBagOpen && !View->HasMouseCapture())) return true;
            Key(EKeys::K);
            if (!TestTrue(TEXT("快捷键切剑不关包"),View->bBagOpen && Pawn->HeldItem()==EGHHeldItem::Sword)) return true;
            Key(EKeys::Tab);
            TestFalse(TEXT("手动关闭背包"),View->bBagOpen);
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
            return View->bCanBrush && View->BrushHit;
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
        const auto Radius = [&]() { return View->GroundMaterial->K2_GetScalarParameterValue("BrushRadius"); };
        if (Run->Step == 0)
        {
            if (View->IsMouseLook()) Key(EKeys::P);
            if (!TestTrue(TEXT("出生空手，无悬浮地形栏"),Pawn->HeldItem() == EGHHeldItem::Empty &&
                !FindWidget(View.ToSharedRef(),"Dig") && !View->BrushHit)) return true;
        }
        else if (Run->Step == 1)
        {
            FHitResult Hit;
            bool bFound = false;
            for (double Y : {.34,.37,.40,.44,.48,.52,.56})
            {
                Run->Point.Y = Y;
                if (PC->DeprojectScreenPositionToWorld(Size.X*Run->Point.X,Size.Y*Y,Run->Eye,Run->Aim) &&
                    Pawn->TraceBrush(ETool::Dig,Run->Eye,Run->Aim,Hit) == EBrushResult::Ready &&
                    FVector::Dist(Pawn->GetActorLocation(),Hit.ImpactPoint) > 380.) { bFound = true; break; }
            }
            if (!TestTrue(TEXT("可见斜坡空手点击"),bFound && PointAtHome(Run->Point,true))) return true;
            Run->P = Hit.ImpactPoint;
        }
        else if (Run->Step == 2)
        {
            if (!TestTrue(TEXT("空手无施工请求"), !State->GetTerrainRevision() && Pawn->GetBrushFeedback().IsEmpty())) return true;
            Pawn->ServerEditTerrain(uint8(ETool::Dig),Run->Eye,Run->Aim,Run->P,Bag->GetSnapshot().Revision,3);
        }
        else if (Run->Step == 3)
        {
            if (!Pawn->WasBrushRejected()) return false;
            if (!TestTrue(TEXT("专服拒绝空手冒用钻机，地形未变"), !State->GetTerrainRevision())) return true;
            Key(EKeys::Tab);
        }
        else if (Run->Step == 4)
        {
            if (!EquipAndClosePack("PackTunnel")) return false;
            if (!TestTrue(TEXT("从背包拿钻机"),HasModel() &&
                Pawn->GetBrushFeedback().IsEmpty())) return true;
        }
        else if (Run->Step == 5)
        {
            if (!TestTrue(TEXT("钻机默认半径 1.5 米"),Hover(Run->Point) && Radius() == 150)) return true;
            const double Zoom = View->CameraDistance;
            for (int I=0; I<5; ++I) Wheel(1,true);
            if (!TestTrue(TEXT("Shift 滚轮上限 3 米，镜头不动"),Radius() == 300 && Zoom == View->CameraDistance)) return true;
            for (int I=0; I<5; ++I) Wheel(-1,true);
            if (!TestTrue(TEXT("Shift 滚轮下限 1 米"),Radius() == 100)) return true;
            Wheel(1,true);
            Pawn->ServerEditTerrain(uint8(ETool::Dig),Run->Eye,Run->Aim,Run->P,Bag->GetSnapshot().Revision,255);
            View->Elevation = -35;
            Key(EKeys::P);
        }
        else if (Run->Step == 6)
        {
            if (!Pawn->WasBrushRejected()) return false;
            if (!TestTrue(TEXT("专服拒绝越界半径，未修改地形"),!State->GetTerrainRevision())) return true;
            if (!TestTrue(TEXT("锁定时中心准星有高亮"),View->IsMouseLook() && View->bCanBrush && View->BrushHit &&
                View->BrushHit->Pointer.Equals(View->AimPoint(),.5) && Radius() == 150)) return true;
            const double Reach = (View->BrushHit->ImpactPoint - Pawn->GetActorLocation()).Dot(View->Heading);
            if (Run->NearReach == 0.)
            {
                // 对同一片坡地、相同俯角做对照，比较原肩高射线与施工镜头的实际命中。
                const FVector Up = -Pawn->GetCharacterMovement()->GetGravityDirection();
                const FVector Aim = View->BrushHit->Aim;
                if (!FMath::IsNearlyEqual(-Aim.Dot(Up),FMath::Sin(FMath::DegreesToRadians(35.)),.005)) return false;
                const FVector Shoulder = Pawn->GetActorLocation() + Up*25. + Up.Cross(View->Heading)*50.;
                FHitResult Plain;
                if (!TestTrue(TEXT("原肩高视线命中地面"),
                    Pawn->TraceBrush(ETool::Dig,Shoulder-Aim*View->DefaultDistance,Aim,Plain) == EBrushResult::Ready)) return true;
                const double Base = (Plain.ImpactPoint-Pawn->GetActorLocation()).Dot(View->Heading);
                UE_LOG(LogTemp,Display,TEXT("WorkAim pitch=35 original=%.1fcm current=%.1fcm arm=%.2f"),
                    Base,Reach,View->ArmFraction);
                if (!TestTrue(TEXT("同一俯角下，施工准星比原肩高落点更靠前"),Reach > Base + 70.)) return true;
                Run->NearReach = Reach;
                View->RotateView(FVector2D(0,-24));
                Run->Next = Now + .25;
                return false;
            }
            if (!Pawn->GetBrushFeedback().IsEmpty()) return false;
            if (!Run->Frames++)
            {
                UE_LOG(LogTemp,Display,TEXT("WorkAim pitch=%.1f forward=%.1fcm moved=%.1fcm"),
                    -View->Elevation,Reach,Reach-Run->NearReach);
                if (!TestTrue(TEXT("向前轻推鼠标后落点前移，仍在中心射线上"),
                    Reach > Run->NearReach + 30. && View->Elevation < -20.)) return true;
                CaptureHome(TEXT("BrushLocked"));
                return false;
            }
            if (FScreenshotRequest::IsScreenshotRequested()) return false;
            Run->Frames = 0;
            Run->Locked = View->BrushHit->ImpactPoint;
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
                !View->HasMouseCapture() && View->GetCursor() == EMouseCursor::Default && View->bCanBrush &&
                View->BrushHit && !Run->Locked.Equals(View->BrushHit->ImpactPoint,1.) && Radius() == 150)) return true;
            Wheel(-6,false);
            if (!TestTrue(TEXT("普通滚轮拉远镜头，不改半径"),View->CameraDistance > 900 && Radius() == 150)) return true;
            Run->Next = Now + .65;
            ++Run->Step;
            return false;
        }
        else if (Run->Step == 8)
        {
            FVector2D Screen;
            if (!TestTrue(TEXT("远镜头仍能指定同一地面，半径不变"),View->CurrentDistance > 900 &&
                PC->ProjectWorldLocationToScreen(Run->Locked,Screen) && Hover(Screen/Size) &&
                View->BrushHit->ImpactPoint.Equals(Run->Locked,2.) && Radius() == 150)) return true;
            bool bDistant = false;
            for (double Y : {.08,.14,.20,.26,.32,.38,.44,.50,.56,.62,.68,.74,.80,.86,.92})
            {
                Hover({.1,Y});
                if (!View->BrushHit || !View->BrushHit->bTerrain ||
                    FVector::Dist(View->BrushHit->ImpactPoint,Pawn->GetActorLocation()) <= FTerrainBrush::ReachCm) continue;
                bDistant = !View->bCanBrush && Radius() == 150 &&
                    View->GroundMaterial->K2_GetVectorParameterValue("BrushTint").Equals(GH::ChartStyle::Alert);
                break;
            }
            if (!TestTrue(TEXT("超过施工距离只显示红色地表预览"),bDistant)) return true;
            Key(EKeys::Home);
            View->CurrentDistance = View->CameraDistance;
        }
        else if (Run->Step == 9)
        {
            if (!TestTrue(TEXT("恢复近景后自由鼠标可以重新选点"),Hover(Run->Point) && Radius() == 150)) return true;
            if (!Pawn->GetBrushFeedback().IsEmpty()) return false;
            const auto& Geo = View->GetCachedGeometry();
            const FVector2D Point = View->AimPoint();
            const auto Right = EKeys::RightMouseButton;
            View->OnMouseButtonDown(Geo,FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
            if (!TestTrue(TEXT("自由光标按住右键临时转镜"),View->PointerState.IsOrbiting() && !View->IsMouseLook())) return true;
            View->OnMouseButtonUp(Geo,FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
            if (!TestTrue(TEXT("松开右键后保留光标和高亮"),!View->PointerState.IsOrbiting() && !View->IsMouseLook() &&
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
                // UE 反投影会截断小数像素。远处斜坡上一个像素可跨数厘米，以最近像素的真实命中为准。
                Pixel = FVector2D(FMath::RoundToDouble(Pixel.X),FMath::RoundToDouble(Pixel.Y));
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
            if (!Hover(Point) || !Expected.Equals(View->BrushHit->ImpactPoint,1.))
            {
                AddError(FString::Printf(TEXT("地表预览偏移，步骤 %d，指针 %s，落点误差 %.2f cm，提示 %s"),
                    Run->Step,*Point.ToString(),View->BrushHit ? FVector::Dist(Expected,View->BrushHit->ImpactPoint) : -1.,
                    *View->BrushHint.ToString()));
                return true;
            }
            if (++Run->Frames < 5 || FScreenshotRequest::IsScreenshotRequested()) return false;
            if (Run->Step == 10)
            {
                CaptureHome(TEXT("BrushSlope"));
                Run->Frames = 0;
                View->CameraDistance = View->CurrentDistance = 1100.;
            }
            else
            {
                Run->P = Expected;
                Run->Cut = State->GetHomeTerrain()->PlanBrush(View->BrushHit->Brush,(Run->P-HomeCenter)/100.,View->BrushHit->Aim,0).Cut;
                const FVector2D Jitter = Point + FVector2D(3./Size.X,0);
                if (!TestTrue(TEXT("远景松开抖动三像素仍按原预览投递"),PointAtHome(Point,true,&Jitter) &&
                    View->LastClick.Equals(Run->P,1.))) return true;
            }
        }
        else if (Run->Step == 12)
        {
            if (State->GetTerrainRevision() < 1) return false;
            View->CurrentDistance = View->CameraDistance = View->DefaultDistance;
            int32 Misses = 0;
            for (const auto& P : Run->Cut)
                if (State->GetHomeTerrain()->Density(P) < -.02) ++Misses;
            UE_LOG(LogTemp, Display, TEXT("BrushTarget cut=%d misses=%d"),Run->Cut.Num(),Misses);
            if (!TestTrue(TEXT("原命中点对应挖除采样均已变为空气"), !Run->Cut.IsEmpty() && !Misses)) return true;
            Run->Frames = 0;
        }
        else if (Run->Step == 13)
        {
            const FVector2D Rim(Run->Point.X + .10,Run->Point.Y + .08);
            if (!TestTrue(TEXT("坑沿重新瞄准，使用重建后的地形"),Hover(Rim) &&
                !View->BrushHit->ImpactPoint.Equals(Run->P,10.))) return true;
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
            if (!TestTrue(TEXT("装备试射枪"),View->IsShooting() && HasModel())) return true;
        }
        else if (Run->Step == 16)
        {
            if (!TestTrue(TEXT("试射枪对普通地表没有挖掘效果"),PointAtHome(Run->Point,true) && !View->BrushHit)) return true;
            Key(EKeys::X);
        }
        else
        {
            TestTrue(TEXT("X 收起装备，只有装备钻机时挖过一次"),
                Pawn->HeldItem() == EGHHeldItem::Empty && !HasModel() && State->GetTerrainRevision() == 1);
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
            !View || !State || !State->IsBuildingReady() || World->GetNetMode() != NM_Client ||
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
            State->GetHomePieces().Num() == 1 && (!bDriver || (Run->Step == 6 && Now >= Run->Next)))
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
                    Bag->ServerDrop(I,1,Stock.Layout.Version,false);
                    Run->Next = Now + 1.;
                    ++Run->Step;
                    break;
                }
            break;
        case 1:
            if (auto* Item = Bag->NearestItem())
            {
                TestEqual(TEXT("扔出一份木材"),Stock.Quantity(GH::Inventory::Wood),Run->Wood-1);
                Bag->ServerPickUp(Item);
                ++Run->Step;
            }
            break;
        case 2:
            if (!Run->bPickup || Age < 1.f || Stock.Quantity(GH::Inventory::Wood) != Run->Wood) break;
            Key(EKeys::B);
            Run->Next = Now + .2;
            ++Run->Step;
            break;
        case 3:
            if (!UsePackItem("Foundation")) return false;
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
                FVector Eye, Aim;
                FGHBuildRequest Request;
                FPiece Plan;
                if (PC->DeprojectScreenPositionToWorld(X*Size.X,(.32 + I*.016)*Size.Y,Eye,Aim) &&
                    Pawn->PreviewBuild(Eye,Aim,EPart::Foundation,0,Plan,Request,false,1) == EPlacement::Ready &&
                    Pawn->SubmitBuild(Request))
                {
                    ++Run->Step;
                    return false;
                }
            }
            break;
        }
        case 5:
            if (!Run->bPlace || Age < .7f) break;
            TestTrue(TEXT("服务端确认放置"),Pawn->GetBuildReply().Result == EPlacement::Ready);
            Key(EKeys::B);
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
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0.;
        int32 Item = 0, Frame = 0;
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
        if (Run->Item == 0)
        {
            if (View->IsMouseLook()) { SendWalkKey(EKeys::P,true); SendWalkKey(EKeys::P,false); return false; }
            if (!ClickButton("Land")) return false;
            Run->Facing = Pawn->GetActorForwardVector();
            const FVector Up = Pawn->GetActorUpVector();
            const FVector Focus = Pawn->GetActorLocation() + Up*17 + Run->Facing*18;
            const FVector Offset = Pawn->GetActorRightVector()*322 + Run->Facing*122 + Up*24;
            Camera->SetActorLocationAndRotation(Focus+Offset,FRotationMatrix::MakeFromXZ(-Offset,Up).ToQuat());
            Run->Item = int32(EGHHeldItem::Shovel);
            Pawn->Equip(EGHHeldItem::Shovel);
            Run->Next = Now + .35;
            return false;
        }
        const auto Item = EGHHeldItem(Run->Item);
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
            if (Item == EGHHeldItem::Drill)
            {
                const auto* Bit = Pawn->FindComponentByTag<UDynamicMeshComponent>(TEXT("DrillBit"));
                if (!TestTrue(TEXT("钻头独立且无碰撞"), Bit && Bit->IsVisible() && !Bit->IsCollisionEnabled())) return true;
                Run->bTurning |= !Bit->GetRelativeRotation().IsNearlyZero(10.);
            }
            return false;
        }
        UE_LOG(LogTemp,Display,TEXT("ToolPose item=%d handTravel=%.1f frame=%d"), Run->Item,Run->MaxMotion,Run->Frame);
        if (!TestTrue(TEXT("实际渲染手骨离开待机位置"),Run->MaxMotion > 24.)) return true;
        if (Item == EGHHeldItem::Drill) TestTrue(TEXT("钻进期间钻头旋转"),Run->bTurning);
        if (Item == EGHHeldItem::BlockGun)
        {
            Equipment.StartUse(Pawn->GetActorLocation()+Run->Facing*400);
            Pawn->Equip(EGHHeldItem::Empty);
            TestFalse(TEXT("收起时立即中断"),Equipment.GetUse(Phase,Target));
            return true;
        }
        Run->bStarted = false;
        Pawn->Equip(EGHHeldItem(++Run->Item));
        Run->Next = Now + .3;
        return false;
    }));
    return true;
}
#endif
