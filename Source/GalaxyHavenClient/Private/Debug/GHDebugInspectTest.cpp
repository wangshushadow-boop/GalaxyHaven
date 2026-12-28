#include "UI/Debug/Inspect/SGHDebugInspect.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/GHAnimLibrary.h"
#include "Animation/GHCombatPose.h"
#include "Planet/GHWorkPose.h"
#include "Planet/GHToolPose.h"
#include "Components/SkeletalMeshComponent.h"
#include "UI/Debug/GHDebugWindowSubsystem.h"
#include "UI/Debug/SGHDebugPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMemory.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "RenderTimer.h"
#include "Tests/AutomationCommon.h"

#if MALLOC_GT_HOOKS
// UE 的游戏线程诊断入口。只在可选的自动化采样窗口内绑定，离开作用域立即恢复。
extern CORE_API TFunction<void(int32)>* GGameThreadMallocHook;
#endif

namespace GH::Debug
{
    struct FMeasure
    {
        TArray<double> Values;

        FString Report()
        {
            Values.Sort();
            const int32 N=Values.Num();
            return FString::Printf(TEXT("%.3f/%.3f"), (Values[(N-1)/2] + Values[N/2])*.5,
                Values[FMath::CeilToInt(.95*N)-1]);
        }
    };

    // 取图形端真实网格的副本，以相同时间轴重复采样三种动作。不会发送操作或改写可见网格。
    struct FPoseBudget
    {
        Animation::FAnimLibrary Library;
        Animation::FCombatPose Battle;
        Planet::FWorkPose Work;
        Planet::FToolPose Tool;
        TArray<FTransform> Copy;
        FMeasure Times[3];
#if MALLOC_GT_HOOKS
        int32 Calls = 0;
        int32 Allocations[3]{};
        TFunction<void(int32)> Count = [this](int32 Event)
        {
            if (Event == 0 || Event == 1) ++Calls;
        };

        bool Calibrate()
        {
            if (!IsInGameThread() || GGameThreadMallocHook) return false;
            TGuardValue<TFunction<void(int32)>*> Restore(GGameThreadMallocHook,&Count);
            void* Probe = FMemory::Malloc(64);
            FMemory::Free(Probe);
            return Calls > 0;
        }
#endif
        double Start = FPlatformTime::Seconds();

        bool Sample(AGHPlanetCharacter& Pawn, double Now)
        {
            using namespace GH::Animation;
            auto& Mesh = *Pawn.GetMesh();
            const double Sec = Now - Start;
            const int32 Ms = FMath::FloorToInt(Sec*1000.);
            for (int32 Scenario = 0; Scenario < 3; ++Scenario)
            {
                FPoseInput Input;
                Input.Delta = Pawn.GetWorld()->GetDeltaSeconds();
                Input.Health = Pawn.Health();
                if (Scenario == 1)
                {
                    FGHActionFrame Strike;
                    Strike.Motion = EGHMotion::Strike;
                    Strike.DurationMs = 450;
                    Strike.StartedMs = Ms - Ms % 450;
                    Strike.Instance = 1 + Ms / 450;
                    Strike.Combo = 1 + (Ms/450)%3;
                    Input.Action = UGHActions::Describe(Strike,Ms);
                }
                if (Scenario == 2)
                {
                    Input.bUsing = true;
                    Input.Item = (Ms/700)%2 ? EGHHeldItem::Drill : EGHHeldItem::Shovel;
                    Input.Target = Mesh.GetComponentTransform().TransformPosition(FVector(0,400,130));
                    Input.ToolPhase = float(Ms%700)/700.f;
                }
                Copy = Mesh.GetComponentSpaceTransforms();
#if MALLOC_GT_HOOKS
                Calls = 0;
                TGuardValue<TFunction<void(int32)>*> Restore(GGameThreadMallocHook,&Count);
#endif
                const uint64 Before = FPlatformTime::Cycles64();
                FPoseTrace Trace;
                Trace.Plan = Resolve(Input);
                if (Scenario == 1) Battle.Apply(Mesh,Copy,Input,Trace.Plan,Library,Trace);
                if (Scenario == 2)
                {
                    Work.Apply(Mesh,Copy,Input,Trace.Plan,Library,Trace);
                    Tool.Apply(Mesh,Copy,Input,Trace);
                }
                const double Us = 1.e6*FPlatformTime::ToSeconds64(FPlatformTime::Cycles64()-Before);
                if (Sec >= 10.)
                {
#if MALLOC_GT_HOOKS
                    Allocations[Scenario] += Calls;
#endif
                    Times[Scenario].Values.Add(Us);
                }
            }
            return Sec >= 10.;
        }
    };

