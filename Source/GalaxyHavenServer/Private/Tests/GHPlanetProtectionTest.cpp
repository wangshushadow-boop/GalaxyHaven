#include "Planet/GHPlanetCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildAuthority.h"
#include "Engine/Engine.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourneyService.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetProtectionTest, "GalaxyHaven.Server.PlanetProtection",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetProtectionTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("需要空专服"), World)) return false;
    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector)
    {
        using namespace GH::Planet;
        auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
        const auto& Sites = Planet.Terrain()->Landmarks();
        const FVector Center = Planet.Frame().ToWorld(Sites.Plateau);
        const FVector Offset = FVector::ForwardVector * (SafeRadiusCm + 20.);
        TestTrue(TEXT("服务站和星港受保护"), Protected(*World, Planet.Frame().ToWorld(Sites.Service)) &&
            Protected(*World, Planet.Frame().ToWorld(Sites.Port)));
        TestTrue(TEXT("主星全域保护，资源星只保护航站"), !CanBuild(*World) &&
            Protected(*World, Center + Offset) == (Role(*World) == EGHPlanetRole::Hub));
        TestTrue(TEXT("射线穿越和笔刷擦边都要拒绝"), CrossesProtected(*World, Center - Offset, Center + Offset) &&
            Protected(*World, Center + Offset, 21.));

        const int32 Revision = Planet.Revision();
        bool bCharged = false;
        const auto Brush = Planet.Terrain()->PlanBrush(ETool::Dig, Sites.Plateau, FVector::DownVector, 0);
        FText Error;
        TestTrue(TEXT("实际改动触及保护区时不扣料也不修改地表"), !Brush.Samples.IsEmpty() &&
            Planet.CommitBrush(Brush, [&]{ bCharged = true; return true; }, &Error).IsEmpty() &&
            !Error.IsEmpty() && !bCharged && Planet.Revision() == Revision);

        auto* PC = World->SpawnActor<APlayerController>();
        auto* Pawn = World->SpawnActor<AGHExplorerCharacter>(Center + Sites.Plateau.GetSafeNormal() * 350., FRotator::ZeroRotator);
        ON_SCOPE_EXIT
        {
            if (IsValid(Pawn)) Pawn->Destroy();
            if (IsValid(PC)) PC->Destroy();
        };
        if (!TestTrue(TEXT("在安全区创建临时玩家"), PC && Pawn && Protected(*World, Pawn->GetActorLocation()))) return false;
        auto* Bag = NewObject<UGHInventoryComponent>(PC);
        Bag->RegisterComponent();
        Bag->RestorePlayer({});
        auto* Session = NewObject<UGHPlayerSession>(PC);
        Session->RegisterComponent();
        Session->RestorePlayer({});
        PC->Possess(Pawn);

        const int32 Stock = Bag->GetSnapshot().Revision;
        Bag->ServerBuildChest(FGHActorIntent::From(Bag->GetOwner()), Stock, Bag->ChestCost());
        TestTrue(TEXT("直接申请私人箱子不生效"), !Bag->HasChest() && !Bag->ChestOption().Available());
        FGHBuildRequest Build;
        Build.Aim = FVector::ForwardVector;
        int32 Piece = 0;
        const FGHActorAuthority Builder(*Pawn);
        for (auto Action : {EGHBuildAction::Place, EGHBuildAction::Blast, EGHBuildAction::Block, EGHBuildAction::Blueprint})
        {
            Build.Action = Action;
            const auto Status = FGHBuildAuthority::Submit(Builder, Build, Piece);
            TestTrue(TEXT("公共星球返回禁建原因，不误报动作冲突或遮挡"),
                Status && *Status == GH::Building::EPlacement::PlanetRestricted);
        }
        Build.Action = EGHBuildAction::Release;
        Build.WinchSerial = Pawn->WinchTool()->State().Serial;
        const auto Release = FGHBuildAuthority::Submit(Builder, Build, Piece);
        TestTrue(TEXT("解除绞盘不受禁建影响，空绞盘仍按无效请求处理"),
            Release && *Release == GH::Building::EPlacement::Invalid && !Piece && Bag->GetSnapshot().Revision == Stock);
        FGHJourneyRequest Attack;
        Attack.Action = EGHAction::Charge;
        Attack.Id = 1;
        Attack.Motion.Capture(*Pawn);
        Attack.Motion.PressEntry = Pawn->Hands().HeldEntry();
        TestTrue(TEXT("禁止蓄力，无残留动作或扣料"), FGHJourneyService::Decide(*Session, Attack) == EGHResult::Blocked &&
            !Pawn->Actions().AuthorityFrame().PressId && Bag->GetSnapshot().Revision == Stock);
        using Site = EGHStationSite;
        using Station = AGHFieldStation;
        const auto* Service = Station::StationAt(*World, Site::Service);
        const auto* Port = Station::StationAt(*World, Site::Port);
        const auto* Training = Station::StationAt(*World, Site::Training);
        if (!TestTrue(TEXT("重开复用本星服务站和星港"), Service && Port && Station::Ready(*World) &&
            Station::Prepare(*World) && Station::StationAt(*World, Site::Service) == Service &&
            Station::StationAt(*World, Site::Port) == Port && Service != Port)) return false;
        const auto StandAt = [&](const AGHFieldStation& Target)
        {
            const auto Foot = Target.GetActorLocation();
            Pawn->SetActorLocationAndRotation(Foot + Target.GetActorUpVector() * 110. -
                Target.GetActorRightVector() * 140., Target.GetActorRotation(), false, nullptr, ETeleportType::TeleportPhysics);
        };
        StandAt(*Service);
        FGHJourneyRequest Request;
        Request.Id = 2;
        Request.Motion.Capture(*Pawn);
        if (!TestTrue(TEXT("柜台可打开但不可登船或召唤"),
            !Station::AtPort(*Pawn) && !Station::AtTraining(*Pawn) &&
            FGHJourneyService::Decide(*Session, Request) == EGHResult::Success &&
            Session->State().Camp.Get() == Service)) return false;
        const auto Journal = Session->State().Revision;
        for (auto Command : {EGHAction::Harvest, EGHAction::Mine, EGHAction::BuildMill, EGHAction::Hunt})
        {
            ++Request.Id;
            Request.Action = Command;
            Request.Journal = Journal;
            TestTrue(TEXT("公共服务站拒绝采集、建厂和召唤，保留库存与进度"),
                FGHJourneyService::Decide(*Session, Request) != EGHResult::Success &&
                Session->State().Revision == Journal && Bag->GetSnapshot().Revision == Stock);
        }
        StandAt(*Port);
        Request.Action = EGHAction::Open;
        TestTrue(TEXT("星港可登船，已连接的服务站仍需重新靠近"),
            Station::AtPort(*Pawn) && !Service->InReach(*Pawn) && !Station::Nearby(*Pawn) &&
            FGHJourneyService::Decide(*Session, Request) == EGHResult::TooFar);
        if (Role(*World) == EGHPlanetRole::Hub)
            TestNull(TEXT("主星不生成训练场"), Training);
        else if (TestNotNull(TEXT("资源星具有训练场"), Training))
        {
            for (const auto Tool : {ETool::Dig, ETool::Fill})
            {
                const auto Edit = Planet.Terrain()->PlanBrush(Tool, Sites.Training, -Sites.Training.GetSafeNormal(), MAX_int32);
                Error = FText::GetEmpty();
                TestTrue(TEXT("训练场拒绝挖填，不消耗资源或修改地表"),
                    !Edit.Samples.IsEmpty() && Planet.CommitBrush(Edit, [&]{ bCharged = true; return true; }, &Error).IsEmpty() &&
                    !Error.IsEmpty() && !bCharged && Planet.Revision() == Revision);
            }
            StandAt(*Training);
            TestTrue(TEXT("训练场在保护区外，不能远程交易或登船"),
                Station::AtTraining(*Pawn) && !Service->InReach(*Pawn) && !Station::AtPort(*Pawn));
        }
        return true;
    });
}
#endif
