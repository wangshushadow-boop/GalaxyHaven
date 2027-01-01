#include "Planet/GHWildBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHCampActions.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::FieldHuntTests
{
    enum class EStep { Join, Accept, Summon, Rewards, Full, FreeSpace, Collected };

    struct FRun
    {
        FAutomationTestBase& Test;
        const double Started = FPlatformTime::Seconds();
        EStep Step = EStep::Join;
        int32 Pending = 0;
        int32 Accepted = 0;
        uint32 BeforeRebind = 0;
        int32 Generation = 0;
        int32 Material = INDEX_NONE;
        int32 TableVersion = 0;
        bool bFirst = false;
        TArray<TWeakObjectPtr<AGHWildBeast>> Wolves;

        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("NetworkFieldHunt %s 甲=%d 阶段=%d 请求=%d 代次=%d"),
                Why, bFirst, int32(Step), Pending, Generation));
            return true;
        }

        bool Wait(int32 Id, EStep Next)
        {
            Pending = Id;
            Step = Next;
            return !Pending && Fail(TEXT("营地指令未发出"));
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 75.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journal = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!Local || !Local->CanSendInput() || !Local->GetPlayerState() || !Journal || !Bag || !Bag->GetSnapshot().Revision ||
                !Bag->GetSnapshot().Layout.Version || Local->GetLocalRole() != ROLE_AutonomousProxy ||
                !Game || World->GetNetMode() != NM_Client) return false;
            const auto& State = Journal->State();
            if (Step == EStep::Join)
            {
                const auto& Catalog = Game->Catalogs().Quests();
                if (!Catalog.Version || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                const auto* Offer = Catalog.Find(5191);
                if (!Offer || Offer->Kind != EGHQuestKind::FieldHunt || Offer->MonsterId != 6101 ||
                    Offer->Target != 2 || Offer->Reward != 150 || Catalog.Find(5091))
                    return Fail(TEXT("野外委托目录不符"));
                Wolves.Reset();
                for (auto* Beast : TActorRange<AGHWildBeast>(World))
                {
                    if (!Beast->GetNumber() || !Beast->MonsterId()) return false;
                    if (Beast->MonsterId() != 6101 || Beast->Health() <= 0) return Fail(TEXT("初始狼群不符"));
                    Wolves.Add(Beast);
                }
                if (Wolves.Num() < 2) return false;
                Generation = Wolves[0]->Encounter();
                if (Wolves.Num() != 2 || Wolves[0]->GetNumber() == Wolves[1]->GetNumber() ||
                    Generation <= 0 || Generation != Wolves[1]->Encounter()) return Fail(TEXT("需要同代的两只荒原狼"));
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Peer->GetLocalRole() != ROLE_SimulatedProxy || !Peer->GetPlayerState()) continue;
                    const int32 Id = Local->GetPlayerState()->GetPlayerId();
                    const int32 Other = Peer->GetPlayerState()->GetPlayerId();
                    if (Id == Other) continue;
                    bFirst = Id < Other;
                    return Wait(Journal->Send(EGHAction::Open), EStep::Accept);
                }
                return false;
            }
            if (Pending)
            {
                const auto& Reply = Journal->Last();
                if (Reply.Id != Pending || State.Revision < Reply.Revision ||
                    Bag->GetSnapshot().Revision < Reply.Inventory) return false;
                const auto& Request = Journal->LastRequest();
                const bool bSpoof = Request.Action == EGHAction::Hunt;
                const auto Expected = bSpoof ? EGHResult::Blocked :
                    Step == EStep::Full ? EGHResult::NoRoom : EGHResult::Success;
                if (Reply.Action != Request.Action || Reply.bReplay || Reply.Result != Expected)
                    return Fail(*FString::Printf(TEXT("操作=%d 结果=%d"), int32(Reply.Action), int32(Reply.Result)));
                if (Expected != EGHResult::Success && (Reply.Revision != Request.Journal ||
                    Reply.Inventory != Request.Inventory || Reply.Layout != Request.Layout))
                    return Fail(TEXT("拒绝请求却修改了玩家状态"));
                Pending = 0;
                if (bSpoof)
                {
                    // 重开同一营地只确认已收到拒绝。下一步由专服换绑，旧控制期的回执可能被丢弃。
                    BeforeRebind = Local->ControlId();
                    if (!Journal->Send(EGHAction::Open)) return Fail(TEXT("未能确认拒绝回执"));
                }
            }
            if (!IsValid(State.Camp)) return false;
            if (IsValid(State.Camp->Beast)) return Fail(TEXT("野外委托不应在营地生成目标"));
            if (Step == EStep::Accept)
                return Wait(Journal->SendDefinition(EGHAction::Accept, 5191), EStep::Summon);

            const auto& Quest = State.Quest.Get(5191);
            if (Quest.Id != 5191 || Quest.Kind != EGHQuestKind::FieldHunt || Quest.MonsterId != 6101 ||
                Quest.Target != 2 || Quest.Reward != 150 || State.Wallet.Balance)
                return Fail(TEXT("接单快照或钱包不符"));
            if (Step == EStep::Summon)
            {
                if (Quest.Stage != EGHQuest::Active || Quest.Progress || State.Loot.Pending ||
                    Camp::FVisit{Journal, FGHActorIntent(*Local)}.CanCommand(EGHAction::Hunt)) return Fail(TEXT("接单后进度异常或召唤按钮可用"));
                Accepted = State.Revision;
                // 绕过面板发送请求，专服也必须拒绝。
                return Wait(Journal->Send(EGHAction::Hunt), EStep::Rewards);
            }
            for (const auto& Wolf : Wolves)
            {
                if (!Wolf.IsValid() || Wolf->Encounter() != Generation) return Fail(TEXT("击败前狼已换代"));
                if (Wolf->Health() || Wolf->Phase() != EGHWildPhase::Down) return false;
            }
            if (State.Revision < Accepted + 2) return false;
            const auto& Loot = State.Loot;
            const auto& Stock = Bag->GetSnapshot();
            if (Quest.Stage != EGHQuest::Ready || Quest.Progress != 2) return Fail(TEXT("委托应完成两次进度"));
            if (Step != EStep::Collected)
            {
                if (State.Revision != Accepted + 2 || Loot.Pending != 1 || Loot.TableId != 7101 ||
                    Loot.Version <= 0 || Loot.Amount != 1 || (Loot.Material != Inventory::Wood && Loot.Material != Inventory::Stone))
                    return Fail(TEXT("应保留一份荒原狼掉落"));
                if (Step == EStep::Rewards)
                {
                    // 背包、委托和角色分开复制，等到新的控制期才能提交领取请求。
                    if (Local->ControlId() == BeforeRebind || Stock.Quantity(Loot.Material) < Stock.Limit(Loot.Material))
                        return false;
                    Material = Loot.Material;
                    TableVersion = Loot.Version;
                    return Wait(Journal->Send(EGHAction::Loot), EStep::Full);
                }
                if (Material != Loot.Material || TableVersion != Loot.Version) return Fail(TEXT("满包后掉落变化"));
                if (Step == EStep::Full)
                {
                    for (int32 I = 0; I < Stock.Layout.Slots.Num(); ++I)
                    {
                        if (Pack::MaterialIndex(Stock.Layout.Slots[I].Item()) != Material) continue;
                        Step = EStep::FreeSpace;
                        Bag->ServerDrop(FGHActorIntent::From(Bag->GetOwner()), I, 1, Stock.Layout.Version, true);
                        return false;
                    }
                    return Fail(TEXT("未找到待腾空的材料"));
                }
                if (Stock.Quantity(Material) != Stock.Limit(Material) - 1) return false;
                return Wait(Journal->Send(EGHAction::Loot), EStep::Collected);
            }
            if (Loot.Pending || State.Revision != Accepted + 3 || Stock.Quantity(Material) != Stock.Limit(Material))
                return Fail(TEXT("腾出空间后重领失败或重复发奖"));
            UE_LOG(LogTemp, Display, TEXT("NetworkFieldHunt OK first=%d quest=5191 ready=2 loot=1 table=7101 down=2 generation=%d retry=1"),
                bFirst, Generation);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFieldHuntNetworkTest, "GalaxyHaven.Network.FieldHunt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHFieldHuntNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::FieldHuntTests::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
