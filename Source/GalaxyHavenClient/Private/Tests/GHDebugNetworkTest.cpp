#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebugWindowSubsystem.h"
#include "Debug/SGHDebugPanel.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Planet/SGHPlanetView.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Journey/GHJourneyPlans.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHBlueprintComponent.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/SWindow.h"

namespace GH::DebugTests
{
    using P = EGHParam;
    static TSharedPtr<SGHPlanetView> FindSurface(const TSharedRef<SWidget>& Widget)
    {
        if (Widget->GetType()==TEXT("SGHPlanetView")) return StaticCastSharedRef<SGHPlanetView>(Widget);
        auto* Children = Widget->GetChildren();
        for (int32 I=0; I<Children->Num(); ++I)
            if (auto Surface = FindSurface(Children->GetChildAt(I))) return Surface;
        return nullptr;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        FString Case;
        double Started = FPlatformTime::Seconds();
        int32 Phase = 0, Build = 0, Terrain = 0, Request = 0;
        uint32 Surface = 0;
        int32 Registration = 0;
        int32 Submission = 0;
        FGHBuildRequest BeforeEdit;
        TWeakObjectPtr<AGHHomeScene> Scene;
        FRun(FAutomationTestBase& InTest, FString InCase) : Test(InTest), Case(MoveTemp(InCase)) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s 阶段 %d 失败 %s"),*Case,Phase,Reason));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 80.) return Fail(TEXT("等待调参或场景同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!Pawn || !State || !State->IsBuildingReady() || !State->GetHomeScene() ||
                !State->GetHomeScene()->IsReady()) return false;
            auto* Service = PC->FindComponentByClass<UGHDebugComponent>();
            if (!Service || !Service->SessionId()) return false;
            auto* Store = Service->Tuning();
            const bool bWriter = Service->CanWrite();
            FString Instance;
            FParse::Value(FCommandLine::Get(),TEXT("GHDebugInstance="),Instance);
            if (bWriter != (Instance==TEXT("Client1"))) return Fail(TEXT("授权与实例不符"));
            bool bPeer = false;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
            const bool bLate = Case == TEXT("DebugLateJoin");
            if (!bPeer && !(bLate && bWriter)) return false;

            if (!Phase)
            {
                Scene = State->GetHomeScene();
                Surface = Scene->GetSurfaceCRC();
                Build = State->GetBuildRevision();
                Terrain = State->GetTerrainRevision();
            }
            if (Scene.Get() != State->GetHomeScene() || Scene->GetSurfaceCRC() != Surface ||
                State->GetBuildRevision() != Build || State->GetTerrainRevision() != Terrain)
                return Fail(TEXT("调参污染了建筑或地形状态"));