    struct FInspectRun : TSharedFromThis<FInspectRun>
    {
        FAutomationTestBase& Test;
        bool bDisabled;
        int32 Phase=0, N=0;
        double Started=FPlatformTime::Seconds(), Begin=0, LastSlate=0, PhaseStart=0;
        FMeasure Frame, Game, Slate, Memory, InRate, OutRate;
        TSharedPtr<SGHDebugInspect> Inspect;
        TUniquePtr<FPoseBudget> Budget;
        bool bExtended = FParse::Param(FCommandLine::Get(),TEXT("GHPoseBudget"));
        TWeakObjectPtr<UGHDebugWindowSubsystem> Window;
        FDelegateHandle Pre, Post;

        FInspectRun(FAutomationTestBase& InTest, bool bOff) : Test(InTest), bDisabled(bOff) {}
        ~FInspectRun()
        {
            if (FSlateApplication::IsInitialized())
            {
                FSlateApplication::Get().OnPreTick().Remove(Pre);
                FSlateApplication::Get().OnPostTick().Remove(Post);
            }
        }
        void PreSlate(float) { Begin=FPlatformTime::Seconds(); }
        void PostSlate(float) { if (Begin>0) LastSlate=1000.*(FPlatformTime::Seconds()-Begin); }
        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("监控测试阶段 %d 失败  %s"),Phase,Reason));
            if (Window.IsValid()) Window->Close();
            return true;
        }
        bool Tick()
        {
            if (FPlatformTime::Seconds()-Started>(bExtended ? 140. : 85.)) return Fail(TEXT("等待超时"));
            auto* World=GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC=World ? World->GetFirstPlayerController() : nullptr;
            if (!PC || !PC->GetLocalPlayer() || !PC->GetPawn<AGHPlanetCharacter>() || !PC->GetNetConnection()) return false;
            if (!Window.IsValid())
            {
                bool bPeer=false;
                for (const auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                    if (Pawn->GetLocalRole()==ROLE_SimulatedProxy) bPeer=true;
                if (!bPeer) return false;
                Window=PC->GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
                if (!Window.IsValid()) return Fail(TEXT("窗口管理器缺失"));
                Pre=FSlateApplication::Get().OnPreTick().AddSP(AsShared(),&FInspectRun::PreSlate);
                Post=FSlateApplication::Get().OnPostTick().AddSP(AsShared(),&FInspectRun::PostSlate);
            }
            auto* Service=PC->FindComponentByClass<UGHDebugComponent>();
            if (bDisabled)
            {
                if (Enabled() || (Service && Service->SessionId())) return Fail(TEXT("普通联调不应进行授权"));
                if (!N)
                {
                    Window->Open();
                    if (Window->GetWindow() || (Service && Service->Submit({{P::BaseFov,100}})))
                        return Fail(TEXT("未启用仍能写入或打开窗口"));
                }
            }
            else if (!Service || !Service->SessionId()) return false;
            const auto Panel=Window->GetPanel();
            if (!N && Phase==1)
            {
                Window->Open();
                if (!Window->GetPanel()) return Fail(TEXT("无法创建窗口"));
            }
            if (Phase>=2 && !Panel) return Fail(TEXT("窗口提前关闭"));
            if (!N && Phase==2) Panel->BeginDrag(P::BaseFov);
            if (Phase==2) Panel->Edit(P::BaseFov,91+N%20);
            if (!N && Phase==3)
            {
                Panel->SelectPage(2);
                Inspect=Panel->GetInspector();
                if (!Inspect) return Fail(TEXT("缺少监控视图"));
                Inspect->ViewFlags(3);
            }

            // 预热 12 帧。每组至少 60 次且覆盖 1 秒，连接流量包含正常玩法同步。
            ++N;
            const double Now=FPlatformTime::Seconds();
            if (N<=12) { PhaseStart=Now; return false; }
            // 甲在绘制页、乙在关闭窗口时分别测 60 秒，正常联调仍走短用例。
            const bool bProfile = bExtended && !bDisabled && Phase == (Service->CanWrite() ? 3 : 0);
            if (bProfile)
            {
                if (!Budget)
                {
                    Budget=MakeUnique<FPoseBudget>();
#if MALLOC_GT_HOOKS
                    if (!Budget->Calibrate()) return Fail(TEXT("游戏线程分配计数不可用"));
#endif
                }
                if (!Budget->Sample(*PC->GetPawn<AGHPlanetCharacter>(),Now))
                {
                    PhaseStart=Now;
                    return false;
                }
            }
            Frame.Values.Add(FApp::GetDeltaTime()*1000.);
            Game.Values.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
            Slate.Values.Add(LastSlate);
            Memory.Values.Add(double(FPlatformMemory::GetStats().UsedPhysical)/1048576.);
            InRate.Values.Add(PC->GetNetConnection()->InBytesPerSecond);
            OutRate.Values.Add(PC->GetNetConnection()->OutBytesPerSecond);
            if (Frame.Values.Num()<60 || Now-PhaseStart<(bProfile ? 60. : 1.)) return false;
            if (bProfile)
            {
                UE_LOG(LogTemp,Display,TEXT("PoseBudget draw=%d lod=%d samples=%d median/p95 us resolve=%s combat=%s work=%s"),
                    Phase==3,PC->GetPawn<AGHPlanetCharacter>()->GetMesh()->GetPredictedLODLevel(),
                    Frame.Values.Num(),*Budget->Times[0].Report(),*Budget->Times[1].Report(),*Budget->Times[2].Report());
#if MALLOC_GT_HOOKS
                UE_LOG(LogTemp,Display,TEXT("PoseBudget game_thread_malloc_realloc resolve=%d combat=%d work=%d"),
                    Budget->Allocations[0],Budget->Allocations[1],Budget->Allocations[2]);
                if (Phase == 0 && (Budget->Allocations[0] || Budget->Allocations[1] || Budget->Allocations[2]))
                    return Fail(TEXT("关闭监控后姿态采样仍有堆分配"));
#endif
                Budget.Reset();
            }
            const TCHAR* Names[]={TEXT("closed"),TEXT("idle"),TEXT("drag"),TEXT("draw")};
            UE_LOG(LogTemp,Display,TEXT("DebugProfile mode=%s samples=%d seconds=%.3f median/p95 frame_ms=%s game_ms=%s slate_ms=%s rss_mib=%s in_Bps=%s out_Bps=%s"),
                bDisabled ? TEXT("disabled") : Names[Phase], Frame.Values.Num(),Now-PhaseStart,*Frame.Report(),*Game.Report(),
                *Slate.Report(),*Memory.Report(),*InRate.Report(),*OutRate.Report());
            if (bDisabled)
            {
                UE_LOG(LogTemp,Display,TEXT("NetworkDebugDisabled OK"));
                return true;
            }
            if (Phase==2)
            {
                Panel->EndDrag();
                if (Panel->HistorySize()!=1) return Fail(TEXT("连续调整拆成了多次历史"));
                Panel->Undo();
                if (Service->Tuning()->Get(P::BaseFov)!=Service->Tuning()->Baseline(P::BaseFov))
                    return Fail(TEXT("拖动后未恢复基线"));
            }
            if (Phase==3)
            {
                if (Inspect->SampleCount()<2 || !Inspect->HasDrawing()) return Fail(TEXT("采样或绘制未启动"));
                if (!Inspect->HasPose()) return Fail(TEXT("未收到所选角色姿态"));
                Panel->SelectPage(0);
                if (Inspect->HasPose() || GH::Animation::OnPose().IsBoundToObject(Inspect.Get()))
                    return Fail(TEXT("离开页面仍订阅姿态"));
                if (Inspect->HasDrawing() || Panel->GetInspector()) return Fail(TEXT("切换页面后绘制未清理"));
                Panel->SelectPage(1);
                if (!Panel->GetInspector()) return Fail(TEXT("缺少命令页"));
                Window->Close();
                if (Window->GetPanel() || Window->GetWindow()) return Fail(TEXT("关闭后仍保留窗口"));
                UE_LOG(LogTemp,Display,TEXT("NetworkDebugInspect OK writer=%d"),Service->CanWrite());
                return true;
            }
            N=0;
            ++Phase;
            Frame={}; Game={}; Slate={}; Memory={}; InRate={}; OutRate={};
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugInspectNetworkTest,"GalaxyHaven.Network.DebugInspect",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
bool FGHDebugInspectNetworkTest::RunTest(const FString&)
{
    auto Run=MakeShared<GH::Debug::FInspectRun>(*this,false);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugDisabledNetworkTest,"GalaxyHaven.Network.DebugDisabled",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
bool FGHDebugDisabledNetworkTest::RunTest(const FString&)
{
    auto Run=MakeShared<GH::Debug::FInspectRun>(*this,true);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
