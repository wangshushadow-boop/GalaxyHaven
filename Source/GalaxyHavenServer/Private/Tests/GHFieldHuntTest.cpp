#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHGuardController.h"
#include "Combat/GHImpactEvent.h"
#include "Combat/GHTrainingBeast.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Engine/NetConnection.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourney.h"
#include "Journey/GHJourneyService.h"
#include "Misc/ScopeExit.h"
#include "Quest/GHQuestPlans.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHPlayerSession.h"
#include "Planet/GHWildBeast.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlayerSave.h"
#include "TimerManager.h"

namespace
{
    // 只替换助攻者的委托，命中和击败都由种群登记的野兽回调结算。
    bool GuardAssist(AGHWildBeast& Beast, const FGHFieldHunt::FEncounter& Encounter, const UGHWorldCatalogs& Catalogs,
        AGHPlanetCharacter& Player, UGHPlayerSession& Session, const UGHPlayerSession& Observer)
    {
        auto* World = Player.GetWorld();
        const auto Point = Beast.GetActorLocation();
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* AI = World->SpawnActor<AGHGuardController>();
        auto* Guard = World->SpawnActor<AGHPlanetCharacter>(Point, FRotator::ZeroRotator, Params);
        ON_SCOPE_EXIT
        {
            if (IsValid(Guard)) Guard->Destroy();
            if (IsValid(AI)) AI->Destroy();
        };
        if (!AI || !Guard || Encounter.Generation != Beast.Encounter()) return false;
        AI->Possess(Guard);
        if (!Guard->IsCombatAI()) return false;
        FGHSessionSnapshot Live, Trial;
        const auto* Offer = Catalogs.Quests().Find(5191);
        if (!Offer) return false;
        auto Quest = *Offer;
        Quest.Id = 5192;
        if (GH::Quests::AcceptQuest(Trial.Journal.Quest, &Quest) != EGHResult::Success) return false;
        Session.ReleasePlayer(Live);
        Session.RestorePlayer(MoveTemp(Trial));
        ON_SCOPE_EXIT { Session.ReleasePlayer(Trial); Session.RestorePlayer(MoveTemp(Live)); };
        const int32 Before = Observer.State().Revision;
        const auto Hit = [&](AGHPlanetCharacter& Pawn, int32 Damage)
        {
            auto Contact = FGHImpactEvent::Contact(Pawn, Beast, EGHImpactSource::Melee, Point, Pawn.GetActorForwardVector());
            return CastChecked<IGHCombatTarget>(&Beast)->Strike(Pawn, Damage, Contact, 0) && Contact.Applied == Damage;
        };
        const auto& Hits = Encounter.Contributions;
        if (!Hit(*Guard, 1) || !Hits.IsEmpty() || !Hit(Player, 1) || !Hit(Player, 1) ||
            Hits.Num() != 1 || Hits[0].Source.Current() != &Player || !Hit(*Guard, Beast.Health()) || Hit(Player, 1)) return false;
        const auto& J = Session.State();
        return Beast.Phase() == EGHWildPhase::Down && !Encounter.Generation && Hits.IsEmpty() &&
            J.Revision == 2 && J.Quest.Get(5192).Progress == 1 && !J.Loot.Pending && !Session.RewardQueue().HasDeferred() &&
            Observer.State().Revision == Before && !Observer.State().Loot.Pending && !Observer.RewardQueue().HasDeferred();
    }

    AGHTrainingBeast* PoisonTrainingBeast(AGHPlanetCharacter& Pawn, AGHFieldStation& Camp)
    {
        if (Camp.SummonBeast(Pawn, 6001) != EGHResult::Success) return nullptr;
        auto* Beast = Camp.Beast.Get();
        const auto Point = Beast->GetActorLocation();
        Beast->RangedHit(Pawn, Point, Beast->Health() - 1, Beast->Encounter(), EGHImpactSource::Arrow,
            (Point - Pawn.GetActorLocation()).GetSafeNormal(), false, {FGHArrowEffect::EKind::Poison, 3, 3000, 1000, 2});
        return Beast->Health() == 1 && Beast->NextPoisonTime().IsSet() ? Beast : nullptr;
    }

