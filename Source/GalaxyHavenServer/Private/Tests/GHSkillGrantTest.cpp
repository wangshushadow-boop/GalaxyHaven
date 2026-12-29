#include "Abilities/GHSkillCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/PlayerController.h"
#include "Journey/GHJourneyPlans.h"
#include "Journey/GHJourneyService.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Tests/GHWildTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSkillGrantTest, "GalaxyHaven.Server.SkillGrant",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSkillGrantTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("需要开启技能测试表的专服"), World)) return false;

    return GH::WildlifeTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        using A = EGHAction;
        using R = EGHResult;
        constexpr int32 LightStep = 3091, Prospecting = 3093;
        const auto& Catalog = World->GetGameState<AGHGalaxyGameState>()->Catalogs().Skills();
        if (!TestTrue(TEXT("测试表同时提供位移和被动技能"), Catalog.Find(Prospecting) &&
            !Catalog.Find(Prospecting)->Supports(EGHAction::Dash) && Catalog.Find(LightStep))) return false;

        auto* PC = World->SpawnActor<APlayerController>();
        auto* Pawn = World->SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
        auto* Camp = World->SpawnActor<AGHFieldStation>(Origin + FVector(135, 0, -95), FRotator::ZeroRotator);
        AGHPlanetCharacter* Replacement = nullptr;
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Pawn, Replacement, PC, Camp})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("创建营地和玩家"), PC && Pawn && Camp)) return false;
        auto* Session = NewObject<UGHPlayerSession>(PC);
        Session->RegisterComponent();
        FGHSessionSnapshot Saved;
        Saved.Camp = Camp;
        Saved.Journal.Wallet.Balance = 50;
        Session->RestorePlayer(MoveTemp(Saved));
        PC->Possess(Pawn);
        if (!TestTrue(TEXT("测试角色可访问营地"), Session->IsBound() && Camp->InReach(*Pawn))) return false;

        const auto& Journal = Session->State();
        int32 Sequence = 0;
        const auto Request = [&](A Action, int32 Id)
        {
            FGHJourneyRequest Intent;
            Intent.Id = ++Sequence;
            Intent.Action = Action;
            Intent.Journal = Journal.Revision;
            Intent.DefinitionId = Id;
            Intent.CatalogVersion = Catalog.Version;
            Intent.PriceVersion = GH::Journey::QuoteVersion(Action, World, Catalog.Version);
            if (Action == A::Dash)
            {
                Intent.Motion.Fighter = Pawn;
                Intent.Motion.Life = Pawn->Actions().Life();
            }
            return FGHJourneyService::Decide(*Session, Intent);
        };

        // 预先占用 GAS 编号，令真实购买通过资格和余额检查、在授予处失败。
        const int32 Before = Journal.Revision;
        if (!TestTrue(TEXT("授予失败时保留余额、技能簿和版本"), Pawn->GrantSkill(LightStep) &&
            Request(A::Learn, LightStep) == R::Blocked && Journal.Wallet.Balance == 50 &&
            Journal.Skills.Learned.IsEmpty() && Journal.Revision == Before)) return false;
        if (!TestTrue(TEXT("购买被动技能只收费一次"), Request(A::Learn, Prospecting) == R::Success &&
            Request(A::Learn, Prospecting) == R::Already && Journal.Wallet.Balance == 47 &&
            Journal.Revision == Before + 1 && Journal.Skills.Knows(Prospecting) &&
            Pawn->HasSkill(Prospecting) && !Pawn->KnowsDash(Prospecting))) return false;
        TestTrue(TEXT("拒绝伪造的位移施放"), Request(A::Dash, Prospecting) == R::Invalid &&
            !Pawn->TryDash(Prospecting) && Journal.Wallet.Balance == 47 && Journal.Revision == Before + 1);

        int64 Balance = 47;
        for (const int32 Id : {GH::Skills::DefaultDash, 3002, 3003})
        {
            const auto* Skill = Catalog.Find(Id);
            if (!TestTrue(TEXT("正式位移技能均可学习"), Skill && Skill->Supports(EGHAction::Dash) &&
                Request(A::Learn, Id) == R::Success && Pawn->KnowsDash(Id))) return false;
            Balance -= Skill->LearnPrice;
        }
        Replacement = World->SpawnActor<AGHPlanetCharacter>(Origin + FVector(0, 150, 0), FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("创建新角色"), Replacement)) return false;
        PC->Possess(Replacement);
        TestTrue(TEXT("换角只恢复技能簿内的能力，不重复扣费"), PC->GetPawn() == Replacement &&
            Replacement->HasSkill(Prospecting) && !Replacement->KnowsDash(Prospecting) &&
            !Replacement->TryDash(Prospecting) && !Replacement->HasSkill(LightStep) &&
            Replacement->KnowsDash(GH::Skills::DefaultDash) && Replacement->KnowsDash(3002) &&
            Replacement->KnowsDash(3003) && Journal.Skills.Learned.Num() == 4 &&
            Journal.Wallet.Balance == Balance && Journal.Revision == Before + 4);
        return true;
    });
}
#endif
