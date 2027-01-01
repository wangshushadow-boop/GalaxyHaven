#include "Players/GHPlayerSession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHOfferCatalog.h"
#include "Engine/Engine.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourneyPlans.h"
#include "Journey/GHJourneyService.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Quest/GHQuestPlans.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGrowthTest, "GalaxyHaven.Server.Growth",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGrowthTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("中央主星专服"), World)) return false;
    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector)
    {
        using namespace GH;
        using A = EGHAction;
        using R = EGHResult;
        using K = EGHQuestKind;
        auto* Game = World->GetGameState<AGHGalaxyGameState>();
        auto* Counter = AGHFieldStation::StationAt(*World, EGHStationSite::Service);
        if (!TestTrue(TEXT("主星公共服务站"), Counter && Game->Planet().Role() == EGHPlanetRole::Hub)) return false;

        TArray<AActor*> Actors;
        ON_SCOPE_EXIT { for (auto* Actor : Actors) if (IsValid(Actor)) Actor->Destroy(); };
        struct FUser
        {
            AGHPlanetCharacter* Pawn;
            UGHPlayerSession* Session;
            UGHInventoryComponent* Bag;
        };
        FUser Users[2]{};
        for (auto& User : Users)
        {
            auto* PC = World->SpawnActor<APlayerController>();
            const auto Foot = Counter->GetActorLocation() + Counter->GetActorUpVector() * 110. +
                Counter->GetActorRightVector() * (&User == &Users[0] ? -150. : 150.);
            User.Pawn = World->SpawnActor<AGHExplorerCharacter>(Foot, Counter->GetActorRotation());
            Actors.Add(User.Pawn);
            Actors.Add(PC);
            if (!TestTrue(TEXT("创建两名独立玩家"), User.Pawn && PC)) return false;
            User.Bag = NewObject<UGHInventoryComponent>(PC);
            User.Bag->RegisterComponent();
            User.Bag->RestorePlayer({});
            User.Session = NewObject<UGHPlayerSession>(PC);
            User.Session->RegisterComponent();
            User.Session->RestorePlayer({});
            PC->Possess(User.Pawn);
        }

        int32 Sequence = 0;
        const auto Request = [&](FUser& User, A Action, int32 Id, int32 Slot, int32 PlaceId)
        {
            const auto& J = User.Session->State();
            const auto& Bag = User.Bag->GetSnapshot();
            FGHJourneyRequest Intent;
            Intent.Id = ++Sequence;
            Intent.Action = Action;
            Intent.DefinitionId = Id;
            Intent.EquipmentSlot = Slot;
            Intent.Journal = J.Revision;
            Intent.Inventory = Bag.Revision;
            Intent.Layout = Bag.Layout.Version;
            Intent.PlaceId = PlaceId;
            if (const auto* Place = J.Production.Find(PlaceId))
            {
                Intent.OrderId = Place->Order.Id;
                Intent.OrderStage = Place->Order.Stage;
            }
            Intent.CatalogVersion = Journey::SelectDefinition(*Game, Action, Id).Version;
            Intent.PriceVersion = Offers::QuoteVersion(Action, World, Intent.CatalogVersion);
            Intent.Motion.Capture(*User.Pawn);
            return Intent;
        };
        const auto Act = [&](FUser& User, A Action, int32 Id = 0, int32 Slot = INDEX_NONE, int32 PlaceId = 0)
        {
            return FGHJourneyService::Decide(*User.Session, Request(User, Action, Id, Slot, PlaceId));
        };
        auto& Owner = Users[0];
        auto& Peer = Users[1];
        const auto& J = Owner.Session->State();
        const auto& Bag = Owner.Bag->GetSnapshot();
        const auto Interrupt = [&](A Action, int32 Id, int32 Slot = INDEX_NONE)
        {
            const FGHActorIntent Original(*Owner.Pawn);
            const auto OldBag = Bag;
            const auto Balance = J.Wallet.Balance;
            const int32 Revision = J.Revision;
            const auto Reservations = Owner.Bag->Reservations;
            Owner.Bag->Reservations.BindLambda([&]
            {
                auto* PC = Owner.Pawn->GetController();
                PC->UnPossess();
                PC->Possess(Owner.Pawn);
                return J.PendingGrants();
            });
            const auto Result = Act(Owner, Action, Id, Slot);
            Owner.Bag->Reservations = Reservations;
            return Result == R::Stale && !Original.Matches(*Owner.Pawn) && J.Revision == Revision &&
                J.Wallet.Balance == Balance && FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&OldBag, &Bag, 0);
        };
        FText Error;
        Inventory::FAmounts Materials{};
        Materials[Inventory::Wood] = 3;
        Materials[Inventory::Metal] = 2;
        if (!TestTrue(TEXT("公共加工无需私人设施"), Act(Owner, A::Open) == R::Success && Act(Peer, A::Open) == R::Success &&
            Owner.Bag->ApplyMaterials(Materials, Bag.Revision, Error) && J.Camp == Counter && Peer.Session->State().Camp == Counter))
            return false;
        const int32 Before = Bag.Revision;
        if (!TestTrue(TEXT("交易结算时重控不扣木材、不入账"), Interrupt(A::Trade, 1002))) return false;
        if (!TestTrue(TEXT("不能提前学技能或制造进阶装备"), Act(Owner, A::Learn, 3004) == R::Blocked &&
            Act(Owner, A::Learn, 3005) == R::Blocked && Act(Owner, A::CraftRecipe, 2013) == R::Blocked &&
            Act(Owner, A::Accept, 5015) == R::NotReady && Bag.Revision == Before && !J.Wallet.Balance)) return false;

        if (!TestTrue(TEXT("共用设备同时开工"), Act(Owner, A::Accept, 5014) == R::Success &&
            Act(Peer, A::StartRecipe, 2001) == R::Success)) return false;
        for (int32 N = 1; N <= 4; ++N)
        {
            if (!TestTrue(TEXT("只扣本人原料，按交单时的制造熟练度缩短新单工时"),
                Act(Owner, A::StartRecipe, 2001) == R::Success && Bag.Quantity(Inventory::Wood) == 8 - N * 2 &&
                J.Production.Places[0].Order.DurationMs == (N == 1 ? 3000 : 2700))) return false;
            // 只推进本人的离线计时。交付仍经过服务端的原料、工位和领取校验。
            FGHSessionSnapshot Saved;
            Owner.Session->ReleasePlayer(Saved);
            Saved.Production.FindChecked(0).Remaining = 0.f;
            Owner.Session->RestorePlayer(MoveTemp(Saved));
            if (!TestTrue(TEXT("本人可领且不能重复领，另一位的同号工单仍在加工"),
                Act(Owner, A::Collect) == R::Success && Act(Owner, A::Collect) != R::Success &&
                Bag.Quantity(Inventory::Plank) == N && Peer.Session->State().Production.Places[0].Order.Stage == EGHOrder::Running &&
                !Peer.Bag->GetSnapshot().Quantity(Inventory::Plank))) return false;
            if (N == 1 && !TestTrue(TEXT("领取后解锁制造进阶任务"), Act(Owner, A::TurnIn, 5014) == R::Success &&
                Act(Owner, A::Accept, 5015) == R::Success)) return false;
        }
        const auto* PackItem = Pack::FindItem(TEXT("VoyagePack"));
        if (!TestTrue(TEXT("已完成尚未交单不能制造，交单后扣三板两金属"),
            PackItem && Act(Owner, A::CraftRecipe, 2013) == R::Blocked && Act(Owner, A::TurnIn, 5015) == R::Success &&
            J.Quest.Proficiency(K::Craft) == 2 && Act(Owner, A::CraftRecipe, 2013) == R::Success &&
            Bag.Quantity(Inventory::Plank) == 1 && !Bag.Quantity(Inventory::Metal))) return false;
        const int32 PackSlot = Bag.Layout.EquipmentSource(PackItem->Entry);
        if (!TestTrue(TEXT("穿戴结算时重控不扩容，重新提交只生效一次"),
            Interrupt(A::Wear, 0, PackSlot) && !Bag.Layout.BonusSlots() && Act(Owner, A::Wear, 0, PackSlot) == R::Success &&
            Bag.Layout.BonusSlots() == 6 && !Peer.Bag->GetSnapshot().Layout.BonusSlots())) return false;

        // 把第二名玩家的已付款工单转成撤星待领单，经过真实权限、站点和库存提交。
        FGHSessionSnapshot SavedPeer;
        Peer.Session->ReleasePlayer(SavedPeer);
        auto& Places = SavedPeer.Journal.Production.Places;
        auto& Retired = Places.AddDefaulted_GetRef();
        Retired.Id = 1;
        Retired.bLost = true;
        Swap(Retired.Order, Places[0].Order);
        Retired.Order.Stage = EGHOrder::Ready;
        Peer.Session->RestorePlayer(MoveTemp(SavedPeer));
        if (!TestTrue(TEXT("主星只允许本人领取撤星成品一次，并释放交付预留"),
            Peer.Session->State().PendingGrants().Orders.Num() == 1 &&
            Act(Owner, A::Collect, 0, INDEX_NONE, 1) != R::Success &&
            Act(Peer, A::StartRecipe, 2001, INDEX_NONE, 1) == R::Blocked &&
            Act(Peer, A::Collect, 0, INDEX_NONE, 1) == R::Success &&
            Act(Peer, A::Collect, 0, INDEX_NONE, 1) != R::Success &&
            Peer.Bag->GetSnapshot().Quantity(Inventory::Plank) == 1 &&
            Peer.Session->State().PendingGrants().Orders.IsEmpty())) return false;

        // 纯穿脱只占用库存和布局版本，不能挤占工单或任务的日志额度。
        FGHSessionSnapshot AtLimit;
        Peer.Session->ReleasePlayer(AtLimit);
        AtLimit.Journal.Revision = MAX_int32;
        Peer.Session->RestorePlayer(MoveTemp(AtLimit));
        const auto& Items = Peer.Bag->GetSnapshot();
        const auto& Layout = Items.Layout;
        const int32 Free = Layout.FreeSlot(), Revision = Items.Revision, Version = Layout.Version;
        constexpr int32 Head = Pack::WearSlot(Pack::EWearSlot::Helmet);
        const auto Helmet = Layout.Slots[Head];
        auto Remove = Request(Peer, A::Remove, 0, Head, 0);
        // 模拟预留查询中途发生的箱子入账。旧试算不得覆盖新库存，原格位仍可重新试算。
        const auto SavedReservations = Peer.Bag->Reservations;
        Peer.Bag->Reservations.BindLambda([&]
        {
            const auto Pending = Peer.Session->State().PendingGrants();
            auto Next = Items;
            ++Next.Chest[Inventory::Wood];
            ++Next.Revision;
            Peer.Bag->CommitSnapshot(MoveTemp(Next), Revision, Version, []{}, Inventory::EGrant::Chest, &Pending);
            return Pending;
        });
        const auto Interrupted = FGHJourneyService::Decide(*Peer.Session, Remove);
        Peer.Bag->Reservations = SavedReservations;
        if (!TestTrue(TEXT("预留期间库存变化，拒绝旧试算并保留箱子入账"), Interrupted == R::Stale &&
            Items.Revision == Revision + 1 && Items.Chest[Inventory::Wood] == 1 &&
            Layout.Version == Version && Layout.Slots[Head] == Helmet)) return false;
        Remove.Id = ++Sequence;
        if (!TestTrue(TEXT("日志耗尽且仅库存版本变化，营地仍可按原格位卸装"), !Peer.Session->State().CanAdvance() &&
            Free != INDEX_NONE && Helmet.Count == 1 && FGHJourneyService::Decide(*Peer.Session, Remove) == R::Success &&
            Layout.Slots[Free] == Helmet && !Layout.Slots[Head].Count && Items.Revision == Revision + 2 &&
            Items.Chest[Inventory::Wood] == 1 &&
            Layout.Version == Version + 1 && Peer.Session->State().Revision == MAX_int32)) return false;
        Peer.Bag->ServerMove(FGHActorIntent(*Peer.Pawn), Free, Head, 1, Layout.Version);
        if (!TestTrue(TEXT("拖拽穿回原装备也只推进库存和布局版本"), Layout.Slots[Head] == Helmet &&
            !Layout.Slots[Free].Count && Items.Revision == Revision + 3 && Layout.Version == Version + 2 &&
            Peer.Session->State().Revision == MAX_int32)) return false;
        Remove.Id = ++Sequence;
        Remove.Inventory = Items.Revision;
        Peer.Bag->ServerMove(FGHActorIntent(*Peer.Pawn), Head, Free, 1, Version);
        if (!TestTrue(TEXT("原物回到原格后，两入口仍拒绝过期格位版本"),
            FGHJourneyService::Decide(*Peer.Session, Remove) == R::Stale && Layout.Slots[Head] == Helmet &&
            Layout.Version == Version + 2 && Items.Revision == Revision + 3)) return false;

        // 模拟资源星采集和击败的权威事件，真实接单、交单、学习、授予和施放均经旅程入口。
        for (int32 Id : {5010, 5012, 5001, 5013})
        {
            if (!TestTrue(TEXT("顺序接取探索与讨伐委托"), Act(Owner, A::Accept, Id) == R::Success)) return false;
            auto Next = J.Quest;
            const auto& Goal = Next.Get(Id);
            if (Goal.Kind == K::Gather)
            {
                Inventory::FAmounts Yield{};
                Yield[Goal.Material] = Goal.Target;
                if (!TestTrue(TEXT("采集材料和进度使用同一库存版本"), Owner.Bag->ApplyMaterials(Yield, Bag.Revision, Error) &&
                    Quests::CreditGather(Next, Yield, Bag.Revision, EGHPlanetRole::Resource))) return false;
            }
            else for (int32 N = 0; N < Goal.Target; ++N) Quests::CreditDefeat(Next, Goal.Kind, Goal.MonsterId);
            Owner.Session->CommitQuest(MoveTemp(Next), J.Wallet);
            if (!TestTrue(TEXT("每次交单增加对应路线熟练度"), Act(Owner, A::TurnIn, Id) == R::Success)) return false;
        }
        const int64 Coins = J.Wallet.Balance;
        if (!TestTrue(TEXT("新技能须学习，重复申请不扣钱"), J.Quest.Proficiency(K::Gather) == 2 &&
            J.Quest.Proficiency(K::Defeat) == 2 && Act(Owner, A::Learn, 3004) == R::Success &&
            Act(Owner, A::Learn, 3005) == R::Success && Act(Owner, A::Learn, 3005) == R::Already &&
            J.Wallet.Balance == Coins - 43 && Owner.Pawn->KnowsDash(3004) && Owner.Pawn->KnowsDash(3005))) return false;
        Owner.Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const int32 Stamina = Owner.Pawn->Stamina();
        if (!TestTrue(TEXT("突阵使用探索熟练度结算体力"), Act(Owner, A::Dash, 3005) == R::Success &&
            Owner.Pawn->Stamina() == Stamina - 20 && !Peer.Pawn->KnowsDash(3005))) return false;
        const int64 Cooldown = Owner.Pawn->DashCooldownMs(3005);
        return TestTrue(TEXT("讨伐二级使突阵冷却从 1200 毫秒降至 960 毫秒"), Cooldown >= 959 && Cooldown <= 961);
    });
}
#endif
