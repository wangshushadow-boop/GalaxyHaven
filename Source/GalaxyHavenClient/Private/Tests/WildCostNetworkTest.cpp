#include "Planet/GHWildBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::WildCostTests
{
    struct FRun
    {
        FAutomationTestBase& Test;
        const int32 Expected;
        const bool bLate = FParse::Param(FCommandLine::Get(), TEXT("GHWildCostLate"));
        const double Started = FPlatformTime::Seconds();
        TMap<int32, TWeakObjectPtr<AGHWildBeast>> Seen;

        FRun(FAutomationTestBase& InTest, int32 Count) : Test(InTest), Expected(Count) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("野兽成本采样失败 %s 晚加入=%d 目标数=%d"), Reason, bLate, Expected));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 150.) return Fail(TEXT("等待完整种群和另一名玩家超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client) return false;
            const int32 PlayerId = Local->GetPlayerState()->GetPlayerId();
            if (PlayerId < 0) return false;

            bool bPeer = false;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy && Other->GetPlayerState() &&
                    Other->GetPlayerState()->GetPlayerId() >= 0 && Other->GetPlayerState()->GetPlayerId() != PlayerId)
                    bPeer = true;
            if (!Seen.IsEmpty() && !bPeer) return false;

            // 自动化可能晚于复制启动。CreationTime 取自客户端创建代理时的世界时钟，
            // 以第一只到达的帧为起点，量到最后一只到达，排除等待玩家和目录的时间。
            float FirstAt = MAX_flt;
            float LastAt = 0.f;
            int32 First = 0;
            double Farthest = 0.;
            TMap<int32, TWeakObjectPtr<AGHWildBeast>> Current;
            for (auto* Beast : TActorRange<AGHWildBeast>(World))
            {
                const int32 Id = Beast->GetNumber();
                if (Id < 1 || Id > Expected || Current.Contains(Id) || Beast->GetLocalRole() != ROLE_SimulatedProxy)
                    return Fail(TEXT("代理编号重复、越界或角色不符"));
                const auto* Definition = Beast->Definition();
                if (!Definition) return false;
                if (Definition->Brain != EGHMonsterBrain::None || Beast->HealthLimit() != Definition->Health ||
                    Beast->Encounter() <= 0 || Beast->Health() < 0 || Beast->Health() > Beast->HealthLimit())
                    return Fail(TEXT("初始目录、生命或代次异常"));

                // 检查远端实体已挂接可见模型。相机视锥和星球背面的自然遮挡不参与判定。
                const auto* Body = Beast->FindComponentByClass<UDynamicMeshComponent>();
                if (!Body || !Body->IsRegistered() || !Body->IsVisible() || Beast->IsHidden()) return false;
                Farthest = FMath::Max(Farthest, FVector::Dist(Local->GetActorLocation(), Beast->GetActorLocation()));
                if (Beast->CreationTime < FirstAt)
                {
                    FirstAt = Beast->CreationTime;
                    First = 0;
                }
                if (Beast->CreationTime == FirstAt) ++First;
                LastAt = FMath::Max(LastAt, Beast->CreationTime);
                Current.Add(Id, Beast);
            }
            if (Current.Num() != Expected) return false;
            if (Seen.IsEmpty() && !bLate)
            {
                Seen = MoveTemp(Current);
                UE_LOG(LogTemp, Display, TEXT("NetworkWildCost ready count=%d"), Expected);
                return false;
            }
            if (!bPeer) return false;
            if (!bLate && !Seen.OrderIndependentCompareEqual(Current)) return Fail(TEXT("晚加入时原有种群被替换"));
            UE_LOG(LogTemp, Display, TEXT("NetworkWildCost OK player=%d late=%d first=%d total=%d far=%d fullMs=%d"),
                PlayerId, bLate, First, Expected, FMath::RoundToInt32(Farthest), FMath::RoundToInt32((LastAt - FirstAt) * 1000.f));
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildCostNetworkTest, "GalaxyHaven.Network.WildCost",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWildCostNetworkTest::RunTest(const FString&)
{
    int32 Count = 0;
    FParse::Value(FCommandLine::Get(), TEXT("GHWildCostCount="), Count);
    if (!TestTrue(TEXT("野兽采样数量"), Count == 10 || Count == 20 || Count == 64)) return false;
    const auto Run = MakeShared<GH::WildCostTests::FRun>(*this, Count);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