            if (Case == TEXT("DebugLocal"))
            {
                auto* Camera = Cast<ACameraActor>(PC->GetViewTarget());
                if (!Camera) return false;
                const float Actual = Camera->GetCameraComponent()->FieldOfView;
                if (bWriter)
                {
                    auto* Sub = PC->GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
                    if (!Sub) return Fail(TEXT("缺少窗口子系统"));
                    if (!Phase)
                    {
                        Sub->Open();
                        const auto First = Sub->GetWindow();
                        Sub->Open();
                        auto Panel = Sub->GetPanel();
                        if (!First || First!=Sub->GetWindow() || !Panel) return Fail(TEXT("独立窗口创建或去重失败"));
                        Panel->Edit(P::BaseFov,100.);
                        ++Phase;
                        return false;
                    }
                    if (Phase<=2) { ++Phase; return false; }
                    const auto View = FindSurface(FSlateApplication::Get().GetGameViewport().ToSharedRef());
                    if (!View) return Fail(TEXT("缺少地表视图"));
                    const auto Point = View->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(.5,.5));
                    const auto Right = EKeys::RightMouseButton;
                    if (Phase<=6)
                    {
                        if (Actual!=100.f) return Fail(TEXT("实测地表相机视角未保持 100 度"));
                        if (++Phase==7)
                            View->OnMouseButtonDown(View->GetCachedGeometry(),
                                FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
                        return false;
                    }
                    if (Phase==7)
                    {
                        if (!FMath::IsNearlyEqual(Actual,76.f,.01f)) return false;
                        UE_LOG(LogTemp,Display,TEXT("DebugLocal camera=100 aim=%.3f"), Actual);
                        View->OnMouseButtonUp(View->GetCachedGeometry(),
                            FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
                        auto Panel = Sub->GetPanel();
                        if (!Panel) return Fail(TEXT("窗口已提前关闭"));
                        Panel->Edit(P::BaseFov,0,true);
                        Sub->Close();
                        ++Phase;
                        return false;
                    }
                    if (!FMath::IsNearlyEqual(Actual,90.f,.01f)) return false;
                    auto& Console = IConsoleManager::Get();
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=100"),*GLog,World);
                    if (Store->Get(P::BaseFov)!=100.) return Fail(TEXT("控制台未应用"));
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=999"),*GLog,World);
                    if (Store->Get(P::BaseFov)!=100. || Service->Last().Status!=TEXT("Invalid"))
                        return Fail(TEXT("控制台越界未拒绝"));
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=reset"),*GLog,World);
                }
                else if (Actual!=90.f) return Fail(TEXT("观察端相机受到影响"));
                else if (Phase++<90) return false;
                if (Store->Get(P::BaseFov)!=90.) return Fail(TEXT("本地视角基线错误"));
            }
            else if (Case == TEXT("DebugAuthority") && !bWriter)
            {
                if (Phase==0)
                {
                    FGHDebugBatch Batch;
                    Batch.Request = 33;
                    Batch.Session = Service->SessionId();
                    Batch.Changes = {{P::SnapEnter,11}};
                    Service->ServerApply(Batch);
                    ++Phase;
                    return false;
                }
                if (Service->Last().Request!=33) return false;
                if (Service->Last().Status!=TEXT("Denied")) return Fail(TEXT("观察者请求未拒绝"));
            }
            else
            {
                P Id = P::SnapEnter;
                double Expected = 14;
                TArray<FGHDebugChange> Edits{{P::SnapEnter,14},{P::SnapExit,20}};
                if (Case == TEXT("DebugPlacement"))
                    Edits.Append({{P::StoneWallCost,3},{P::ShellRadiusCm,60},{P::ShellDamage,22},{P::ShellInterval,.75},
                        {P::BlueprintMaxParts,3},{P::BlueprintMaxRoots,3},{P::BlueprintRounds,4}});
                if (Case == TEXT("DebugDomains")) { Id=P::BuyMetalPrice; Expected=18; Edits={{Id,Expected}}; }
                if (Case == TEXT("DebugCombat")) { Id=P::Power; Expected=25; Edits={{Id,Expected}}; }
                if (Case == TEXT("DebugMovement")) { Id=P::Sprint; Expected=760; Edits={{Id,Expected}}; }
                if (bWriter)
                {
                    if (!Phase)
                    {
                        if (Case == TEXT("DebugPlacement"))
                        {
                            // 先拿到真实的四件报价。改上限后即使只篡改选位版本也不能施工。
                            auto* Book = PC->FindComponentByClass<UGHBlueprintComponent>();
                            if (!Book) return Fail(TEXT("缺失蓝图组件"));
                            if (!Registration)
                            {
                                Registration = Book->Register(Building::BlueprintPreset(0));
                                return false;
                            }
                            if (Book->Completed() != Registration) return false;
                            if (!Book->Handle().IsValid()) return Fail(TEXT("无法登记双柱平台"));
                            const FVector Up = Pawn->GetActorUpVector();
                            for (int32 I = 0; I < 24; ++I)
                            {
                                const FVector Eye = Pawn->GetActorLocation() + Up*150. +
                                    Pawn->GetActorForwardVector().RotateAngleAxis(15.*I, Up)*480.;
                                Building::FBlueprintPlan Plan;
                                if (Book->Preview(Eye, -Up, 0, false, true, 0, {}, Plan, BeforeEdit) ==
                                    Building::EPlacement::Ready) break;
                                if (I == 23) return Fail(TEXT("调参前没有可用蓝图落点"));
                            }
                        }
                        Request = Service->Submit(Edits);
                        if (!Request) return Fail(TEXT("未提交"));
                        ++Phase;
                        return false;
                    }
                    if (Service->Last().Request != Request) return false;
                    if (Phase==1)
                    {
                        if (Service->Last().Status!=TEXT("Applied")) return Fail(*Service->Last().Status);
                        ++Phase;
                        if (bLate) UE_LOG(LogTemp,Display,TEXT("NetworkDebugLateJoin ready"));
                        if (Case == TEXT("DebugPlacement"))
                        {
                            Request = Service->Submit({{P::SnapEnter,21},{P::SnapExit,18},{P::ShellDamage,99},{P::BlueprintMaxParts,1}});
                            return false;
                        }
                    }
                    if (Case == TEXT("DebugPlacement") && Service->Last().Status!=TEXT("Invalid"))
                        return Fail(TEXT("反向阈值未整批拒绝"));
                    if (bLate && !bPeer) return false;
                }
                if (Store->Revision(Id)<1) return false;
                if (Store->Revision(Id)!=1 || Store->Get(Id)!=Expected)
                    return Fail(TEXT("生效值或版本错误"));
                if (Id==P::BuyMetalPrice)
                {
                    const auto Quote = Journey::Price(EGHAction::BuyMetal,World);
                    if (!Quote || Quote->Coins!=-18) return Fail(TEXT("金属报价没有切换"));
                }
                if (Id==P::SnapEnter)
                {
                    const auto Settings = Building::Tuning(*World);
                    if (Settings.SnapEnterCm!=14 || Settings.SnapExitCm!=20)
                        return Fail(TEXT("实际选位参数未切换"));
                    if (Case == TEXT("DebugPlacement") && (Store->Get(P::StoneWallCost)!=3 ||
                        Store->Get(P::BlueprintMaxParts)!=3 || Store->Get(P::BlueprintMaxRoots)!=3 || Store->Get(P::BlueprintRounds)!=4 ||
                        Store->Get(P::ShellRadiusCm)!=60 || Store->Get(P::ShellDamage)!=22 ||
                        Store->Get(P::ShellInterval)!=.75 || Store->Revision(P::ShellDamage)!=1))
                        return Fail(TEXT("改建、蓝图或炮击参数未整批同步"));
                    if (Case == TEXT("DebugPlacement") && bWriter)
                    {
                        if (Phase == 2)
                        {
                            Submission = Pawn->SubmitBuild(BeforeEdit);
                            ++Phase;
                            return false;
                        }
                        if (Pawn->GetBuildReply().Operation != Submission) return false;
                        if (Phase == 3)
                        {
                            if (Pawn->GetBuildReply().Result != Building::EPlacement::Stale)
                                return Fail(TEXT("旧蓝图报价未过期"));
                            BeforeEdit.PlacementRevision = Building::PlacementVersion(*World);
                            Submission = Pawn->SubmitBuild(BeforeEdit);
                            ++Phase;
                            return false;
                        }
                        if (Pawn->GetBuildReply().Result != Building::EPlacement::Limit)
                            return Fail(TEXT("超出新上限的四件蓝图未拒绝"));
                    }
                }
            }
            UE_LOG(LogTemp,Display,TEXT("Network%s OK writer=%d scene_crc=%08x"),*Case,bWriter,Surface);
            return true;
        }
    };
}

#define GH_DEBUG_NETWORK_TEST(Name) \
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGH##Name##NetworkTest, "GalaxyHaven.Network." #Name, \
        EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter) \
    bool FGH##Name##NetworkTest::RunTest(const FString&) \
    { \
        const auto Run = MakeShared<GH::DebugTests::FRun>(*this,FString(TEXT(#Name))); \
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); })); \
        return true; \
    }

GH_DEBUG_NETWORK_TEST(DebugLocal)
GH_DEBUG_NETWORK_TEST(DebugAuthority)
GH_DEBUG_NETWORK_TEST(DebugPlacement)
GH_DEBUG_NETWORK_TEST(DebugLateJoin)
GH_DEBUG_NETWORK_TEST(DebugCombat)
GH_DEBUG_NETWORK_TEST(DebugMovement)
GH_DEBUG_NETWORK_TEST(DebugDomains)
#undef GH_DEBUG_NETWORK_TEST
#endif
