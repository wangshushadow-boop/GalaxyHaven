#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstructionComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPackHuntTest, "GalaxyHaven.Server.PackHunt",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPackHuntTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestTrue(TEXT("双狼专服夹具"), World && FParse::Param(FCommandLine::Get(), TEXT("GHPackHunt")))) return false;

    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        uint64 Pin = 0;
        uint64 Flank = 0;
        int32 Revision = 0;
        FVector Wall = FVector::ZeroVector;
        bool bRemoved = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, World, Run]
    {
        using namespace GH::Building;
        using GH::AI::EPackRole;
        if (FPlatformTime::Seconds() - Run->Start > 100. || !IsValid(World))
        {
            AddError(TEXT("等待两狼分工、封路或重新指派超时"));
            return true;
        }
        auto* AI = World->GetSubsystem<UGHWildlife>();
        auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!AI || !Game || !AI->Pack.IsActive() || !AI->PackTarget.IsValid() || AI->Herd.Num() != 2 ||
            AI->PackBuildingRevision != Game->Planet().Structures().Revision()) return false;
        const GH::AI::FPackOrder* Pin = nullptr;
        const GH::AI::FPackOrder* Flank = nullptr;
        for (const auto& Walker : AI->Herd)
        {
            if (!Walker.Beast.IsValid()) return false;
            if (const auto* Order = AI->Pack.OrderFor(*Walker.Beast.Get()))
            {
                if (Order->Role == EPackRole::Pin) Pin = Order;
                else Flank = Order;
            }
        }
        auto& Player = *AI->PackTarget.Get();
        const auto& Authority = UGHConstructionComponent::BuildAuthority;
        if (!TestTrue(TEXT("专服建造入口可用"), Authority.IsBound())) return true;
        FGHBuildRequest Input, Quote;
        Input.Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50.;
        FConstructionPlan Plan;
        int32 PieceId = 0;
        const auto Commit = [&]
        {
            const auto Result = Authority.Execute(Player, Quote, PieceId);
            return Result && *Result == EPlacement::Ready;
        };
        if (!Run->Flank)
        {
            if (!Pin || !Flank) return false;
            Run->Pin = Pin->OrderId;
            Run->Flank = Flank->OrderId;
            const FVector Up = Game->Planet().Frame().UpAt(Flank->GoalCm);
            // 在侧翼落点立一根两米方材。由实际玩家的预览、计费与权威建造入口产生实体碰撞。
            Input.Aim = (Flank->GoalCm - Up * AGHWildBeast::BodyHeight - Input.Eye).GetSafeNormal();
            Input.Spec.Material = 1;
            Input.Spec.Shape = EGHShape::Rod2;
            if (!TestTrue(TEXT("封锁侧翼位置"), Player.Construction().PreviewStock(Input, Plan, Quote, nullptr, nullptr, nullptr, true) == EPlacement::Ready &&
                Plan.Added.Num() == 1 && Commit())) return true;
            Run->Wall = Plan.Added[0].Pose().GetLocation();
            Run->Revision = Game->Planet().Structures().Revision();
            return false;
        }
        if (!Run->bRemoved)
        {
            if (!TestTrue(TEXT("建筑修订后保留牵制，撤销不可达的侧翼"),
                Pin && Pin->OrderId == Run->Pin && !Flank)) return true;
            Input.Action = EGHBuildAction::Dismantle;
            Input.Aim = (Run->Wall - Input.Eye).GetSafeNormal();
            if (!TestTrue(TEXT("拆除障碍"), Player.Construction().PreviewStock(Input, Plan, Quote, nullptr, nullptr, nullptr, true) == EPlacement::Ready &&
                Commit() &&
                Game->Planet().Structures().Revision() > Run->Revision)) return true;
            Run->bRemoved = true;
            return false;
        }
        if (!TestTrue(TEXT("通路恢复后重发侧翼指派"), Pin && Flank && Pin->OrderId == Run->Pin &&
            Flank->OrderId != Run->Flank && Pin->Member.Number != Flank->Member.Number)) return true;
        UE_LOG(LogTemp, Display, TEXT("ServerPackHunt OK pin=%d flank=%d blocked=%d reopened=%d"),
            Pin->Member.Number, Flank->Member.Number, Run->Revision, AI->PackBuildingRevision);
        return true;
    }));
    return true;
}
#endif
