#include "Facility/GHFieldStation.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWorkSelectionTest, "GalaxyHaven.Server.WorkSelection",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWorkSelectionTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        auto* Worker = World->SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
        auto* First = World->SpawnActor<AGHFieldStation>(Origin + FVector(140, 0, -95), FRotator::ZeroRotator);
        auto* Second = World->SpawnActor<AGHFieldStation>(Origin + FVector(0, 320, -95), FRotator::ZeroRotator);
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Worker, First, Second})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("创建工人和两台设施"), Worker && First && Second)) return false;

        FGHJournal Journal;
        for (auto* Station : {First, Second})
        {
            auto& Place = Journal.Production.Places.AddDefaulted_GetRef();
            Place.Id = ++Journal.Revision;
            Place.Station = Station;
            Station->FacilityId = 8001;
        }
        const int32 Earlier = Journal.Production.Places[1].Id, Later = Journal.Production.Places[2].Id;
        const auto Select = [&](int32 Id = INDEX_NONE)
        {
            int32 Selected = INDEX_NONE;
            const auto Choice = GH::Production::WorkOption(Worker, Journal, EGHAction::StartRecipe, 8001, Id, &Selected);
            const auto* Station = Choice.Selected<AGHFieldStation>();
            return Station && Station == GH::Production::OrderStation(Journal, Selected) ? Selected : INDEX_NONE;
        };
        if (!TestTrue(TEXT("两台均可开工，默认选较近的先建工位，明确指定时可选远端"),
            Select(Earlier) == Earlier && Select(Later) == Later && Select() == Earlier)) return false;
        Worker->SetActorLocation(Origin + FVector(0, 200, 0));
        if (!TestTrue(TEXT("移动后按新距离排序，指定工位保持不变"),
            Select() == Later && Select(Earlier) == Earlier)) return false;
        First->Destroy();
        return TestTrue(TEXT("原工位销毁后拒绝指定请求，只有自动查询可选择剩余工位"),
            Select(Earlier) == INDEX_NONE && Select() == Later);
    });
}
#endif
