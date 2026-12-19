#include "Debug/Inspect/SGHDebugInspect.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebugWindowSubsystem.h"
#include "Debug/SGHDebugPanel.h"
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

    struct FInspectRun : TSharedFromThis<FInspectRun>
    {
        FAutomationTestBase& Test;
        bool bDisabled;
        int32 Phase=0, N=0;
        double Started=FPlatformTime::Seconds(), Begin=0, LastSlate=0, PhaseStart=0;
        FMeasure Frame, Game, Slate, Memory, InRate, OutRate;
        TSharedPtr<SGHDebugInspect> Inspect;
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
            if (FPlatformTime::Seconds()-Started>85.) return Fail(TEXT("等待超时"));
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
            Frame.Values.Add(FApp::GetDeltaTime()*1000.);
            Game.Values.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
            Slate.Values.Add(LastSlate);
            Memory.Values.Add(double(FPlatformMemory::GetStats().UsedPhysical)/1048576.);
            InRate.Values.Add(PC->GetNetConnection()->InBytesPerSecond);
            OutRate.Values.Add(PC->GetNetConnection()->OutBytesPerSecond);
            if (Frame.Values.Num()<60 || Now-PhaseStart<1.) return false;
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
                Panel->SelectPage(0);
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
