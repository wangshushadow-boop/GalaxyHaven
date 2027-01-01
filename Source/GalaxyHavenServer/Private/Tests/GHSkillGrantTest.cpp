#include "Abilities/GHSkillCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourneyService.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSkillGrantTest, "GalaxyHaven.Server.SkillGrant",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSkillGrantTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("需要开启技能测试表的专服"), World)) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        using A = EGHAction;
        using R = EGHResult;
        constexpr int32 LightStep = 3091, Prospecting = 3093;
        const auto& Catalog = World->GetGameState<AGHGalaxyGameState>()->Catalogs().Skills();
        if (!TestTrue(TEXT("测试表同时提供位移和被动技能"), Catalog.Find(Prospecting) &&
            !Catalog.Find(Prospecting)->Supports(EGHAction::Dash) && Catalog.Find(LightStep))) return false;

        auto* PC = World->SpawnActor<AGHInventoryPlayerController>();
        auto* Other = World->SpawnActor<APlayerController>();
        auto* Pawn = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
        auto* Camp = World->SpawnActor<AGHFieldStation>(Origin + FVector(135, 0, -95), FRotator::ZeroRotator);
        AGHPlanetCharacter* Replacement = nullptr;
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Pawn, Replacement, PC, Other, Camp})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("创建营地和玩家"), PC && Other && Pawn && Camp)) return false;
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
        if (!TestTrue(TEXT("控制器包含背包和角色会话"), Bag && Session)) return false;
        Bag->RestorePlayer({});
        const auto BoundTo = [Bag](AGHPlanetCharacter& Actor)
        {
            return UGHInventoryComponent::ForPlayer(Actor) == Bag &&
                Bag->WearChanged.IsBoundToObject(&Actor.Hands()) &&
                (Actor.Ranged() ? Bag->ArrowAvailabilityChanged.IsBoundToObject(Actor.Ranged()) :
                    !Bag->ArrowAvailabilityChanged.IsBound()) &&
                Actor.Hands().Worn() == Bag->GetSnapshot().Layout.Worn();
        };
        FGHSessionSnapshot Saved;
        ON_SCOPE_EXIT { Session->ReleasePlayer(Saved); };
        Saved.Camp = Camp;
        Saved.Journal.Wallet.Balance = 50;
        Session->RestorePlayer(MoveTemp(Saved));
        PC->Possess(Pawn);
        if (!TestTrue(TEXT("测试角色可访问营地"), Session->IsBound() && Camp->InReach(*Pawn))) return false;

        if (!TestTrue(TEXT("玩家接管只绑定本人装备，不接受 AI 配装"),
            !Pawn->Hands().EquipLoadout(GH::Pack::EEntry::Sword, {}) && BoundTo(*Pawn))) return false;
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
            Intent.PriceVersion = GH::Offers::QuoteVersion(Action, World, Catalog.Version);
            Intent.Motion.Capture(*Pawn);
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
            !Pawn->TryDash(FGHActorAuthority(*Pawn), *Catalog.Find(Prospecting)) &&
            Journal.Wallet.Balance == 47 && Journal.Revision == Before + 1);

        int64 Balance = 47;
        for (const int32 Id : {GH::Skills::DefaultDash, 3002, 3003})
        {
            const auto* Skill = Catalog.Find(Id);
            if (!TestTrue(TEXT("正式位移技能均可学习"), Skill && Skill->Supports(EGHAction::Dash) &&
                Request(A::Learn, Id) == R::Success && Pawn->KnowsDash(Id))) return false;
            Balance -= Skill->LearnPrice;
        }
        // 重绑原角色保留已购技能的冷却，移除购买失败时预先占用的能力。
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const int32 Dash = GH::Skills::DefaultDash;
        if (!TestTrue(TEXT("购买后按真实请求施放疾步"), Request(A::Dash, Dash) == R::Success &&
            Pawn->DashCooldownMs(Dash) > 0)) return false;
        const int64 Cooldown = Pawn->DashCooldownMs(Dash);
        const int32 Stamina = Pawn->Stamina();
        FGHJourneyRequest Prior;
        Prior.Action = A::Dash;
        Prior.DefinitionId = Dash;
        Prior.CatalogVersion = Catalog.Version;
        Prior.Motion.Capture(*Pawn);
        PC->UnPossess();
        if (!TestTrue(TEXT("释放控制时解除两个订阅，保留背包"),
            !Bag->WearChanged.IsBound() && !Bag->ArrowAvailabilityChanged.IsBound() &&
            !UGHInventoryComponent::ForPlayer(*Pawn) && Bag->GetSnapshot().Revision > 0)) return false;
        PC->Possess(Pawn);
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        if (!TestTrue(TEXT("同一玩家重绑保留共有技能、体力和冷却"), BoundTo(*Pawn) &&
            Pawn->Stamina() == Stamina && Pawn->HasSkill(Prospecting) &&
            Pawn->KnowsDash(Dash) && !Pawn->HasSkill(LightStep) && Pawn->DashCooldownMs(Dash) == Cooldown &&
            Request(A::Dash, Dash) == R::Cooldown && Journal.Wallet.Balance == Balance &&
            Journal.Revision == Before + 4)) return false;

        Prior.Id = ++Sequence;
        if (!TestTrue(TEXT("同人同角色同生命重新接管，旧控制期的首次请求仍须拒绝"),
            Prior.Motion.Life == Pawn->Actions().Life() && Prior.Motion.Control != Pawn->ControlId() &&
            FGHJourneyService::Decide(*Session, Prior) == R::Stale && Pawn->Stamina() == Stamina &&
            Pawn->DashCooldownMs(Dash) == Cooldown)) return false;

        auto& Moves = Pawn->Actions();
        if (!TestTrue(TEXT("新控制期开始一次蓄力"), Moves.Press(++Sequence, nullptr))) return false;
        Prior.Motion.ChargeId = Sequence;
        Prior.DefinitionId = Prior.CatalogVersion = 0;
        for (auto Action : {A::CancelCharge, A::ReleaseCharge})
        {
            Prior.Action = Action;
            Prior.Id = ++Sequence;
            if (!TestTrue(TEXT("旧控制期的取消和松键不得清空同编号的新按压"),
                FGHJourneyService::Decide(*Session, Prior) == R::Stale &&
                Moves.AuthorityFrame().PressId == Prior.Motion.ChargeId)) return false;
        }
        Moves.CancelPress(Prior.Motion.ChargeId);

        // 原地换绑不走 Possess。只替换一项技能，未变的技能不得重新计费或刷新冷却。
        const FGHActionEpoch PriorBinding(*Pawn);
        FGHPlayerInventory Stock;
        Session->ReleasePlayer(Saved);
        Bag->ReleasePlayer(Stock);
        Saved.Journal.Skills.Learned.Remove(3003);
        Saved.Journal.Skills.RecordLearning(LightStep);
        Bag->RestorePlayer(MoveTemp(Stock));
        Session->RestorePlayer(MoveTemp(Saved));
        if (!TestTrue(TEXT("同角色同生命换绑自动恢复装备与技能，旧技能失效，共有技能保留冷却"),
            !PriorBinding.Matches(*Pawn) && PriorBinding.Life == Moves.Life() && BoundTo(*Pawn) &&
            !Pawn->HasSkill(3003) && Request(A::Dash, 3003) == R::NotReady &&
            Pawn->HasSkill(Prospecting) && Pawn->DashCooldownMs(Dash) == Cooldown &&
            Request(A::Dash, Dash) == R::Cooldown && Pawn->Stamina() == Stamina &&
            Pawn->KnowsDash(LightStep) && Request(A::Dash, LightStep) == R::Success &&
            Pawn->DashCooldownMs(LightStep) > 0 && Pawn->Stamina() == Stamina - Catalog.Find(LightStep)->StaminaCost(Journal.Quest) &&
            Journal.Wallet.Balance == Balance)) return false;

        Replacement = World->SpawnActor<AGHPlanetCharacter>(Origin + FVector(0, 150, 0), FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("创建新角色"), Replacement)) return false;
        PC->Possess(Replacement);
        if (!TestTrue(TEXT("换到轻装角色只绑定穿戴，恢复技能簿且不重复扣费"), PC->GetPawn() == Replacement &&
            !Replacement->Ranged() && BoundTo(*Replacement) && !Replacement->IsDrawingBow() &&
            Replacement->HasSkill(Prospecting) && !Replacement->KnowsDash(Prospecting) &&
            !Replacement->TryDash(FGHActorAuthority(*Replacement), *Catalog.Find(Prospecting)) &&
            Replacement->KnowsDash(LightStep) && !Replacement->HasSkill(3003) &&
            Replacement->KnowsDash(GH::Skills::DefaultDash) && Replacement->KnowsDash(3002) &&
            Journal.Skills.Learned.Num() == 4 &&
            Journal.Wallet.Balance == Balance && Journal.Revision == Before + 4)) return false;

        Bag->UnbindEquipment(*Pawn);
        if (!TestTrue(TEXT("旧角色迟到解绑不影响新角色"), BoundTo(*Replacement))) return false;
        FGHJourneyRequest Old;
        Old.Action = A::Dash;
        Old.DefinitionId = Dash;
        Old.CatalogVersion = Catalog.Version;
        Old.Journal = Journal.Revision;
        Old.Motion.Capture(*Pawn);
        Old.Id = ++Sequence;
        if (!TestTrue(TEXT("相同生命代次的旧角色不能施放"),
            FGHJourneyService::Decide(*Session, Old) == R::Stale)) return false;
        Old.Motion.Capture(*Replacement);
        --Old.Motion.Life;
        Old.Id = ++Sequence;
        if (!TestTrue(TEXT("上一条生命的施放不消耗当前技能"),
            FGHJourneyService::Decide(*Session, Old) == R::Stale && !Replacement->DashCooldownMs(Dash))) return false;

        auto* OtherSession = NewObject<UGHPlayerSession>(Other);
        OtherSession->RegisterComponent();
        int32 Rebindings = 0;
        OtherSession->OnRebound.BindLambda([&]{ ++Rebindings; });
        ON_SCOPE_EXIT { OtherSession->OnRebound.Unbind(); };
        FGHSessionSnapshot Second;
        Second.Journal.Skills.RecordLearning(Dash);
        Second.Journal.Skills.RecordLearning(LightStep);
        OtherSession->RestorePlayer(MoveTemp(Second));
        Other->Possess(Pawn);
        if (!TestTrue(TEXT("换人后只授予新技能簿，共有技能不继承旧冷却"), Other->GetPawn() == Pawn &&
            Pawn->KnowsDash(Dash) && !Pawn->DashCooldownMs(Dash) && Pawn->KnowsDash(LightStep) && !Pawn->DashCooldownMs(LightStep) &&
            !Pawn->HasSkill(Prospecting) && !Pawn->HasSkill(3002) && !Pawn->HasSkill(3003) &&
            Replacement->HasSkill(Prospecting) && BoundTo(*Replacement) &&
            !UGHInventoryComponent::ForPlayer(*Pawn) && Journal.Wallet.Balance == Balance)) return false;

        Other->UnPossess();
        OtherSession->ReleasePlayer(Second);
        TestEqual(TEXT("首次绑定和解绑不触发换绑通知"), Rebindings, 0);
        constexpr int32 Retired = 3100;
        Second.Journal.Skills.RecordLearning(Retired);
        OtherSession->RestorePlayer(MoveTemp(Second));
        Other->Possess(Pawn);
        if (!TestTrue(TEXT("下架技能保留学习记录，不影响其他能力恢复"), !Catalog.Find(Retired) &&
            OtherSession->State().Skills.Knows(Retired) && !Pawn->HasSkill(Retired) &&
            Pawn->KnowsDash(Dash) && Pawn->KnowsDash(LightStep))) return false;

        Other->UnPossess();
        OtherSession->ReleasePlayer(Second);
        Second.Journal.Skills.RecordLearning(MAX_int32);
        OtherSession->RestorePlayer(MoveTemp(Second));
        TestEqual(TEXT("每次重新绑定仅通知一次"), Rebindings, 2);
        AddExpectedError(TEXT("技能簿恢复失败"), EAutomationExpectedErrorFlags::Contains, 1);
        Other->Possess(Pawn);
        TestTrue(TEXT("无法授予的技能必须报告，不能遗留部分能力或修改技能簿"),
            !Pawn->HasSkill(Dash) && !Pawn->HasSkill(LightStep) && OtherSession->State().Skills.Learned.Num() == 4);
        return true;
    });
}
#endif
