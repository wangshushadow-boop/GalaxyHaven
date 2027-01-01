#include "AI/GHPackCoordinator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPackCoordinatorTest, "GalaxyHaven.Server.PackCoordinator",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPackCoordinatorTest::RunTest(const FString&)
{
    using namespace GH::AI;
    using P = EGHWildPhase;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专用服世界"), World)) return false;

    const auto* Game = World->GetGameState<AGHGalaxyGameState>();
    if (!TestTrue(TEXT("专服地形就绪"), Game && Game->Planet().Terrain())) return false;
    const FVector Origin = GH::PlanetTests::StageOrigin(Game->Planet(), 300.);
    auto* Scene = World->SpawnActor<AGHHomeScene>();
    auto* Controller = World->SpawnActor<APlayerController>();
    auto* OtherController = World->SpawnActor<APlayerController>();
    auto* Player = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
    auto* Other = World->SpawnActor<AGHExplorerCharacter>(Origin + FVector(0,800,0), FRotator::ZeroRotator);
    auto* A = World->SpawnActor<AGHWildBeast>(Origin + FVector(-500,0,0), FRotator::ZeroRotator);
    auto* B = World->SpawnActor<AGHWildBeast>(Origin + FVector(500,0,0), FRotator::ZeroRotator);
    ON_SCOPE_EXIT
    {
        for (AActor* Actor : TArray<AActor*>{Player, Other, Controller, OtherController, A, B, Scene})
            if (IsValid(Actor)) Actor->Destroy();
    };
    if (!TestTrue(TEXT("创建狼群与目标"), Scene && Controller && OtherController && Player && Other &&
        IsValid(A) && IsValid(B))) return false;
    Controller->Possess(Player);
    OtherController->Possess(Other);
    const FGHActorIntent Target(*Player), Second(*Other);
    auto Stale = Target;
    ++Stale.Life;
    A->Number = 1;
    B->Number = 2;
    A->SetPhase(P::Chase, Player);
    B->SetPhase(P::Chase, Player);
    FPackMember Members[] = {{A, A->Encounter(), 1, A->GetActorLocation(), true},
                             {B, B->Encounter(), 2, B->GetActorLocation(), true}};
    const FVector Pin = Origin + FVector(-100,0,0);
    const FVector Flank = Origin + FVector(0,200,0);
    FPackSlot Slots[] = {{2, EPackRole::Pin, Pin, 100.}, {1, EPackRole::Flank, Flank, 100.},
                         {1, EPackRole::Pin, Pin, 100.}, {2, EPackRole::Flank, Flank, 100.}};

    FPackCoordinator Pack;
    Pack.Start(*Scene, 1);
    Pack.Update(MakeArrayView(Members, 1), 10.);
    TestTrue(TEXT("未编组成员不能上报或预警"), !Pack.Report({Target, Origin, 10., Members[1]}) &&
        !Pack.TryReserveAttack(*B, Target, 0, 10.));
    Pack.Update(Members, 10.);
    TestTrue(TEXT("拒绝错代、过期与未来的目击"), !Pack.Report({Stale, Origin, 10., Members[0]}) &&
        !Pack.Report({Target, Origin, 8., Members[0]}) && !Pack.Report({Target, Origin, 11., Members[0]}));
    TestTrue(TEXT("旧目击不能覆盖最后观测点"), Pack.Report({Target, Origin, 10., Members[0]}) &&
        !Pack.Report({Target, Flank, 9.9, Members[1]}) && Pack.Sighting() && Pack.Sighting()->LastSeenCm == Origin);
    if (!TestTrue(TEXT("同价按编号分工，与输入顺序无关"), Pack.Assign(Slots, 10.).Num() == 2 &&
        Pack.OrderFor(*A) && Pack.OrderFor(*A)->Role == EPackRole::Pin &&
        Pack.OrderFor(*B) && Pack.OrderFor(*B)->Role == EPackRole::Flank)) return false;
    const uint64 OldId = Pack.OrderFor(*A)->OrderId;
    Slots[0].Cost = Slots[1].Cost = 10.;
    Pack.Assign(Slots, 10.1);
    if (!TestTrue(TEXT("仅代价变化保留有效分工"), Pack.OrderFor(*A) && Pack.OrderFor(*A)->OrderId == OldId)) return false;
    const auto Previous = *Pack.OrderFor(*A);
    const uint64 Pending[] = {OldId};
    Pack.Assign(MakeArrayView(Slots, 2), 10.15, Pending);
    TestTrue(TEXT("预算不足时不抢占待复查的角色，不移动或延长原指派"), Pack.OrderFor(*A) &&
        Pack.OrderFor(*A)->OrderId == Previous.OrderId && Pack.OrderFor(*A)->GoalCm == Previous.GoalCm &&
        Pack.OrderFor(*A)->ExpiresAt == Previous.ExpiresAt && !Pack.OrderFor(*B));
    Pack.Assign(MakeArrayView(Slots, 2), 10.2);
    if (!TestTrue(TEXT("原路线封闭时互换角色"), Pack.OrderFor(*A) && Pack.OrderFor(*B) &&
        Pack.OrderFor(*A)->Role == EPackRole::Flank && Pack.OrderFor(*B)->Role == EPackRole::Pin)) return false;
    const uint64 NewId = Pack.OrderFor(*A)->OrderId;
    const uint64 PinId = Pack.OrderFor(*B)->OrderId;
    TestTrue(TEXT("过期分工、错代和跳过当前分工均无效"), !Pack.TryReserveAttack(*A, Target, OldId, 10.2) &&
        !Pack.TryReserveAttack(*A, Stale, NewId, 10.2) && !Pack.TryReserveAttack(*A, Target, 0, 10.2));
    const auto First = Pack.TryReserveAttack(*A, Target, NewId, 10.2);
    if (!TestTrue(TEXT("同目标只准一只预警"), First && !Pack.TryReserveAttack(*B, Target, PinId, 10.2))) return false;
    auto Wrong = *First;
    Wrong.OrderId = OldId;
    TestTrue(TEXT("错误令牌不释放，起招失败原令牌只释放一次"), !Pack.Release(Wrong) &&
        Pack.Release(*First) && !Pack.Release(*First));
    const auto Active = Pack.TryReserveAttack(*A, Target, NewId, 10.2);
    if (!TestTrue(TEXT("原分工可重试"), Active.IsSet())) return false;
    A->SetPhase(P::Windup, Player);
    Members[0].bAvailable = false;
    Pack.Update(Members, 12.);
    TestTrue(TEXT("目击和分工已过期，仍有效的预警不能重复授权"), !Pack.Sighting() &&
        !Pack.OrderFor(*B) && !Pack.Release(*Active) && !Pack.TryReserveAttack(*B, Target, 0, 12.));
    B->SetPhase(P::Chase, Other);
    Pack.Report({Second, Other->GetActorLocation(), 12., Members[1]});
    Pack.Assign(Slots, 12.);
    if (!TestTrue(TEXT("新目标不覆盖已预警对象"), A->Target() == Player && !Pack.OrderFor(*A) &&
        Pack.OrderFor(*B))) return false;
    const auto Different = Pack.TryReserveAttack(*B, Second, Pack.OrderFor(*B)->OrderId, 12.);
    TestTrue(TEXT("另一目标有独立名额"), Different && Pack.Release(*Different));
    A->SetPhase(P::Chase, Player);
    A->StaggerUntil = 13.;
    B->SetPhase(P::Chase, Player);
    Pack.Update(Members, 12.1);
    TestTrue(TEXT("硬直未结束不能起招"), !Pack.TryReserveAttack(*A, Target, 0, 12.1));
    A->StaggerUntil = 0.;
    const auto Recovered = Pack.TryReserveAttack(*A, Target, 0, 12.1);
    if (!TestTrue(TEXT("硬直结束当步不必等下一轮分工即可申请名额"), Recovered &&
        !Pack.TryReserveAttack(*B, Target, 0, 12.1) && Pack.Release(*Recovered))) return false;
    const auto AfterInterrupt = Pack.TryReserveAttack(*B, Target, 0, 12.1);
    if (!TestTrue(TEXT("击退后空出名额，迟到释放无效"), AfterInterrupt && !Pack.Release(*Active))) return false;
    Members[0].bAvailable = true;
    Pack.Update(Members, 12.5);
    const auto AfterTimeout = Pack.TryReserveAttack(*A, Target, 0, 12.5);
    if (!TestTrue(TEXT("未起招的遗留许可超时后回收"), AfterTimeout && !Pack.Release(*AfterInterrupt))) return false;
    A->SetPhase(P::Windup, Player);
    A->SetPhase(P::Down);
    Pack.Update(Members, 12.6);
    const auto AfterDeath = Pack.TryReserveAttack(*B, Target, 0, 12.6);
    TestTrue(TEXT("死亡回收许可"), AfterDeath && !Pack.Release(*AfterTimeout) && Pack.Release(*AfterDeath));
    ++A->Generation;
    A->SetPhase(P::Chase, Player);
    Pack.Update(Members, 12.7);
    TestTrue(TEXT("旧成员记录不能驱动重生个体"), !Pack.TryReserveAttack(*A, Target, 0, 12.7));
    Members[0].Encounter = A->Encounter();
    Pack.Update(Members, 12.8);
    Pack.Report({Target, Origin, 12.8, Members[0]});
    Pack.Assign(Slots, 12.8);
    TestTrue(TEXT("新分工优先选总路程小的组合"), Pack.OrderFor(*A) && Pack.OrderFor(*A)->Role == EPackRole::Flank);
    Pack.Assign({}, 12.9);
    const auto Solo = Pack.TryReserveAttack(*A, Target, 0, 12.9);
    if (!TestTrue(TEXT("均不可达时恢复单体行为，仍共享名额"), Solo && !Pack.OrderFor(*A) &&
        !Pack.TryReserveAttack(*B, Target, 0, 12.9))) return false;
    A->SetPhase(P::Windup, Player);
    Pack.Reset();
    TestTrue(TEXT("卸载清除所有状态"), !Pack.IsActive() && !Pack.Sighting() && !Pack.Release(*Solo));
    Pack.Start(*Scene, 1);
    Pack.Update(Members, 13.);
    TestTrue(TEXT("重新编组仍须尊重既有预警"), !Pack.TryReserveAttack(*B, Target, 0, 13.));
    A->SetPhase(P::Chase, Player);
    const auto Reopened = Pack.TryReserveAttack(*A, Target, 0, 13.);
    TestTrue(TEXT("重新编组后旧令牌不可重放"), Reopened && !Pack.Release(*Solo) && Pack.Release(*Reopened));
    const auto Waiting = Pack.TryReserveAttack(*A, Target, 0, 13.);
    if (!TestTrue(TEXT("登记换控前的目击与预警"), Waiting && Pack.Report({Target, Origin, 13., Members[0]}))) return false;
    A->SetPhase(P::Windup, Player);
    Controller->UnPossess();
    Controller->Possess(Player);
    const FGHActorIntent Current(*Player);
    B->SetPhase(P::Chase, Player);
    Pack.Update(Members, 13.1);
    TestTrue(TEXT("换控清除旧目击和许可，旧预警不阻塞重新发现后的攻击"),
        Target.Life == Current.Life && Target.Control != Current.Control && !Pack.Sighting() &&
        !Pack.Release(*Waiting) && !Pack.Report({Target, Origin, 13.1, Members[0]}) &&
        !Pack.TryReserveAttack(*B, Target, 0, 13.1) && Pack.TryReserveAttack(*B, Current, 0, 13.1));
    return true;
}
#endif
