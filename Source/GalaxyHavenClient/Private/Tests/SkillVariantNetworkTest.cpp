#include "Abilities/GHSkillCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Data/GHOfferCatalog.h"
#include "Players/GHPlayerSession.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/ArcheryInput.h"
#include "Tests/GHCampTest.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Tests/GHPoseReady.h"
#include "Widgets/SViewport.h"

namespace GH::SkillVariantTests
{
    using A = EGHAction;
    using R = EGHResult;
    constexpr int32 LightStep = 3091;
    constexpr int32 Overload = 3092;
    constexpr int32 Prospecting = 3093;

    struct FRun
    {
        FAutomationTestBase& Test;
        const bool bObserver = FParse::Param(FCommandLine::Get(), TEXT("GHJourneyObserver"));
        const double Started = FPlatformTime::Seconds();
        PoseTests::FReadyPair Pair;
        int32 Step = 0;
        int32 Pending = 0;
        int32 ExpectedId = 0;
        R Expected = R::Success;
        bool bReplay = false;
        bool bSawDash = false;
        FVector Start = FVector::ZeroVector;
        int32 Revision = 0;
        int32 CastInstance = 0;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("技能变体 第 %d 步 请求 %d 定义 %d %s"), Step, Pending, ExpectedId, Why));
            return true;
        }

        bool Wait(int32 Id, int32 Definition = 0, R Result = R::Success, bool bRepeat = false)
        {
            if (!Id) return Fail(TEXT("未提交操作"));
            Pending = Id;
            ExpectedId = Definition;
            Expected = Result;
            bReplay = bRepeat;
            ++Step;
            return false;
        }

        bool Click(UGHJourney& Session, A Op, int32 Id, R Result = R::Success)
        {
            auto View = FSlateApplication::Get().GetGameViewport();
            const int32 Previous = Session.LastRequest().Id;
            if (!View) return false;
            if (Id == Prospecting && Camp::HasSkillButton(View.ToSharedRef(), A::Dash, Id))
                return Fail(TEXT("被动技能不应展示施放按钮"));
            if (!Camp::ClickSkill(View.ToSharedRef(), Op, Id)) return false;
            const auto& Request = Session.LastRequest();
            const auto* Game = Session.GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (!Request.Motion.Resolve(Session.GetOwner()) || Request.Id != Previous + 1 || Request.Action != Op || Request.DefinitionId != Id ||
                Request.CatalogVersion != Game->Catalogs().Skills().Version ||
                Request.PriceVersion != int64(Offers::RulesVersion) + (Op == A::Learn ? Request.CatalogVersion : 0))
                return Fail(TEXT("按钮未提交对应技能和版本"));
            return Wait(Request.Id, Id, Result);
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 85.) return Fail(TEXT("等待同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            const auto* Player = PC ? PC->FindComponentByClass<UGHPlayerSession>() : nullptr;
            if (!Pawn || !Inventory || !Session || !Player || !State || World->GetNetMode() != NM_Client) return false;
            const auto& Bag = Inventory->GetSnapshot();
            const auto& J = Player->State();
            const auto& Catalog = State->Catalogs().Skills();
            if (!Catalog.Version || !Bag.Revision || !Bag.Layout.Version || !State->Catalogs().Offers().Shops.Version) return false;
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy) Peer = Other;
            if (!Step)
            {
                if (!Peer || !Pawn->GetCharacterMovement()->IsMovingOnGround() || !Pair.Ready(*Pawn, *Peer, !bObserver))
                    return false;
                const auto* Skill = Catalog.Find(LightStep);
                const auto* Expensive = Catalog.Find(Overload);
                const auto* Passive = Catalog.Find(Prospecting);
                if (!Skill || !Skill->Supports(EGHAction::Dash) || Skill->Label != TEXT("轻步") || Skill->LearnPrice != 7 || Skill->Cost != 15 ||
                    Skill->CooldownMs != 3000 || Skill->DurationMs != 200 || Skill->Speed != 1200 ||
                    !Expensive || Expensive->LearnPrice != 2 || Expensive->Cost != 101 ||
                    !Passive || Passive->Behavior != EGHSkillBehavior::Passive || Passive->LearnPrice != 3)
                    return Fail(TEXT("专服新增技能未正确同步"));
                Start = (bObserver ? Peer : Pawn)->GetActorLocation();
                return Wait(Session->Send(A::Open));
            }
            if (bObserver && Peer)
            {
                const auto& Frame = Peer->Actions().AuthorityFrame();
                bSawDash |= Frame.Motion == EGHMotion::Dash && Frame.SkillId == LightStep && Frame.DurationMs == 200;
                if (J.Wallet.Balance || J.Skills.Knows(LightStep) || J.Skills.Knows(Overload) || Peer->KnowsDash(LightStep) ||
                    J.Skills.Knows(Prospecting) || Peer->HasSkill(Prospecting) ||
                    Pawn->Stamina() != 100 || Peer->Stamina() != 100 || Pawn->DashCooldownMs(LightStep) ||
                    Peer->DashCooldownMs(LightStep))
                    return Fail(TEXT("观察者收到了其他玩家的私有状态"));
            }
            const auto& Reply = Session->Last();
            if (Pending)
            {
                if (Reply.Id != Pending || Reply.DefinitionId != ExpectedId || (bReplay && !Reply.bReplay)) return false;
                if (Reply.bReplay != bReplay || Reply.Result != Expected)
                    return Fail(*FString::Printf(TEXT("期望 %d 实际 %d 重放 %d"), int32(Expected), int32(Reply.Result), Reply.bReplay));
                if (J.Revision < Reply.Revision || Bag.Revision < Reply.Inventory || Bag.Layout.Version < Reply.Layout) return false;
                Pending = 0;
            }
            if (!IsValid(J.Camp)) return false;
            if (Step == 1)
            {
                if (!Peer) return false;
                const auto* Skill = Catalog.Find(LightStep);
                if (!Skill) return Fail(TEXT("缺少轻步定义"));
                // 只改原意图的一个维度，角色、目录、库存和余额的实时状态均保持不变。
                FGHActorIntent Recontrolled(*Pawn), Respawned(*Pawn), Switched(*Pawn);
                ++Recontrolled.Control;
                ++Respawned.Life;
                Switched.Source = Peer;
                for (const auto& Old : {Recontrolled, Respawned, Switched})
                {
                    const Camp::FVisit Visit{Session, Old};
                    const auto Row = Camp::SkillRow(Visit, *Skill, Catalog.Version);
                    if (Visit.CanCommand(A::Open) ||
                        !Camp::RejectsStaleClick(Row, Camp::SkillTag(A::Learn, LightStep), *Session) ||
                        !Camp::RejectsStaleClick(Row, Camp::SkillTag(A::Dash, LightStep), *Session))
                        return Fail(TEXT("旧角色的营地按钮仍能接入、学习或施放"));
                }
                if (!ArcheryInput::Tap(EKeys::J)) return Fail(TEXT("打开营地面板失败"));
                ++Step;
                return false;
            }
            if (bObserver)
            {
                if (Step == 2) return Click(*Session, A::Learn, LightStep, R::Funds);
                if (Step == 3) return Click(*Session, A::Dash, LightStep, R::NotReady);
                if (!Peer || !bSawDash || FVector::Dist(Start, Peer->GetActorLocation()) < 75.) return false;
            }
            else
            {
                auto Request = Session->LastRequest();
                switch (Step)
                {
                case 2: return Wait(Session->Send(A::Mine));
                case 3: return Wait(Session->SendDefinition(A::Trade, 1001), 1001);
                case 4:
                    if (J.Wallet.Balance != 20) return Fail(TEXT("出售金属后余额不符"));
                    return Click(*Session, A::Learn, LightStep);
                case 5:
                    if (J.Wallet.Balance != 13 || !J.Skills.Knows(LightStep)) return Fail(TEXT("学习轻步未按目录收费并授予"));
                    Revision = J.Revision;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, LightStep, R::Success, true);
                case 6:
                    Request.DefinitionId = Overload;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, Overload, R::Invalid);
                case 7: return Click(*Session, A::Learn, LightStep, R::Already);
                case 8:
                    if (J.Revision != Revision || J.Wallet.Balance != 13 || J.Skills.Knows(Overload))
                        return Fail(TEXT("重放、同号换技能或重复学习改变了状态"));
                    return Click(*Session, A::Learn, Overload);
                case 9:
                    if (J.Wallet.Balance != 11 || !J.Skills.Knows(Overload)) return Fail(TEXT("学习过载步失败"));
                    return Click(*Session, A::Learn, Prospecting);
                case 10:
                    if (!Pawn->HasSkill(Prospecting)) return false;
                    if (J.Wallet.Balance != 8 || !J.Skills.Knows(Prospecting) || Pawn->KnowsDash(Prospecting))
                        return Fail(TEXT("被动技能授予类型或学习费用错误"));
                    Revision = J.Revision;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, Prospecting, R::Success, true);
                case 11:
                    return Click(*Session, A::Learn, Prospecting, R::Already);
                case 12:
                    if (J.Wallet.Balance != 8 || J.Revision != Revision || Session->SendDefinition(A::Dash, Prospecting))
                        return Fail(TEXT("重放重复收费或将被动技能当作疾步提交"));
                    if (!ArcheryInput::Tap(EKeys::J) || !ArcheryInput::Tap(EKeys::Z) || !ArcheryInput::Tap(EKeys::L))
                        return Fail(TEXT("关闭面板后无法切换到过载步并施放"));
                    return Wait(Request.Id + 1, Overload, R::Exhausted);
                case 13:
                    if (Pawn->Stamina() != 100 || Pawn->DashCooldownMs(Overload) || Reply.Motion.Motion == EGHMotion::Dash)
                        return Fail(TEXT("体力不足时仍产生效果"));
                    if (!ArcheryInput::Tap(EKeys::Z) || !ArcheryInput::Tap(EKeys::L))
                        return Fail(TEXT("切回轻步并施放失败"));
                    return Wait(Request.Id + 1, LightStep);
                case 14:
                    if (Reply.Motion.Motion != EGHMotion::Dash || Reply.Motion.SkillId != LightStep ||
                        Reply.Motion.DurationMs != 200 || !Reply.Motion.Instance)
                        return Fail(TEXT("施放回执未携带轻步动作快照"));
                    CastInstance = Reply.Motion.Instance;
                    if (Pawn->Stamina() == 100 || !Pawn->DashCooldownMs(LightStep)) return false;
                    if (Pawn->Stamina() != 85 || Pawn->DashCooldownMs(Overload) || Pawn->DashCooldownMs(Skills::DefaultDash))
                        return Fail(TEXT("施放消耗或独立冷却不符"));
                    Session->ServerAct(Request);
                    return Wait(Request.Id, LightStep, R::Success, true);
                case 15:
                    if (Pawn->Actions().Current() == EGHMotion::Dash) return false;
                    if (!ArcheryInput::Tap(EKeys::L)) return Fail(TEXT("未保留当前技能"));
                    return Wait(Request.Id + 1, LightStep, R::Cooldown);
                case 16:
                    if (Pawn->Stamina() != 85 || !Pawn->DashCooldownMs(LightStep)) return Fail(TEXT("重放或冷却期间重复扣体力"));
                    ++Request.Id;
                    Request.DefinitionId = MAX_int32;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, Request.DefinitionId, R::Invalid);
                case 17:
                    Request.Id += 2;
                    --Request.CatalogVersion;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, LightStep, R::Stale);
                case 18:
                    Request.Id += 3;
                    --Request.Motion.Life;
                    Session->ServerAct(Request);
                    return Wait(Request.Id, LightStep, R::Stale);
                default:
                    if (J.Wallet.Balance != 8 || J.Revision != Revision || !J.Skills.Knows(Prospecting) || J.Skills.Knows(Skills::DefaultDash) ||
                        !J.Skills.Knows(LightStep) || !J.Skills.Knows(Overload) || Pawn->Stamina() < 85 ||
                        Pawn->DashCooldownMs(Overload))
                        return Fail(TEXT("施放或非法请求篡改技能、余额或体力"));
                    // 动作到期后回执仍可带着上次的权威帧。核对实例和当前动作，防止拒绝时重放位移。
                    if (Reply.Motion.Instance != CastInstance || Pawn->Actions().Current() == EGHMotion::Dash)
                        return Fail(TEXT("拒绝请求后重新触发了疾步"));
                    if (FVector::Dist(Start, Pawn->GetActorLocation()) < 75.) return false;
                }
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkSkillVariant OK driver=%d balance=%lld skill=%d version=%d"),
                !bObserver, J.Wallet.Balance, LightStep, Catalog.Version);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSkillVariantNetworkTest, "GalaxyHaven.Network.SkillVariant",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSkillVariantNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::SkillVariantTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
