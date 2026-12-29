#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHHomeBuilding.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugRaceTest,"GalaxyHaven.Network.DebugRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHDebugRaceTest::RunTest(const FString&)
{
    struct FRun
    {
        double Started = FPlatformTime::Seconds();
        int32 Step = 0;
        FGHDebugBatch Batch;
        FGHDebugReply Original;
        double Offer = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        using P = EGHParam;
        const auto Fail = [&](const TCHAR* Why)
        {
            AddError(FString::Printf(TEXT("双写验证阶段 %d 失败 %s"),Run->Step,Why));
            return true;
        };
        if (FPlatformTime::Seconds()-Run->Started > 75.) return Fail(TEXT("等待授权、回执或同步超时"));
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
        if (!Service || !Service->SessionId() || !PC->GetPawn<AGHPlanetCharacter>()) return false;
        if (!Service->CanWrite()) return Fail(TEXT("两端均须单独授权"));
        auto& Batch = Run->Batch;
        auto& Original = Run->Original;
        if (!Run->Step)
        {
            bool bPeer = false;
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
            if (!bPeer) return false;
            FString Instance;
            FParse::Value(FCommandLine::Get(),TEXT("GHDebugInstance="),Instance);
            if (Instance != TEXT("Client1") && Instance != TEXT("Client2")) return Fail(TEXT("未知客户端"));
            // 两端固定使用同一份零版草稿。先到的复制包也不能把后发的草稿悄悄升级。
            Run->Offer = Instance == TEXT("Client1") ? 14. : 13.;
            Batch.Session = Service->SessionId();
            Batch.Base = 0;
            Batch.Changes = {{P::SnapEnter,Run->Offer},{P::SnapExit,Run->Offer+6.}};
            Batch.Request = Service->Submit(Batch.Changes,Batch.Base);
            if (!Batch.Request) return Fail(TEXT("提交被本地拒绝"));
            ++Run->Step;
            return false;
        }
        const auto& Last = Service->Last();
        if (Last.Request != Batch.Request) return false;
        const auto Send = [&]
        {
            Service->ServerApply(Batch);
            ++Run->Step;
            return false;
        };
        switch (Run->Step)
        {
        case 1:
            if (Last.bReplay || Last.Revision != 1 || (Last.Status != TEXT("Applied") && Last.Status != TEXT("Stale")))
                return Fail(TEXT("首个回执应为同一版本的成功或过期"));
            Original = Last;
            return Send();
        case 2:
            if (!Last.bReplay) return false;
            if (Last.Status != Original.Status || Last.Values != Original.Values || Last.Revision != Original.Revision)
                return Fail(TEXT("合法重试未取回原回执"));
            Batch.Changes[0].Value = 12.;
            return Send();
        case 3:
            if (Last.bReplay) return false;
            if (Last.Status != TEXT("Invalid")) return Fail(TEXT("同号异参未拒绝"));
            ++Batch.Request;
            Batch.Session = Batch.Session == 1 ? 2 : 1;
            Batch.Base = 1;
            return Send();
        case 4:
            if (Last.Status != TEXT("Denied")) return Fail(TEXT("失效会话未拒绝"));
            ++Batch.Request;
            Batch.Session = Service->SessionId();
            Batch.Changes.Init(FGHDebugChange(P::SnapEnter,12.), GH::Debug::MaxBatchChanges + 1);
            return Send();
        case 5:
            if (Last.Status != TEXT("Invalid")) return Fail(TEXT("超长数组未拒绝"));
            ++Batch.Request;
            Batch.Base = 0;
            Batch.Changes = {{P::GuardCost,1.5}};
            return Send();
        case 6:
            if (Last.Status != TEXT("Invalid")) return Fail(TEXT("整数参数接受了小数"));
            break;
        default: return Fail(TEXT("未知阶段"));
        }
        const auto* Store = Service->Tuning();
        if (!Store || !Store->Revision(P::SnapEnter)) return false;
        const double OtherOffer = Run->Offer == 14. ? 13. : 14.;
        const double Winner = Original.Status == TEXT("Applied") ? Run->Offer : OtherOffer;
        const auto Applied = GH::Building::Tuning(*World);
        if (Store->Revision(P::SnapEnter)!=1 || Store->Revision(P::SnapExit)!=1 || Store->Revision(P::GuardCost)!=0 ||
            Applied.SnapEnterCm!=Winner || Applied.SnapExitCm!=Winner+6.)
            return Fail(TEXT("两端未收敛到唯一获胜的整组参数"));
        UE_LOG(LogTemp,Display,TEXT("NetworkDebugRace OK writer=1 result=%s revision=1 value=%d"),
            *Original.Status,int32(Winner));
        return true;
    }));
    return true;
}
#endif
