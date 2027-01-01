#include "Tests/GHWorkTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWorkBoard.h"
#include "AI/GHWorkRoute.h"
#include "Components/BoxComponent.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SmartObjectComponent.h"
#include "Tests/GHWorkRequest.h"

bool GH::WorkTests::CheckTravel(FAutomationTestBase& Test, AGHFieldStation& Camp, AGHPlanetCharacter& Owner)
{
    auto* Board = FGHWorkBoard::Find(Camp.GetWorld());
    const FGHActorAuthority Employer(Owner);
    auto* Session = Employer.BoundSession();
    const auto* Bag = UGHInventoryComponent::ForPlayer(Owner);
    if (!Test.TestTrue(TEXT("多工人测试雇主就绪"), Board && Session && Bag)) return false;
    const int32 Revision = Bag->GetSnapshot().Revision;
    using FRoute = GH::AI::FWorkRoute;
    struct FTrip
    {
        FRoute Route;
        AGHPlanetCharacter* Worker = nullptr;
        TOptional<FWorkTicket> Ticket;
    } Trips[2];
    ON_SCOPE_EXIT
    {
        for (auto& Trip : Trips)
            if (IsValid(Trip.Worker)) Trip.Worker->Destroy();
    };

    // 单独统计创建、选路、签发任务和首次移动输入。障碍夹具与等待模拟帧不计入。
    const double Start = FPlatformTime::Seconds();
    int32 Probes = 0;
    for (auto& Trip : Trips)
    {
        Trip.Worker = Trip.Route.Spawn(Camp);
        if (!Test.TestNotNull(TEXT("两条可用的出发路线"), Trip.Worker)) return false;
        auto& Worker = *Trip.Worker;
        Trip.Ticket = Board->Authorize(Employer, Worker, Camp, EGHAction::StartRecipe, SawPlank);
        if (!Test.TestTrue(TEXT("在途没有占位，移动输入沿球面切向"), Trip.Ticket && Board->IsApproaching(*Trip.Ticket) &&
            !Worker.GetController() && Trip.Route.Advance(Worker, .016f) == FRoute::EStep::Moving &&
            !Camp.FindComponentByClass<USmartObjectComponent>())) return false;
        const auto Input = Worker.ConsumeMovementInputVector();
        if (!Test.TestTrue(TEXT("工人沿用角色重力和移动组件"), Input.IsNormalized() &&
            FMath::Abs(Input.Dot(Worker.GetCharacterMovement()->GetGravityDirection())) < .001)) return false;
        Probes += Trip.Route.Probes;
    }
    const double CostUs = (FPlatformTime::Seconds() - Start) * 1.e6;
    UE_LOG(LogTemp, Display, TEXT("ServerWorkTravel workers=2 probes=%d dispatch_us=%.3f"), Probes, CostUs);

    auto& First = Trips[0];
    if (!Test.TestTrue(TEXT("中途撤单后旧票不能认领"), Board->Revoke(*Session, First.Ticket->JobId) &&
        !Board->TryClaim(First.Ticket->JobId, *First.Worker))) return false;

    // 到达点突然被封住。短时停顿不寻路，持续受阻只重查直达和两侧，不申请工位。
    auto& Last = Trips[1];
    auto* Wall = NewObject<UBoxComponent>(&Camp);
    ON_SCOPE_EXIT { Wall->DestroyComponent(); };
    Wall->SetGenerateOverlapEvents(false);
    Wall->SetBoxExtent(FVector(80., 80., 160.));
    Wall->SetWorldLocation(Last.Route.Goal);
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Wall->SetCollisionResponseToAllChannels(ECR_Block);
    Wall->RegisterComponent();
    const int32 Before = Last.Route.Probes;
    return Test.TestTrue(TEXT("无路停止、无额外占位或材料消耗"),
        Last.Route.Advance(*Last.Worker, .1f) == FRoute::EStep::Moving && Last.Route.Probes == Before &&
        Last.Route.Advance(*Last.Worker, .4f) == FRoute::EStep::Blocked && Last.Route.Probes == Before + 3 &&
        Board->Revoke(*Session, Last.Ticket->JobId) && !Camp.FindComponentByClass<USmartObjectComponent>() &&
        Bag->GetSnapshot().Revision == Revision && !Camp.IsOperating());
}
#endif
