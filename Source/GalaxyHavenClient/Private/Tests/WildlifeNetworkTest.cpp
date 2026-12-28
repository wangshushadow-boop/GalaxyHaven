#include "Planet/GHWildBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::WildlifeTests
{
    struct FObserved
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        int32 MonsterId, Generation;
        bool operator==(const FObserved&) const = default;
    };

    struct FRun
    {
        FAutomationTestBase& Test;
        const double Started = FPlatformTime::Seconds();
        TMap<int32, FObserved> Seen;
        double Next = 0.;
        int32 Stable = 0, Samples = 0;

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
            auto* State = World->GetGameState<AGHGalaxyGameState>();
            auto* Scene = State ? State->Home().Scene() : nullptr;
            if (!Scene || !Scene->IsReady()) return false;
            Next = World->GetTimeSeconds() + .4;

            TMap<int32, FObserved> Current;
            const int32 MaxPopulation = int32(GH::Debug::Read(World, EGHParam::WildMax));
            bool bDefined = true, bGroundReady = true;
            for (auto* Beast : TActorRange<AGHWildBeast>(World))
            {
                const int32 Id = Beast->GetNumber();
                if (Id < 1 || Id > MaxPopulation || Current.Contains(Id) || Beast->GetLocalRole() != ROLE_SimulatedProxy)
                    return Fail(TEXT("编号重复、越界或出现本地权威实体"));
                Current.Add(Id, FObserved{Beast, Beast->MonsterId(), Beast->Encounter()});
                // 另一名玩家激活的实体可能在本端预取圈外。贴地检查只在本端申请测试范围。
                const FVector P = Beast->GetActorLocation();
                bGroundReady &= Scene->EnsureMovement(P, P - (P - Planet::HomeCenter).GetSafeNormal() * 120., 1.);
                const auto* Definition = Beast->Definition();
                if (!Definition)
                {
                    bDefined = false;
                    continue;
                }
                if (Definition->Site != EGHMonsterSite::Field || Definition->Health != Beast->HealthLimit())
                    return Fail(TEXT("野兽的定义或初始生命与目录不符"));
                if (Definition->Brain != EGHMonsterBrain::None || Definition->OpenWeight || Definition->GroveWeight ||
                    Definition->BankWeight || Definition->HighlandWeight)
                    return Fail(TEXT("客户端不应收到野兽策略或栖息偏好"));
            }
            // 数量下限约束整球名额。实际活动编号和轨迹由双端日志逐一对照专服。
            if (!bDefined || Current.IsEmpty())
            {
                Stable = 0;
                return Samples ? Fail(TEXT("采样期间种群或定义缺失")) : false;
            }
            // ready 仅用于启动晚加入端。收集期间允许新编号到达，已有编号不能被替换。
            if (Seen.IsEmpty()) UE_LOG(LogTemp, Display, TEXT("NetworkWildlife ready count=%d"), Current.Num());
            for (const auto& Pair : Seen)
            {
                const auto* Entry = Current.Find(Pair.Key);
                if (!Entry || *Entry != Pair.Value) return Fail(TEXT("观察期间种群发生替换"));
            }
            if (Current.Num() != Seen.Num())
            {
                if (Samples) return Fail(TEXT("采样期间种群数量发生变化"));
                Seen = MoveTemp(Current);
                Stable = 0;
            }
            bool bPeer = false;
            for (auto* Walker : TActorRange<AGHPlanetCharacter>(World))
                if (Walker->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
            if (!bPeer)
            {
                Stable = 0;
                return Samples ? Fail(TEXT("采样期间另一端离开")) : false;
            }
            if (!bGroundReady || ++Stable < 3) return false;
            for (const auto& Pair : Seen)
            {
                auto* Beast = Pair.Value.Beast.Get();
                if (!Samples)
                    UE_LOG(LogTemp, Display, TEXT("Wildlife observed id=%d monster=%d generation=%d"),
                        Pair.Key, Pair.Value.MonsterId, Pair.Value.Generation);
                const FVector P = Beast->GetActorLocation();
                const FVector Up = (P - Planet::HomeCenter).GetSafeNormal();
                FHitResult Floor;
                if (Up.Dot(Beast->GetActorUpVector()) < .9999 ||
                    !World->LineTraceSingleByObjectType(Floor, P, P - Up * 120., FCollisionObjectQueryParams(ECC_WorldStatic),
                        FCollisionQueryParams(SCENE_QUERY_STAT(WildTest), true)) ||
                    !Floor.GetComponent() || !Floor.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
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
