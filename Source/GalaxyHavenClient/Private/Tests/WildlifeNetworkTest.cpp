#include "Planet/GHWildBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::WildlifeTests
{
    struct FRun
    {
        FAutomationTestBase& Test;
        const double Started = FPlatformTime::Seconds();
        TMap<int32, TWeakObjectPtr<AGHWildBeast>> Seen;
        double Next = 0.;
        int32 Samples = 0;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("野怪同步失败 %s 数量=%d 采样=%d"), Reason, Seen.Num(), Samples));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 70.) return Fail(TEXT("等待落地或野怪复制超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            if (!PC || !PC->GetPawn<AGHPlanetCharacter>() || World->GetNetMode() != NM_Client ||
                World->GetTimeSeconds() < Next) return false;
            Next = World->GetTimeSeconds() + .4;

            TMap<int32, TWeakObjectPtr<AGHWildBeast>> Current;
            const int32 MaxPopulation = int32(GH::Debug::Read(World, EGHParam::WildMax));
            for (auto* Beast : TActorRange<AGHWildBeast>(World))
            {
                const int32 Id = Beast->GetNumber();
                if (Id < 1 || Id > MaxPopulation || Current.Contains(Id) || Beast->GetLocalRole() != ROLE_SimulatedProxy)
                    return Fail(TEXT("编号重复、越界或出现本地权威实体"));
                Current.Add(Id, Beast);
            }
            if (Seen.IsEmpty())
            {
                if (Current.Num() < int32(GH::Debug::Read(World, EGHParam::WildMin))) return false;
                TSet<int32> Species;
                for (const auto& Pair : Current)
                {
                    const auto* Beast = Pair.Value.Get();
                    const auto* Definition = Beast->Definition();
                    if (!Definition) return false;
                    if (Definition->Site != EGHMonsterSite::Field || Definition->Health != Beast->HealthLimit())
                        return Fail(TEXT("野兽的定义或初始生命与目录不符"));
                    if (Definition->Brain != EGHMonsterBrain::None)
                        return Fail(TEXT("客户端不应收到野兽策略"));
                    Species.Add(Beast->MonsterId());
                }
                if (!Species.Contains(6101) || !Species.Contains(6102)) return Fail(TEXT("野外种群缺少荒原狼或岩背狼"));
                Seen = Current;
                UE_LOG(LogTemp, Display, TEXT("NetworkWildlife ready count=%d"), Seen.Num());
            }
            if (!Seen.OrderIndependentCompareEqual(Current)) return Fail(TEXT("观察期间种群发生替换"));
            // 首端先记录种群，等另一名玩家落地后再采样，确保双方共同观察同一批实体。
            bool bPeer = false;
            for (auto* Walker : TActorRange<AGHPlanetCharacter>(World))
                if (Walker->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
            if (!bPeer) return false;
            for (const auto& Pair : Seen)
            {
                auto* Beast = Pair.Value.Get();
                const FVector P = Beast->GetActorLocation();
                const FVector Up = (P - Planet::HomeCenter).GetSafeNormal();
                FHitResult Floor;
                if (Up.Dot(Beast->GetActorUpVector()) < .9999 ||
                    !World->LineTraceSingleByObjectType(Floor, P, P - Up * 120., FCollisionObjectQueryParams(ECC_WorldStatic),
                        FCollisionQueryParams(SCENE_QUERY_STAT(WildTest), true)) ||
                    !Floor.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
                    FMath::Abs(Floor.Distance - AGHWildBeast::BodyHeight) > 3.) return Fail(TEXT("未沿球面贴地"));
                auto* Body = Beast->FindComponentByClass<UDynamicMeshComponent>();
                if (!Body || !Body->IsRegistered() || !Body->IsVisible() ||
                    FVector::Dist(Body->GetComponentLocation(), P) > 170.) return Fail(TEXT("模型未跟随复制实体"));
                UE_LOG(LogTemp, Display, TEXT("Wildlife pose id=%d xyz=%.1f,%.1f,%.1f"), Pair.Key, P.X, P.Y, P.Z);
            }
            if (++Samples < 16) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkWildlife OK count=%d"), Seen.Num());
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildlifeNetworkTest, "GalaxyHaven.Network.Wildlife",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWildlifeNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::WildlifeTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