    // 仅在同一专服帧内替换测试玩家的委托。退出时恢复原野外任务，训练兽不会留在联机场景中。
    bool TrainingRecovery(FAutomationTestBase& Test, AGHPlanetCharacter& Pawn, UGHPlayerSession& Session,
        AGHPlanetCharacter& Peer, UGHPlayerSession& PeerSession, const UGHWorldCatalogs& Catalogs)
    {
        using R = EGHResult;
        auto* Camp = Session.State().Camp.Get();
        auto* Bag = Pawn.GetController()->FindComponentByClass<UGHInventoryComponent>();
        auto* Table = const_cast<FGHLootTable*>(Catalogs.Loot().Find(7001));
        if (!Test.TestTrue(TEXT("训练兽测试营地和掉落表就绪"), IsValid(Camp) && !IsValid(Camp->Beast) && Bag && Table))
            return false;
        FGHSessionSnapshot Saved, Training;
        Training.Camp = Camp;
        if (!Test.TestTrue(TEXT("接取训练兽委托"),
            GH::Quests::AcceptQuest(Training.Journal.Quest, Catalogs.Quests().Find(5001)) == R::Success)) return false;
        auto PeerTraining = Training;
        Session.ReleasePlayer(Saved);
        Session.RestorePlayer(MoveTemp(Training));
        ON_SCOPE_EXIT
        {
            if (IsValid(Camp->Beast)) Camp->Beast->Destroy();
            FGHSessionSnapshot Consumed;
            Session.ReleasePlayer(Consumed);
            Session.RestorePlayer(MoveTemp(Saved));
        };
        {
            // 在定时器唤醒前交接。保存回调和离线快照都必须包含最后一跳带来的委托与掉落。
            const FGHArrowSource Source(Pawn);
            auto* Beast = PoisonTrainingBeast(Pawn, *Camp);
            if (!Test.TestNotNull(TEXT("直击留一血，毒跳尚未结算"), Beast)) return false;
            TGuardValue<double> Clock(Pawn.GetWorld()->TimeSeconds, Beast->NextPoisonTime().GetValue() + .01);
            FGHSessionSnapshot Offline, Nested;
            const bool bSaved = Session.ReleasePlayer(Offline, [&]
            {
                const auto& Live = Session.State();
                return !Beast->Health() && Source.Get() == &Pawn && !Session.ReleasePlayer(Nested) &&
                    Live.Revision == 2 && Live.Quest.Get(5001).Stage == EGHQuest::Ready && Live.Loot.Pending == 1 &&
                    Session.RewardQueue().CanCollect(Live.Loot);
            });
            Offline.Rewards.Refresh(Offline.Journal.Loot);
            if (!Test.TestTrue(TEXT("离场先结清致命毒跳，只保存一次，旧来源随即失效"),
                bSaved && !Session.IsBound() && !Source.Get() && !Session.ReleasePlayer(Nested) &&
                Offline.Journal.Revision == 2 && Offline.Journal.Quest.Get(5001).Stage == EGHQuest::Ready &&
                Offline.Journal.Loot.Pending == 1 && Offline.Journal.Loot.TableId == 7001)) return false;
            Beast->Destroy();
            Session.RestorePlayer(FGHSessionSnapshot(PeerTraining));
        }
        const auto Kill = [&]
        {
            if (Camp->SummonBeast(Pawn, 6001) != R::Success) return false;
            auto& Beast = *Camp->Beast;
            const auto Point = Beast.GetActorLocation();
            Beast.RangedHit(Pawn, Point, Beast.Health(), Beast.Encounter(), EGHImpactSource::Arrow,
                (Point - Pawn.GetActorLocation()).GetSafeNormal(), false);
            return !Beast.Health();
        };
        const auto& J = Session.State();
        TArray<FGHActorAuthority> Credits;
        {
            const auto Hook = AGHTrainingBeast::Defeated.AddLambda([&](AGHTrainingBeast& Beast, const TArray<FGHActorAuthority>& Members)
            {
                if (&Beast == Camp->Beast) Credits = Members;
            });
            ON_SCOPE_EXIT { AGHTrainingBeast::Defeated.Remove(Hook); };
            TGuardValue<TArray<uint32>> Invalid(Table->Weights, TArray<uint32>{});
            if (!Test.TestTrue(TEXT("训练兽抽取失败保留资格且不写进度"),
                Kill() && Session.RewardQueue().HasDeferred() && J.Revision == 1 && !J.Loot.Pending && !J.Quest.Get(5001).Progress))
                return false;
        }
        if (!Test.TestTrue(TEXT("击败资格绑定原控制期"), Credits.Num() == 1 && Credits[0].Current() == &Pawn))
            return false;
        {
            // 让同营地、同委托的另一名在线玩家接管同一角色，再交付原广播，不依赖多播监听顺序。
            auto* First = Pawn.GetController();
            auto* Second = Peer.GetController();
            FGHSessionSnapshot SavedPeer;
            PeerSession.ReleasePlayer(SavedPeer);
            PeerSession.RestorePlayer(MoveTemp(PeerTraining));
            First->UnPossess();
            Second->UnPossess();
            Second->Possess(&Pawn);
            ON_SCOPE_EXIT
            {
                Second->UnPossess();
                FGHSessionSnapshot Discard;
                PeerSession.ReleasePlayer(Discard);
                PeerSession.RestorePlayer(MoveTemp(SavedPeer));
                Second->Possess(&Peer);
                First->Possess(&Pawn);
            };
            const auto& Other = PeerSession.State();
            if (!Test.TestTrue(TEXT("接管者在线，只有控制代次已改变"),
                GH::Players::FindOnlineSession(&Pawn, Pawn.GetWorld()) == &PeerSession && Other.Camp == Camp &&
                Credits[0].Actor.Life == Pawn.Actions().Life() && !Credits[0].Current())) return false;
            AGHTrainingBeast::Defeated.Broadcast(*Camp->Beast, Credits);
            if (!Test.TestTrue(TEXT("换控后旧击败不发进度、掉落或补发权益"),
                Other.Revision == 1 && !Other.Quest.Get(5001).Progress && !Other.Loot.Pending &&
                !PeerSession.RewardQueue().HasDeferred())) return false;
        }
        FGHSessionSnapshot Offline;
        Session.ReleasePlayer(Offline);
        Session.RestorePlayer(MoveTemp(Offline));
        AGHTrainingBeast::Defeated.Broadcast(*Camp->Beast, Credits);
        AGHTrainingBeast::Defeated.Broadcast(*Camp->Beast, TArray<FGHActorAuthority>{FGHActorAuthority(Pawn)});
        if (!Test.TestTrue(TEXT("恢复会话补发一次，重放同次训练兽击败不再入队"),
            !Session.RewardQueue().HasDeferred() && J.Revision == 2 && J.Quest.Get(5001).Stage == EGHQuest::Ready &&
            J.Loot.Pending == 1 && J.Loot.TableId == 7001 && J.LootChanged == 2)) return false;

        const auto& Stock = Bag->GetSnapshot();
        FGHJourneyRequest Intent;
        Intent.Id = 1;
        Intent.Action = EGHAction::Loot;
        Intent.Motion.Capture(Pawn);
        Intent.Journal = J.Revision;
        Intent.Inventory = Stock.Revision;
        Intent.Layout = Stock.Layout.Version;
        const int32 Metal = Stock.Quantity(GH::Inventory::Metal), Amount = J.Loot.Amount;
        // 同一帧退出时还原临时领奖材料。库存与布局版本继续递增。
        ON_SCOPE_EXIT
        {
            if (Stock.Quantity(GH::Inventory::Metal) != Metal)
            {
                auto Next = Stock;
                GH::Inventory::FAmounts Delta{};
                Delta[GH::Inventory::Metal] = Metal - Stock.Quantity(GH::Inventory::Metal);
                Test.TestTrue(TEXT("野外测试开始前清除训练掉落"),
                    Next.PlanMaterials(Delta) == GH::Inventory::EChange::Success &&
                    Bag->CommitSnapshot(MoveTemp(Next), Stock.Revision, Stock.Layout.Version, [] {}) == EGHResult::Success &&
                    Stock.Quantity(GH::Inventory::Metal) == Metal);
            }
        };
        Camp->Beast->Destroy();
        if (!Test.TestTrue(TEXT("队尾新掉落不使在途领取过期"),
            Kill() && J.Loot.Pending == 2 && J.LootChanged == Intent.Journal && J.Revision == 3 &&
            FGHJourneyService::Decide(Session, Intent) == R::Success && J.Revision == 4 && J.LootChanged == 4 &&
            J.Loot.Pending == 1 && Stock.Quantity(GH::Inventory::Metal) == Metal + Amount)) return false;
        Intent.Inventory = Stock.Revision;
        Intent.Layout = Stock.Layout.Version;
        return Test.TestTrue(TEXT("只更新背包版本也不能用旧日志领取下一份"),
            FGHJourneyService::Decide(Session, Intent) == R::Stale && J.Revision == 4 && J.Loot.Pending == 1 &&
            Stock.Quantity(GH::Inventory::Metal) == Metal + Amount);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHRewardReconnectTest, "GalaxyHaven.Server.RewardReconnect",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHRewardReconnectTest::RunTest(const FString&)
{
    if (!GH::PlayerTests::HasIsolatedSave()) return false;
    enum class EStep { Shoot, Disconnect, Offline, Rejoin };
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        EStep Step = EStep::Shoot;
        FGHDeferredReward Event;
        FGHRewardDrop Drop;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 150.)
        {
            AddError(FString::Printf(TEXT("等待击败奖励断线恢复超时 step=%d"), int32(Run->Step)));
            return true;
        }
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            auto* World = Context.World();
            if (!World || World->GetNetMode() != NM_DedicatedServer) continue;
            auto* Host = FGHGalaxyHost::For(*World);
            const auto* Slot = Host ? Host->Players.Find(0) : nullptr;
            if (!Slot) continue;
            if (Run->Step == EStep::Offline)
            {
                if (!Slot->Online.IsExplicitlyNull()) return false;
                // 同服重登优先复用离线快照，另读一次真实存档才能发现漏写。
                FGHCharacterRecord Saved;
                if (!TestTrue(TEXT("断线最后一跳的任务和唯一掉落已落库"),
                    Slot->Offline && FGHCharacterRecord::Read.Execute(Host->Seed, 0, Saved) &&
                    Saved.Journal.Quest.Get(5001).Stage == EGHQuest::Ready && Saved.Deferred.IsEmpty() &&
                    Saved.Drops.Num() == 1 && Run->Event.Matches(Saved.Drops[0]))) return true;
                Run->Drop = Saved.Drops[0];
                Run->Step = EStep::Rejoin;
                UE_LOG(LogTemp, Display, TEXT("RewardReconnect offline=1"));
                return false;
            }

            auto* PC = Slot->Online.Get();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = GH::Players::FindOnlineSession(Pawn, World);
            if (!Session) continue;
            const auto& Journal = Session->State();
            if (Run->Step == EStep::Rejoin)
            {
                const auto& Loot = Journal.Loot;
                bool bDrew = false;
                const auto* Duplicate = Session->DeferReward(Run->Event, [&](const FGHDeferredReward&)
                {
                    bDrew = true;
                    return TOptional<FGHRewardDrop>(Run->Drop);
                });
                TestTrue(TEXT("同槽重登只恢复原掉落，重放原击败序号在抽取前被拒绝"),
                    Run->Event.Valid(Journal.Quest.Entries.Num()) && !Duplicate && !bDrew &&
                    !Session->RewardQueue().HasDeferred() && Session->RewardQueue().CanCollect(Loot) &&
                    Journal.Quest.Get(5001).Stage == EGHQuest::Ready && Loot.Pending == 1 &&
                    Loot.TableId == Run->Drop.TableId && Loot.Version == Run->Drop.TableVersion &&
                    Loot.Material == Run->Drop.Material && Loot.Amount == Run->Drop.Amount);
                return true;
            }
            if (Run->Step == EStep::Disconnect)
            {
                auto* Beast = IsValid(Journal.Camp) ? Journal.Camp->Beast.Get() : nullptr;
                const auto Tick = IsValid(Beast) ? Beast->NextPoisonTime() : TOptional<double>{};
                if (!TestTrue(TEXT("断线前毒跳尚未提交"), Tick.IsSet() && Beast->Health() == 1 &&
                    !Journal.Loot.Pending && !Journal.Quest.Get(5001).Progress)) return true;
                if (World->GetTimeSeconds() < *Tick + .01) return false;
                Run->Step = EStep::Offline;
                PC->GetNetConnection()->Close();
                return false;
            }

            auto* Training = AGHFieldStation::StationAt(*World, EGHStationSite::Training);
            auto* Camp = AGHFieldStation::StationAt(*World, EGHStationSite::Service);
            if (!Camp || !Training || !GH::PlayerTests::ReachStation(*Pawn, *Training)) return false;
            Session->EnterCamp(*Camp);
            auto Quest = Journal.Quest;
            const auto& Catalogs = World->GetGameState<AGHGalaxyGameState>()->Catalogs();
            if (!TestTrue(TEXT("接取训练兽委托"), Journal.Camp == Camp &&
                GH::Quests::AcceptQuest(Quest, Catalogs.Quests().Find(5001)) == EGHResult::Success)) return true;
            Session->CommitQuest(MoveTemp(Quest), Journal.Wallet);
            auto* Beast = PoisonTrainingBeast(*Pawn, *Camp);
            if (!TestNotNull(TEXT("训练兽直击后剩一血"), Beast)) return true;
            // 只冻结测试目标的常规唤醒，保留毒伤和真实连接，由引擎断线清理触发补算。
            Beast->SetActorTickEnabled(false);
            World->GetTimerManager().ClearAllTimersForObject(Beast);
            Run->Event = {EGHMonsterSite::Camp, Beast->MonsterId(), Beast->Encounter(), Beast->Encounter(),
                Pawn->GetPlayerState()->GetPlayerId(), Journal.Quest.Entries.Num(), 7001, Camp->SessionSeed, {}};
            Run->Step = EStep::Disconnect;
            return false;
        }
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFieldHuntTest, "GalaxyHaven.Server.FieldHunt",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFieldHuntTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestTrue(TEXT("野外委托专服夹具"), World && FParse::Param(FCommandLine::Get(), TEXT("GHFieldHunt")) &&
        FParse::Param(FCommandLine::Get(), TEXT("GHFieldTargets")))) return false;

    const double Started = FPlatformTime::Seconds();
    struct FRetry
    {
        TWeakObjectPtr<UGHPlayerSession> Killer;
        int32 BeforeK = 0;
        int32 BeforeA = 0;
        int32 Shot = 0;
    };
    const auto Retry = MakeShared<FRetry>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, World, Started, Retry]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Started > 110.)
        {
            AddError(TEXT("等待两名在线玩家接取野外委托超时"));
            return true;
        }
        if (!TestTrue(TEXT("专服世界仍有效"), IsValid(World))) return true;
        struct FPlayer
        {
            AGHPlanetCharacter* Pawn;
            const FGHJournal* Journal;
            UGHPlayerSession* Session;
        };
        TArray<FPlayer, TInlineAllocator<2>> Players;
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            auto* PC = It->Get();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!IsValid(Pawn) || Pawn->Health() <= 0) continue;
            auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
            // 两端都收到拒绝并重开原营地后才换绑，避免控制期复制抢先清理待收回执。
            const auto* Commands = PC->FindComponentByClass<UGHJourney>();
            if (!Session || !Commands || Commands->Receipts.Num() < 2) continue;
            const auto& Hunt = Commands->Receipts.Last(1).Receipt;
            const auto& Open = Commands->Receipts.Last().Receipt;
            if (Hunt.Action != EGHAction::Hunt || Hunt.Result != EGHResult::Blocked || Open.Action != EGHAction::Open) continue;
            if (!TestTrue(TEXT("重开原营地不改变委托或库存"), Open.Result == EGHResult::Success &&
                Open.Revision == Hunt.Revision && Open.Inventory == Hunt.Inventory && Open.Layout == Hunt.Layout)) return true;
            const auto& J = Session->State();
            if (J.Quest.Get(5191).Id == 5191 && J.Quest.Get(5191).Stage == EGHQuest::Active && J.Quest.Get(5191).Kind == EGHQuestKind::FieldHunt)
                Players.Add({Pawn, &J, Session});
        }
        if (Players.Num() != 2) return false;

        auto* AI = World->GetSubsystem<UGHWildlife>();
        const auto& Catalogs = World->GetGameState<AGHGalaxyGameState>()->Catalogs();
        const bool bWaiting = Retry->BeforeK != 0;
        if (!TestTrue(TEXT("本场有两只同代野兽"), AI && AI->FieldHunt.Rules &&
            AI->Herd.Num() == 2 && AI->Herd[0].Beast.IsValid() && AI->Herd[1].Beast.IsValid() &&
            AI->Herd[0].Beast != AI->Herd[1].Beast && AI->Herd[0].Beast->Encounter() == AI->Herd[1].Beast->Encounter() &&
            AI->FieldHunt.DefeatSerial == int32(bWaiting))) return true;
        if (bWaiting)
        {
            if (Players[0].Session != Retry->Killer.Get()) Players.Swap(0, 1);
            if (!TestTrue(TEXT("原击杀者会话仍在线"), Players[0].Session == Retry->Killer.Get())) return true;
            if (Players[0].Session->RewardQueue().HasDeferred()) return false;
            const auto& K = *Players[0].Journal;
            const auto& A = *Players[1].Journal;
            if (!TestTrue(TEXT("服务端定时补发，未重击或重算助攻"),
                K.Revision == Retry->BeforeK + 1 && A.Revision == Retry->BeforeA + 1 &&
                K.Quest.Get(5191).Progress == 1 && A.Quest.Get(5191).Progress == 1 && K.Loot.Pending == 1 &&
                K.LootChanged == K.Revision && K.QuestChanged == K.Revision &&
                K.Loot.TableId == 7101 && !A.Loot.Pending)) return true;
        }
        else
        {
            {
                // 临时巢位走正式出生流程，同帧移除，不改变双端验收的两只狼及其击败序号。
                TGuardValue<int32> Serial(AI->FieldHunt.DefeatSerial, 0);
                TGuardValue<FRandomStream> Random(AI->Random, FRandomStream(1));
                const int32 Index = AI->Herd.AddDefaulted();
                const auto& Slot = AI->Herd[Index];
                ON_SCOPE_EXIT
                {
                    if (auto* Beast = Slot.Beast.Get()) Beast->Destroy();
                    AI->Herd.RemoveAt(Index);
                };
                const auto* First = AI->Herd[0].Beast.Get();
                if (!TestTrue(TEXT("临时野兽绑定种群回调"),
                    AI->CommitBirth(Index, 6101, {First->GetActorLocation(), First->GetActorForwardVector()}))) return true;
                if (!TestTrue(TEXT("守卫补刀不转赠掉落，连续命中只计一次助攻，旁观者无进度"),
                    GuardAssist(*Slot.Beast.Get(), Slot.Encounter, Catalogs, *Players[0].Pawn,
                        *Players[0].Session, *Players[1].Session) && AI->FieldHunt.DefeatSerial == 1)) return true;
            }
            if (!TrainingRecovery(*this, *Players[0].Pawn, *Players[0].Session, *Players[1].Pawn, *Players[1].Session, Catalogs)) return true;
            for (const auto& Player : Players)
            {
                if (!TestTrue(TEXT("接单后无初始进度和待领掉落"), Player.Journal->Quest.Get(5191).MonsterId == 6101 &&
                    Player.Journal->Quest.Get(5191).Target == 2 && !Player.Journal->Quest.Get(5191).Progress && !Player.Journal->Loot.Pending))
                    return true;
                // 两种可能掉落的材料都填至上限，客户端先验证拒绝，再腾出一个单位重领。
                auto* Bag = Player.Pawn->GetController()->FindComponentByClass<UGHInventoryComponent>();
                if (!TestNotNull(TEXT("玩家库存"), Bag)) return true;
                const auto& Current = Bag->GetSnapshot();
                auto Next = Current;
                GH::Inventory::FAmounts Delta{};
                for (const auto Item : {GH::Inventory::Wood, GH::Inventory::Stone})
                    Delta[Item] = Current.Limit(Item) - Current.Quantity(Item);
                if (!TestTrue(TEXT("填满野外掉落材料"), Next.PlanMaterials(Delta) == GH::Inventory::EChange::Success &&
                    Bag->CommitSnapshot(MoveTemp(Next), Current.Revision, Current.Layout.Version, [] {}) == EGHResult::Success)) return true;
            }
        }
        const int32 I = int32(bWaiting);
        {
            auto& Walker = AI->Herd[I];
            auto& Wolf = *Walker.Beast.Get();
            if (!TestTrue(TEXT("野兽生命已开启且无旧贡献"), Wolf.MonsterId() == 6101 && Wolf.Health() > 2 &&
                Walker.Encounter.Generation == Wolf.Encounter() && Wolf.Encounter() > 0 && Walker.Encounter.Contributions.IsEmpty())) return true;
            const auto& Killer = Players[I];
            const auto& Assist = Players[1 - I];
            const auto& K = *Killer.Journal;
            const auto& A = *Assist.Journal;
            const int32 BeforeK = K.Revision, BeforeA = A.Revision, AssistLoot = A.LootChanged;
            const auto Hit = [&](AGHPlanetCharacter& Pawn, int32 Power)
            {
                const FVector Point = Wolf.GetActorLocation();
                Wolf.RangedHit(Pawn, Point, Power, ++Retry->Shot, EGHImpactSource::Arrow,
                    (Point - Pawn.GetActorLocation()).GetSafeNormal(), false);
            };
            const auto& Hits = Walker.Encounter.Contributions;
            Hit(*Assist.Pawn, 1);
            if (I == 0)
            {
                if (!TestEqual(TEXT("首击登记助攻"), Hits.Num(), 1)) return true;
                const auto Original = Hits[0].Source;
                auto* PC = Assist.Pawn->GetController();
                PC->UnPossess();
                PC->Possess(Assist.Pawn);
                const double At = World->GetTimeSeconds();
                AI->FieldHunt.Prune(Walker.Encounter, &Wolf, At);
                AI->FieldHunt.Record(Walker.Encounter, Wolf, Original);
                if (!TestTrue(TEXT("同人同命重控清除助攻，迟到直击不能恢复旧贡献"),
                    Original.Actor.Life == Assist.Pawn->Actions().Life() && !Original.Actor.Current() &&
                    Original.Binding == Assist.Session->BindingId() && Hits.IsEmpty())) return true;

                const FGHActorAuthority Rebound(*Assist.Pawn);
                const FGHArrowSource InFlight(*Assist.Pawn);
                Hit(*Assist.Pawn, 1);
                if (!TestTrue(TEXT("重控后新命中可计入"), Hits.Num() == 1 && Hits[0].Source == Rebound)) return true;
                FGHSessionSnapshot Saved;
                Assist.Session->ReleasePlayer(Saved);
                Assist.Session->RestorePlayer(MoveTemp(Saved));
                AI->FieldHunt.Prune(Walker.Encounter, &Wolf, At);
                if (!TestTrue(TEXT("换绑会话后旧贡献和在途箭失效，新箭仍有效"),
                    !Rebound.Actor.Current() && FGHActorIntent::From(Assist.Pawn->GetController()).Current() == Assist.Pawn &&
                    Rebound.Binding != Assist.Session->BindingId() &&
                    !Rebound.Current() && Hits.IsEmpty() && !InFlight.Get() &&
                    FGHArrowSource(*Assist.Pawn).Get() == Assist.Pawn)) return true;
            }
            Hit(*Assist.Pawn, 1);
            if (!TestTrue(TEXT("当前控制期同一角色只登记一份贡献"), Hits.Num() == 1 &&
                Hits[0].Source.Current() == Assist.Pawn && Hits[0].Accepted == 1 &&
                Hits[0].Source.Session.Get() == Assist.Session)) return true;
            if (I == 0)
            {
                // 在独立副本上推进时间或使贡献失效，保留真实玩家的生命、会话和最后命中时间。
                auto Probe = Walker.Encounter;
                Probe.Contributions[0].LastHitTime = 0.;
                AI->FieldHunt.Prune(Probe, &Wolf, AI->FieldHunt.Rules->CreditSeconds);
                if (!TestTrue(TEXT("贡献有效期包含截止时刻"), Probe.Contributions.Num() == 1)) return true;
                AI->FieldHunt.Prune(Probe, &Wolf, AI->FieldHunt.Rules->CreditSeconds + 1.);
                if (!TestTrue(TEXT("过期贡献移除"), Probe.Contributions.IsEmpty())) return true;
                const double Time = Hits[0].LastHitTime;
                const FVector Far = Assist.Pawn->GetActorLocation() + FVector(AI->FieldHunt.Rules->CreditRangeCm + 1., 0., 0.);
                Probe = Walker.Encounter;
                AI->FieldHunt.Prune(Probe, &Wolf, Time, Far);
                if (!TestTrue(TEXT("结算距离外的玩家无助攻进度"), Probe.Contributions.IsEmpty())) return true;
                Probe = Walker.Encounter;
                ++Probe.Contributions[0].Accepted;
                AI->FieldHunt.Prune(Probe, &Wolf, Time);
                if (!TestTrue(TEXT("越界的接单记录不能继承旧命中"), Probe.Contributions.IsEmpty())) return true;
                Probe = Walker.Encounter;
                --Probe.Contributions[0].Source.Actor.Life;
                AI->FieldHunt.Prune(Probe, &Wolf, Time);
                if (!TestTrue(TEXT("旧生命贡献移除"), Probe.Contributions.IsEmpty())) return true;
                Probe = Walker.Encounter;
                Probe.Contributions[0].Source.Session.Reset();
                AI->FieldHunt.Prune(Probe, &Wolf, Time);
                if (!TestTrue(TEXT("失效会话贡献移除"), Probe.Contributions.IsEmpty())) return true;
                Probe = Walker.Encounter;
                --Probe.Generation;
                AI->FieldHunt.Prune(Probe, &Wolf, Time);
                if (!TestTrue(TEXT("上代野兽的贡献不能继承"), Probe.Contributions.IsEmpty())) return true;
            }

            // 击杀者只打致命一箭，检验击败通知前已经登记最后一击。
            if (I == 0)
            {
                auto* Table = const_cast<FGHLootTable*>(Catalogs.Loot().Find(7101));
                if (!TestNotNull(TEXT("野外掉落表"), Table)) return true;
                const FGHActorAuthority Original(*Killer.Pawn);
                FGHFieldHunt::FEncounter Pending;
                Pending.Open(Wolf.Encounter());
                AI->FieldHunt.Record(Pending, Wolf, Original);
                if (!TestEqual(TEXT("换控对照保留命中时的击杀者"), Pending.Contributions.Num(), 1)) return true;
                TGuardValue<TArray<uint32>> Invalid(Table->Weights, TArray<uint32>{});
                Hit(*Killer.Pawn, Wolf.Health());
                AI->OnDefeated(Wolf, FGHActorAuthority(*Assist.Pawn), World->GetTimeSeconds());
                if (!TestTrue(TEXT("击败后抽取失败，改报击杀者不能顶替原奖励或重复发助攻"),
                    !Wolf.Health() && !Walker.Encounter.Generation && Walker.Encounter.Contributions.IsEmpty() &&
                    AI->FieldHunt.DefeatSerial == 1 && K.Revision == BeforeK && !K.Loot.Pending && !K.Quest.Get(5191).Progress &&
                    Killer.Session->RewardQueue().HasDeferred() && A.Revision == BeforeA + 1 && A.Quest.Get(5191).Progress == 1 &&
                    !A.Loot.Pending && !Assist.Session->RewardQueue().HasDeferred())) return true;
                // 独立遭遇使用新序号，避免同号去重掩盖按接管者错误发奖。
                auto Replay = AI->FieldHunt;
                auto* First = Killer.Pawn->GetController();
                auto* Second = Assist.Pawn->GetController();
                First->UnPossess();
                Second->UnPossess();
                Second->Possess(Killer.Pawn);
                ON_SCOPE_EXIT
                {
                    Second->UnPossess();
                    Second->Possess(Assist.Pawn);
                    First->Possess(Killer.Pawn);
                };
                if (!TestTrue(TEXT("同一生命已由另一在线玩家控制"),
                    GH::Players::FindOnlineSession(Killer.Pawn, World) == Assist.Session &&
                    Original.Actor.Life == Killer.Pawn->Actions().Life() && !Original.Current())) return true;
                Replay.Defeated(Pending, Wolf, Original, World->GetTimeSeconds(), Catalogs);
                if (!TestTrue(TEXT("换控后正常封存击败，接管者不继承任务、掉落或补发权益"),
                    Replay.DefeatSerial == 2 && !Pending.Generation && Pending.Contributions.IsEmpty() &&
                    A.Revision == BeforeA + 1 && A.Quest.Get(5191).Progress == 1 &&
                    !A.Loot.Pending && !Assist.Session->RewardQueue().HasDeferred())) return true;
                Retry->Killer = Killer.Session;
                Retry->BeforeK = BeforeK;
                Retry->BeforeA = BeforeA;
                return false;
            }
            Hit(*Killer.Pawn, Wolf.Health());
            if (!TestTrue(TEXT("击败只分配一个世界序号并封存本生命贡献"),
                !Wolf.Health() && Wolf.Phase() == EGHWildPhase::Down && !Walker.Encounter.Generation &&
                Walker.Encounter.Contributions.IsEmpty() && AI->FieldHunt.DefeatSerial == I + 1)) return true;
            if (!TestTrue(TEXT("双方各推进一次，仅击杀者新增一份掉落"),
                K.Revision == BeforeK + 1 && A.Revision == BeforeA + 1 &&
                K.QuestChanged == K.Revision && A.QuestChanged == A.Revision &&
                K.Quest.Get(5191).Stage == EGHQuest::Ready && A.Quest.Get(5191).Stage == EGHQuest::Ready && K.Quest.Get(5191).Progress == 2 && A.Quest.Get(5191).Progress == 2 &&
                K.LootChanged == K.Revision && A.LootChanged == AssistLoot && A.Loot.Pending == I &&
                K.Loot.Pending == 1 && K.Loot.TableId == 7101 && K.Loot.Version > 0 && K.Loot.Amount == 1 &&
                (K.Loot.Material == GH::Inventory::Wood || K.Loot.Material == GH::Inventory::Stone))) return true;
            AI->OnDefeated(Wolf, FGHActorAuthority(*Killer.Pawn), World->GetTimeSeconds());
            if (!TestTrue(TEXT("重复击败通知不再分配序号或改写个人日志"),
                AI->FieldHunt.DefeatSerial == I + 1 && K.Revision == BeforeK + 1 && A.Revision == BeforeA + 1 &&
                K.Quest.Get(5191).Progress == I + 1 && A.Quest.Get(5191).Progress == I + 1 && K.Loot.Pending == 1 && A.Loot.Pending == I)) return true;
        }
        UE_LOG(LogTemp, Display, TEXT("ServerFieldHunt OK players=2 wolves=2 progress=2 loot=1"));
        return true;
    }));
    return true;
}
#endif
