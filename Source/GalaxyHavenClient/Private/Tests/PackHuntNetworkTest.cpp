#include "Planet/GHWildBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::PackHuntTests
{
    struct FRun
    {
        FAutomationTestBase& Test;
        const double Start = FPlatformTime::Seconds();
        TWeakObjectPtr<AGHWildBeast> Wolves[2];
        int32 TargetId = INDEX_NONE;
        int32 Chased = 0;
        int32 Warned = 0;
        double BothWarnedAt = 0.;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("双狼协作 %s 目标=%d 追击掩码=%d 预警掩码=%d"),
                Why, TargetId, Chased, Warned));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Start > 60.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client) return false;
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Actor : TActorRange<AGHPlanetCharacter>(World))
                if (Actor->GetLocalRole() == ROLE_SimulatedProxy && Actor->GetPlayerState()) Peer = Actor;
            if (!Peer) return false;
            const int32 LocalId = Local->GetPlayerState()->GetPlayerId();
            const int32 PeerId = Peer->GetPlayerState()->GetPlayerId();
            if (LocalId == PeerId || LocalId < 0 || PeerId < 0) return false;
            const bool bVictim = LocalId < PeerId;
            auto* Victim = bVictim ? Local : Peer;
            auto* Observer = bVictim ? Peer : Local;

            // 两只狼的阶段和角色生命值分通道到达，各自记录预警目标，不按客户端同帧推断并发。
            int32 Present = 0;
            for (auto* Beast : TActorRange<AGHWildBeast>(World))
            {
                if (!Beast->GetNumber() || !Beast->MonsterId()) return false;
                const int32 Index = Beast->GetNumber() - 1;
                if (Index > 1 || Beast->MonsterId() != 6101 || Beast->Encounter() != 1)
                    return Fail(TEXT("需要初代两只荒原狼"));
                if (Wolves[Index].IsValid() && Wolves[Index].Get() != Beast) return Fail(TEXT("重复的狼编号"));
                Wolves[Index] = Beast;
                const int32 Bit = 1 << Index;
                Present |= Bit;
                if (Beast->Phase() != EGHWildPhase::Chase && Beast->Phase() != EGHWildPhase::Windup) continue;
                if (!Beast->Target()) continue;
                if (TargetId == INDEX_NONE) TargetId = Victim->GetPlayerState()->GetPlayerId();
                if (TargetId != Victim->GetPlayerState()->GetPlayerId()) return Fail(TEXT("被追击玩家发生变化"));
                if (Beast->Target() != Victim) return Fail(TEXT("锁定了旁观者"));
                if (Beast->Phase() == EGHWildPhase::Windup) Warned |= Bit;
                else if (FVector::Dist(Beast->GetActorLocation(), Victim->GetActorLocation()) > 300.) Chased |= Bit;
            }
            if ((Chased || Warned) && Observer->Health() != 100) return Fail(TEXT("旁观者受到伤害"));
            if (Present != 3 || Chased != 3 || Warned != 3) return false;
            const double Now = World->GetTimeSeconds();
            if (!BothWarnedAt) BothWarnedAt = Now;
            // 等待第二次预警结束和生命值复制，覆盖默认 800 毫秒的起招时间。
            if (Now - BothWarnedAt < 1.3) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkPackHunt OK victim=%d target=%d warned=2"), bVictim, TargetId);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPackHuntNetworkTest, "GalaxyHaven.Network.PackHunt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPackHuntNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::PackHuntTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
