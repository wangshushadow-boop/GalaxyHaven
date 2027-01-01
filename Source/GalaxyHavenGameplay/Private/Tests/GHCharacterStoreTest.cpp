#include "Players/GHCharacterRecord.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHSkillCatalog.h"
#include "Combat/GHRangedWeapons.h"
#include "Coop/GHCoopComponent.h"
#include "Data/GHBusinessDefaults.h"
#include "Economy/GHCommerce.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHServerTime.h"
#include "EngineUtils.h"
#include "Home/GHHomeFixtures.h"
#include "Home/GHHomeWorld.h"
#include "Containers/Ticker.h"
#include "Planet/GHHomeTerrain.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlayerSave.h"

// 放置事务在 FinishSpawning 之前保存。直接复核候选实体是否出现在存档、下次开星能否原样重建。
static bool RoundTripHomeFixtures()
{
    auto* Source = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Target = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { Target->DestroyWorld(false); Source->DestroyWorld(false); };
    const FTransform Pose(FVector(1000., 250., 180.));
    auto* Chest = Source->SpawnActorDeferred<AGHStorageChest>(AGHStorageChest::StaticClass(), Pose);
    auto* Mill = Source->SpawnActorDeferred<AGHFieldStation>(AGHFieldStation::StaticClass(), FTransform::Identity);
    if (!Chest || !Mill) return false;
    auto* Session = NewObject<UGHPlayerSession>(Mill);
    Mill->SetMillFloor(*Session, 14, 8001, {14, 18});
    Session->InstallMill(*Mill);
    Mill->BindOperator(*Session, true);
    TArray<uint8> Buffer;
    FMemoryWriter Writer(Buffer, true);
    const bool bSaved = GH::Home::SerializeFixtures(*Source, Writer);
    Chest->FinishSpawning(Pose);
    Mill->FinishSpawning(FTransform::Identity);
    FMemoryReader Reader(Buffer, true);
    if (!bSaved || !GH::Home::SerializeFixtures(*Target, Reader) || !Reader.AtEnd()) return false;
    bool bChest = false, bMill = false;
    for (auto* Item : TActorRange<AGHStorageChest>(Target)) bChest = Item->GetActorTransform().Equals(Pose);
    for (auto* Item : TActorRange<AGHFieldStation>(Target))
        bMill = Item->WorkplaceId == Mill->WorkplaceId && Item->FloorId == 14 && Item->FacilityId == 8001 &&
            Item->ProtectedSupports().Num() == 2;
    return bChest && bMill;
}

// 存取请求先于到期计时器到达。旧批次只收一次，新谷种不能从上一批到期时开始生长。
static bool DelayedFarmDeposit(FGHGalaxyHost& Host)
{
    using namespace GH::Inventory;
    auto* PC = Host.Worlds.FindChecked(Host.Entry)->SpawnActor<APlayerController>();
    if (!PC) return false;
    ON_SCOPE_EXIT { PC->Destroy(); };
    auto* Session = NewObject<UGHPlayerSession>(PC);
    auto* Inventory = NewObject<UGHInventoryComponent>(PC);
    Session->RegisterComponent();
    Inventory->RegisterComponent();
    const auto Seed = MaterialIndex(TEXT("Seed")), Grain = MaterialIndex(TEXT("Grain"));
    if (Seed >= MaterialCount() || Grain >= MaterialCount()) return false;
    FAmounts Held{};
    Held[Seed] = 1;
    FGHPlayerInventory Start;
    Start.Snapshot.Revision = 1;
    Start.Snapshot.Chest.Init(0, MaterialCount());
    Start.Snapshot.Layout.Initialize(Held);
    Inventory->RestorePlayer(MoveTemp(Start));
    const auto& Bag = Inventory->GetSnapshot();
    const int32 Revision = Bag.Revision;
    const int64 Now = GH::Time::Now();
    FGHSessionSnapshot Saved;
    auto& Farm = Saved.Journal.Production.Farm;
    Farm.MaterialLimit = Bag.MaterialLimit;
    Farm.Field.bBuilt = Farm.bHired = true;
    Farm.Field.Due = Now - 300;
    Farm.ChangedAt = Farm.Field.Due - 1;
    Farm.Field.Input = 1;
    Farm.Field.Output = 4;
    Session->RestorePlayer(MoveTemp(Saved));

    auto* Pawn = PC->GetWorld()->SpawnActor<AGHExplorerCharacter>();
    if (!Pawn) return false;
    ON_SCOPE_EXIT { Pawn->Destroy(); };
    PC->Possess(Pawn);
    const FGHActorAuthority Author(*Pawn);
    auto& Transfer = Inventory->CommitTransfer;
    const auto& Live = Session->State().Production.Farm;
    const auto InReach = []{ return true; };
    if (!Transfer.IsBound() || Transfer.Execute(*Inventory, Author, [](FGHInventorySnapshot&){ return EGHResult::Stale; }, InReach)
        != EGHResult::Stale || Live.Field.Settled || Bag.Chest[Grain] || Bag.Revision != Revision) return false;
    const auto Deposit = [&](FGHInventorySnapshot& Next)
    {
        ++Next.Chest[Seed];
        Held[Seed] = -1;
        return InventoryResult(Next.PlanMaterials(Held));
    };
    if (Transfer.Execute(*Inventory, Author, Deposit, []{ return false; }) != EGHResult::Stale ||
        Live.Field.Settled || Bag.Chest[Grain] || Bag.Revision != Revision || Bag.Quantity(Seed) != 1) return false;
    if (Transfer.Execute(*Inventory, Author, Deposit, InReach) != EGHResult::Success) return false;
    FGHPlayerSlot Slot;
    Slot.Current = TEXT("H2");
    const auto Record = Slot.Capture(*Session, Bag, {}, Session->State());
    const auto& Log = Record.FarmEvents;
    return Bag.Revision == Revision + 1 && Bag.Chest[Grain] == 4 && !Bag.Chest[Seed] && !Bag.Quantity(Seed) &&
        Live.Field.Settled == 1 && Record.FarmPlanet == Slot.Current && Log.Num() == 2 &&
        Log[0].Action == EGHFarmAction::Harvest && Log[0].At == Now - 300 &&
        Log[1].Action == EGHFarmAction::Sow && Log[1].At >= Now &&
        Live.Field.Due == Log[1].At + FGHFarmTerms::Current().FieldSeconds;
}

// 模拟抽取失败后退出。重读快照时，后到的已抽结果仍用原值，世界击败序号则重新起算。
static bool RoundTripDeferredRewards(FGHGalaxyHost& Host, FGHCharacterRecord Record)
{
    using namespace GH;
    constexpr auto Site = EGHMonsterSite::Camp;
    auto* Game = Host.Worlds.FindChecked(Host.Entry)->GetGameState<AGHGalaxyGameState>();
    if (!Game || Quests::AcceptQuest(Record.Journal.Quest, Game->Catalogs().Quests().Find(5001)) != EGHResult::Success)
        return false;
    Record.Planet = Host.Entry;
    Record.Drops.Reset();
    FGHPlayerSlot Slot;
    Slot.Restore(MoveTemp(Record));
    auto* Player = NewObject<UGHPlayerSession>(Game);
    Player->RestorePlayer(MoveTemp(Slot.Offline->Session));
    const FGHDeferredReward First{Site, 6001, 11, 11, 7, 1, 7001, 42, {}};
    const FGHDeferredReward Second{Site, 6002, 12, 12, 7, 0, 7002, 42,
        {Rewards::MakeDrawId(12, 7), 7002, 23, Inventory::Wood, 3}};
    const auto Unavailable = [](const FGHDeferredReward&){ return TOptional<FGHRewardDrop>{}; };
    if (!Player->DeferReward(First, Unavailable) || Player->DeferReward(First, Unavailable) ||
        !Player->DeferReward(Second, Unavailable) ||
        !Player->RewardQueue().NeedsSave() || Player->State().Loot.Pending) return false;
    // 每次通过正式角色读写入口重新构造槽位与会话，覆盖补发前、补发后两次重启。
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        const auto& Bag = Slot.Offline->Inventory;
        auto Saved = Slot.Capture(*Player, Bag.Snapshot, Bag.Ammo, Player->State());
        FGHCharacterRecord Loaded;
        if (Saved.Deferred.Num() != (Pass ? 0 : 2) || !FGHCharacterRecord::Write.Execute(Host.Seed, 1, MoveTemp(Saved)) ||
            !FGHCharacterRecord::Read.Execute(Host.Seed, 1, Loaded)) return false;
        if (Pass && (Loaded.Drops.Num() != 2 || Loaded.Drops[1].TableVersion != 23 ||
            Loaded.Drops[1].Amount != 3 || Loaded.Drops[1].Material != Inventory::Wood)) return false;
        Slot = {};
        Slot.Restore(MoveTemp(Loaded));
        Player = NewObject<UGHPlayerSession>(Game);
        Player->RestorePlayer(MoveTemp(Slot.Offline->Session));
        if (Player->RewardQueue().HasDeferred() || Player->State().Loot.Pending != 2 ||
            Player->State().Quest.Get(5001).Progress != 1 || Player->RewardQueue().NeedsSave() != (Pass == 0)) return false;
    }
    auto Next = First;
    Next.Serial = Next.Encounter = 1;
    return Player->DeferReward(Next, Unavailable) && !Player->DeferReward(Next, Unavailable);
}

// 满箱旁还有一批成熟谷物。第一次领满背包后按正式角色快照重登，只能再领余额。
static bool RoundTripFarmClaim(FGHGalaxyHost& Host, FGHCharacterRecord Record)
{
    using namespace GH;
    const auto Grain = Inventory::MaterialIndex(TEXT("Grain"));
    auto& Chest = Record.Assets.FindChecked(TEXT("H2")).Chest;
    if (!Chest.IsValidIndex(Grain)) return false;
    Chest[Grain] = Record.Bag.MaterialLimit;
    Record.Drops.Reset();
    FGHCharacterRecord Recovered;
    if (!Record.RecoverHome(TEXT("H2"), 131, 180) || Record.FarmPlanet != TEXT("H2") ||
        Record.FarmEvents.Num() != 1 || Record.FarmEvents[0].Action != EGHFarmAction::Harvest ||
        Record.FarmEvents[0].At != 180 || Record.FarmEvents[0].Output != 4 ||
        !FGHCharacterRecord::Write.Execute(Host.Seed, 1, Record) ||
        !FGHCharacterRecord::Read.Execute(Host.Seed, 1, Recovered) || !Recovered.FarmEvents.IsEmpty()) return false;
    FGHPlayerSlot Slot;
    Slot.Restore(MoveTemp(Recovered));
    auto& Data = *Slot.Offline;
    auto& Bag = Data.Inventory.Snapshot;
    auto* Session = NewObject<UGHPlayerSession>(Host.Worlds.FindChecked(Host.Entry)->GetGameState<AGHGalaxyGameState>());
    Session->RestorePlayer(MoveTemp(Data.Session));
    const auto Old = Session->State().Loot;
    int32 Taken = 0;
    if (Old.Amount != Bag.MaterialLimit + 4 || Rewards::PlanLoot(Old, Bag, Taken) != EGHResult::Success ||
        Taken != Bag.MaterialLimit || Bag.Quantity(Grain) != Taken) return false;
    Session->CollectReward(Taken);
    if (Session->RewardQueue().CanCollect(Old) || Session->State().Loot.Amount != 4 ||
        Rewards::PlanLoot(Session->State().Loot, Bag, Taken) != EGHResult::NoRoom || Taken) return false;

    auto Saved = Slot.Capture(*Session, Bag, Data.Inventory.Ammo, Session->State());
    FGHCharacterRecord Reloaded;
    if (!FGHCharacterRecord::Write.Execute(Host.Seed, 1, MoveTemp(Saved)) ||
        !FGHCharacterRecord::Read.Execute(Host.Seed, 1, Reloaded)) return false;
    FGHPlayerSlot Next;
    Next.Restore(MoveTemp(Reloaded));
    auto& Queue = Next.Offline->Session.Rewards;
    auto& Pack = Next.Offline->Inventory.Snapshot;
    FGHLootSummary Head;
    Queue.Refresh(Head);
    Inventory::FAmounts Change{};
    Change[Grain] = -4;
    if (Head.HomeId != TEXT("H2") || Head.Amount != 4 || Pack.Quantity(Grain) != Pack.MaterialLimit ||
        Pack.PlanMaterials(Change) != Inventory::EChange::Success ||
        Rewards::PlanLoot(Head, Pack, Taken) != EGHResult::Success || Taken != 4) return false;
    Queue.Collect(Head, Taken);
    return !Head.Pending && Pack.Quantity(Grain) == Pack.MaterialLimit && !Queue.CanCollect(Head);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCharacterStoreTest, "GalaxyHaven.Server.CharacterStore",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCharacterStoreTest::RunTest(const FString&)
{
    using namespace GH;
    int32 Step = INDEX_NONE;
    if (!PlayerTests::HasIsolatedSave() || !FParse::Value(FCommandLine::Get(), TEXT("GHSaveStep="), Step)) return false;
    FGHGalaxyHost* Host = nullptr;
    for (const auto& C : GEngine->GetWorldContexts())
        if (C.World() && C.World()->GetNetMode() == NM_DedicatedServer && (Host = FGHGalaxyHost::For(*C.World()))) break;
    // 首轮没有客户端，主动读取专服登记表，后两轮也独立核对数据库中的角色名。
    GH::Home::FRegistry Registry;
    if (!Host || !GH::Home::Save.IsBound() || !GH::Home::LoadRegistry.IsBound() ||
        !GH::Home::LoadRegistry.Execute(Host->Seed, Registry) || Registry.Names.Num() != 2) return false;

    if (!Coop::Read.IsBound() || !Coop::Write.IsBound()) return false;
    const GH::Time::FBootClock Tick{FGuid(1, 2, 3, 4), 1537};
    constexpr auto Guild = EGHCoopTopic::Guild;
    FGHCoopState Group;
    if (!Coop::Read.Execute(Host->Seed, Guild, Group)) return false;
    if (Step)
    {
        if (!TestTrue(TEXT("重启后恢复原启动标识和毫秒计时原点"),
            Group.Boot == Tick.Boot && Group.TimeAt(Tick.Millis) == 100 &&
            Group.TimeAt(Tick.Millis + 999) == 100 && Group.TimeAt(Tick.Millis + 1000) == 101)) return false;
        const auto* Saved = Group.Guild.Find(Registry.Names[0]);
        if (!TestTrue(TEXT("专服重启换槽后，公会仓和流水跟随原角色"), Group.Revision == 2 && Saved &&
            Saved->Leader == Registry.Names[0] && Saved->Stock[Inventory::Plank] == 1 && Saved->EntryCount == 1 &&
            Coop::ReadGuildLedger.IsBound() && Coop::ReadGuildLedger.Execute(Host->Seed, 0, 0, Group.Guild) &&
            Group.Guild.Ledger.Num() == 1 && Group.Guild.Ledger[0].Actor == Saved->Leader &&
            Group.Guild.Ledger[0].Balance == 1))
            return false;
    }
    constexpr int32 Cargo = 5011;
    FGHCharacterRecord Visitor;
    if (!TestTrue(TEXT("交换登录槽位后新角色仍为空档"), FGHCharacterRecord::Read.Execute(
        Host->Seed, Step ? 1 : 0, Visitor) && Visitor.Planet.IsEmpty())) return false;
    if (!Step)
    {
        if (!TestTrue(TEXT("家园箱子、工位和占用支撑重建"), RoundTripHomeFixtures())) return false;
        if (!TestTrue(TEXT("延迟结算、补料和开工只提交一次，失败不留流水"), DelayedFarmDeposit(*Host))) return false;
        // 首次用位置 1 持久化。模拟在 B1 结算前进程中断，只有在途订单可见。
        FGHCharacterRecord Record;
        Record.Planet = TEXT("B1");
        Record.Journal.Wallet.RentGoal = GetDefault<UGHOfferTuning>()->FirstRentGoal;
        Record.Journal.Wallet.PlayedMs = 1234;
        Record.Journal.Wallet.FirstSkillMs = 1000;
        Record.Journal.Skills.RecordLearning(Skills::DefaultDash);
        Record.Drops.Add(FGHRewardDrop{42, 1, 2, Inventory::Metal, 2});
        auto& Bag = Record.Bag;
        Bag.Revision = Bag.Layout.Version = 1;
        Bag.Stock.Init(0, Stock::SlotCount);
        Bag.Fractions.Init(0, Inventory::MaterialCount());
        Bag.Chest.Init(0, Inventory::MaterialCount());
        Inventory::FAmounts Materials{};
        Materials[Inventory::Plank] = 4;
        Bag.Layout.Initialize(Materials);
        Record.Ammo.Spent.Init(0, Pack::MagazineCount());
        Record.Ammo.Arrows = 7;
        if (!TestTrue(TEXT("角色存档保留补发资格、原抽取结果和任务进度，重启仅结算一次"),
            RoundTripDeferredRewards(*Host, Record))) return false;
        auto& Forest = Record.Assets.Add(TEXT("A1"));
        Forest.Chest = Bag.Chest;
        auto& Work = Forest.Places.AddDefaulted_GetRef().Order;
        Work.Id = 7;
        Work.DefinitionId = 2001;
        Work.DurationMs = 3000;
        Work.Stage = EGHOrder::Running;
        Work.EndTime = 1.25;
        Work.Inputs.Init(0, Inventory::MaterialCount());
        Work.Outputs.Init(0, Inventory::MaterialCount());
        Work.Inputs[Inventory::Wood] = 2;
        Work.Outputs[Inventory::Plank] = 1;

        const auto* Game = Host->Worlds.FindChecked(Host->Entry)->GetGameState<AGHGalaxyGameState>();
        const auto* Offer = Game->Catalogs().Quests().Find(Cargo);
        FGHQuestLog Next;
        if (!TestTrue(TEXT("三板只扣一次"), Offer && Quests::LoadFreight(Record.Journal, *Offer,
            TEXT("A1"), Bag, Next) == EGHResult::Success && Bag.Quantity(Inventory::Plank) == 1)) return false;
        Record.Journal.Quest = MoveTemp(Next);

        // 在独立测试库真实往返一次。原料、成品、已领单和货运不会互相覆盖。
        auto Owner = Record;
        Owner.Planet = Host->Entry;
        {
            Coop::FContext C;
            C.Me = Registry.Names[1];
            C.Planet = Owner.Planet;
            C.bHub = true;
            Group.StartClock(Tick, 100);
            C.Now = Group.Updated = Group.TimeAt(Tick.Millis);
            C.Action = uint8(Coop::EGuild::Create);
            Coop::FEffect Effect;
            if (Group.Revision || !Coop::ApplyGuild(Group.Guild, C, Effect).IsEmpty()) return false;
            ++Group.Revision;
            if (!Coop::Write.Execute(Host->Seed, Guild, Group, 1, C, Effect, nullptr)) return false;
            auto Depositor = Owner;
            C.Action = uint8(Coop::EGuild::Deposit);
            C.Material = Inventory::Plank;
            C.Quantity = 1;
            if (!Coop::ApplyGuild(Group.Guild, C, Effect).IsEmpty() ||
                Owner.Journal.PendingGrants().PlanMaterials(Depositor.Bag, Effect.Materials) != Inventory::EChange::Success)
                return false;
            ++Group.Revision;
            Depositor.Journal.SettleBalance(Depositor.Journal.Wallet.Balance, Depositor.Journal.Wallet.PlayedMs);
            FGHCharacterRecord Stored;
            if (!TestTrue(TEXT("公会仓与个人材料同事务，错误角色、缺失快照和重放均拒绝"),
                !Coop::Write.Execute(Host->Seed, Guild, Group, 0, C, Effect, &Depositor) &&
                !Coop::Write.Execute(Host->Seed, Guild, Group, 1, C, Effect, nullptr) &&
                Coop::Write.Execute(Host->Seed, Guild, Group, 1, C, Effect, &Depositor) &&
                !Coop::Write.Execute(Host->Seed, Guild, Group, 1, C, Effect, &Depositor) &&
                FGHCharacterRecord::Read.Execute(Host->Seed, 1, Stored) && !Stored.Bag.Quantity(C.Material))) return false;
        }
        {
            auto Parcel = Owner;
            auto& Site = Parcel.Assets.Add(TEXT("H2"));
            Site.Chest = Bag.Chest;
            Site.Places.AddDefaulted();
            Site.Farm.MaterialLimit = Bag.MaterialLimit;
            Site.Farm.Field.bBuilt = true;
            Site.Farm.ChangedAt = 100;
            Site.Farm.bHired = true;
            Site.Farm.Checkpoint(99, Bag.MaterialLimit);
            FGHCharacterRecord Pending;
            if (!TestTrue(TEXT("回拨后的复工时间随星位读档"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Parcel) &&
                FGHCharacterRecord::Read.Execute(Host->Seed, 1, Pending) && Pending.Assets.Contains(TEXT("H2")) &&
                Pending.Assets.FindChecked(TEXT("H2")).Farm.bResumePending &&
                Pending.Assets.FindChecked(TEXT("H2")).Farm.ChangedAt == 100)) return false;
            Site.Farm.bHired = Site.Farm.bResumePending = false;
            Site.Farm.Field.Input = 1;
            Site.Farm.Field.Output = 4;
            Site.Farm.Field.Due = 130;
            FGHCharacterRecord Crops;
            if (!TestTrue(TEXT("重读未收获批次"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Parcel) &&
                FGHCharacterRecord::Read.Execute(Host->Seed, 1, Crops) && Crops.Assets.Contains(TEXT("H2")) &&
                Crops.Assets.FindChecked(TEXT("H2")).Farm.ChangedAt == 100)) return false;
            if (!TestTrue(TEXT("满仓回收分批领取，重登不重发"), RoundTripFarmClaim(*Host, Crops))) return false;
            auto Before = Crops;
            if (!TestTrue(TEXT("租期截止前成熟只交一次成品，恰在截止时成熟只退原料"),
                Crops.RecoverHome(TEXT("H2"), 131, 200) && Crops.RecoverHome(TEXT("H2"), 131, 201) &&
                Crops.FarmEvents.Num() == 1 && Crops.FarmEvents[0].At == 200 &&
                Crops.Drops.Num() == 2 && Crops.Drops.Last().Material == Inventory::MaterialIndex(TEXT("Grain")) &&
                Crops.Drops.Last().Amount == 4 && Before.RecoverHome(TEXT("H2"), 130, 200) &&
                Before.FarmEvents.Num() == 1 && Before.FarmEvents[0].At == 200 &&
                Before.Drops.Num() == 2 && Before.Drops.Last().Material == Inventory::MaterialIndex(TEXT("Seed")) &&
                Before.Drops.Last().Amount == 1)) return false;

            TArray<FGHMarketEntry> Quotes;
            if (!TestTrue(TEXT("读取主星区域报价"), Commerce::Read.IsBound() && Commerce::Trade.IsBound() &&
                Commerce::Read.Execute(Host->Seed, 1, Owner.Planet, Quotes))) return false;
            const auto* Offer = Quotes.FindByPredicate([](const auto& Row)
            {
                return Row.bRegional && Row.Material == Inventory::MaterialIndex(TEXT("Flour"));
            });
            Inventory::FAmounts Flour{};
            if (!Offer) return false;
            Flour[Offer->Material] = 1;
            auto Seller = Owner;
            if (Seller.Bag.PlanMaterials(Flour) != Inventory::EChange::Success) return false;
            FGHCommerceRequest Sale;
            Sale.Action = EGHCommerceAction::SellRegional;
            Sale.Material = Offer->Material;
            Sale.Id = Offer->Id;
            Sale.ExpiresAt = Offer->ExpiresAt;
            Sale.UnitPrice = Offer->UnitPrice;
            Sale.Quantity = 1;
            FGHCharacterRecord Paid;
            if (!TestTrue(TEXT("售出面粉后重读角色，货款和产品同时结清"),
                Commerce::Trade.Execute(Host->Seed, 1, Seller.Planet, Sale, Seller, Owner.Journal).IsEmpty() &&
                FGHCharacterRecord::Read.Execute(Host->Seed, 1, Paid) && !Paid.Bag.Quantity(Sale.Material) &&
                Paid.Journal.Wallet.Balance == Owner.Journal.Wallet.Balance + Sale.UnitPrice)) return false;
        }
        auto& Home = Owner.Assets.Add(TEXT("H2"));
        Home.Chest = Bag.Chest;
        Home.Chest[Inventory::Wood] = 7;
        auto& Service = Home.Places.AddDefaulted_GetRef();
        Service.Order = Work;
        Service.Order.HomeId = TEXT("H2");
        for (EGHOrder Stage : {EGHOrder::Running, EGHOrder::Ready, EGHOrder::Collected})
        {
            auto& Site = Home.Places.AddDefaulted_GetRef();
            Site.Id = Home.Places.Num() + 10;
            Site.Order = Work;
            Site.Order.HomeId = TEXT("H2");
            Site.Order.FacilityId = 8001;
            Site.Order.Stage = Stage;
            if (Stage != EGHOrder::Running) Site.Order.EndTime = 0.;
        }
        const auto List = FGHPlanetAssets::Manifest(Home.Chest, Home.Places);
        if (!TestTrue(TEXT("清单逐笔列出箱内物资、退料和成品，不含已领工单"),
            List.Contains(TEXT("×7")) && List.Contains(TEXT("工位 0 · 工单 7  退料")) &&
            List.Contains(TEXT("工位 12 · 工单 7  退料")) && List.Contains(TEXT("工位 13 · 工单 7  成品")) &&
            !List.Contains(TEXT("工位 14")))) return false;
        FGHCharacterRecord Restored;
        if (!TestTrue(TEXT("保存家园箱子和多个私人工位"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Owner) &&
            FGHCharacterRecord::Read.Execute(Host->Seed, 1, Restored) && Restored.Assets.Contains(TEXT("H2"))))
            return false;
        FGHPlayerSlot Rejoined;
        Rejoined.Restore(MoveTemp(Restored));
        const auto* Base = Rejoined.Holds.Find(TEXT("H2"));
        if (!TestTrue(TEXT("主星与异星物资隔离，工单按原工位和剩余时间重建"), Base &&
            Base->Inventory.Chest[Inventory::Wood] == 7 && !Rejoined.Offline->Inventory.Snapshot.Chest[Inventory::Wood] &&
            Base->Jobs.Work.FindRef(12).Remaining == 1.25f && Base->Jobs.Production.Places.Num() == 4 &&
            List == FGHPlanetAssets::Manifest(Base->Inventory.Chest, Base->Jobs.Production.Places))) return false;
        const auto Grants = Rejoined.Offline->Session.Journal.PendingGrants();
        int32 Refunds = 0;
        for (const auto& Batch : Grants.Orders)
            if (Batch.Alternative.IsValidIndex(Inventory::Wood) && Batch.Alternative[Inventory::Wood] == 2) ++Refunds;
        if (!TestTrue(TEXT("跨星保留家园公共工位及私人设施的退料，资源星公共单只预留成品"),
            Grants.Orders.Num() == 4 && Refunds == 2)) return false;
        if (!TestTrue(TEXT("退租重试不会重复派发物资或工单"), Owner.RecoverHome(TEXT("H2"), 150, 200) &&
            Owner.RecoverHome(TEXT("H2"), 150, 201) && Owner.Valid() && !Owner.Assets.Contains(TEXT("H2")) &&
            Owner.Assets.Contains(TEXT("A1")) && Owner.Drops.Num() == 2 && Owner.Drops.Last().Amount == 7 &&
            Owner.Drops.Last().Material == Inventory::Wood && Owner.Assets.Contains(Host->Entry))) return false;
        const auto& Claims = Owner.Assets.FindChecked(Host->Entry).Places;
        if (!TestTrue(TEXT("在制退料、完工交付、已领不再发放"), Claims.Num() == 4 &&
            Claims[1].bLost && Claims[1].SourcePlaceId == 0 && Claims[1].Order.Stage == EGHOrder::Refund &&
            Claims[2].SourcePlaceId == 12 && Claims[2].Order.Stage == EGHOrder::Refund && Claims[2].Order.Consumed(Inventory::Wood) == 2 &&
            Claims[3].SourcePlaceId == 13 && Claims[3].Order.Stage == EGHOrder::Ready && Claims[3].Order.Produced(Inventory::Plank) == 1))
            return false;
        auto& Second = Owner.Assets.Add(TEXT("H3"));
        Second.Chest = Bag.Chest;
        Second.Chest[Inventory::Wood] = 7;
        Second.Places.AddDefaulted();
        FGHCharacterRecord Recovered;
        if (!TestTrue(TEXT("相同材料连续回收且重登后仍可按来源核对"),
            Owner.RecoverHome(TEXT("H3"), 150, 200) && FGHCharacterRecord::Write.Execute(Host->Seed, 1, Owner) &&
            FGHCharacterRecord::Read.Execute(Host->Seed, 1, Recovered) && Recovered.Drops.Num() == 3 &&
            Recovered.Drops[0].HomeId.IsEmpty() && Recovered.Drops[1].HomeId == TEXT("H2") &&
            Recovered.Drops[2].HomeId == TEXT("H3"))) return false;
        const auto* Receipts = Recovered.Assets.Find(Host->Entry);
        if (!TestTrue(TEXT("代领工单保留来源星位和原工位"), Receipts && Receipts->Places.Num() == 4 &&
            Receipts->Places[2].Order.HomeId == TEXT("H2") && Receipts->Places[2].SourcePlaceId == 12)) return false;
        FGHPlayerSlot RestoredClaims;
        RestoredClaims.Restore(MoveTemp(Recovered));
        auto& Rewards = RestoredClaims.Offline->Session.Rewards;
        FGHLootSummary Head;
        Rewards.Refresh(Head);
        Rewards.Collect(Head, Head.Amount);
        if (!TestTrue(TEXT("战利品后按星位领取同一材料"), Head.HomeId == TEXT("H2") && Head.Amount == 7)) return false;
        Head.HomeId = TEXT("H3");
        if (!TestFalse(TEXT("其他星位同量物资不能替代当前领取"), Rewards.CanCollect(Head))) return false;
        Rewards.Refresh(Head);
        Rewards.Collect(Head, Head.Amount);
        if (!TestTrue(TEXT("保留下一颗星的物资"), Head.HomeId == TEXT("H3") && Head.Amount == 7)) return false;
        GH::Home::FDeed Deed;
        Deed.Id = TEXT("H3");
        Deed.Owner = Registry.Names[1];
        Deed.Guest = Registry.Names[0];
        Deed.Access = EGHHomeAccess::Visitor;
        Deed.TemplateId = TEXT("Arid");
        Deed.Revision = 1;
        Deed.Until = GH::Time::Now() + 86400;
        // 使用正式开星流程，避免把伪造的空世界当成有效存档。
        if (!TestFalse(TEXT("空星位缺少初始世界时拒绝扣款"),
            GH::Home::Save.Execute(Host->Seed, 1, Record, GH::Home::FCommit{Deed}))) return false;
        FGHCharacterRecord Retired = Record;
        Retired.Journal.Skills.RecordLearning(3100);
        TestTrue(TEXT("未在售的技能仍可存档"), Retired.Valid());
        Retired.Journal.Skills.RecordLearning(3100);
        TestFalse(TEXT("重复学习记录拒绝写入"), Retired.Valid());
        Retired.Journal.Skills = Record.Journal.Skills;
        Retired.Planet = TEXT("Closed");
        Retired.Assets.Reset();
        Retired.Assets.Add(Retired.Planet, Record.Assets.FindChecked(TEXT("A1")));
        FGHPlayerSlot Reopened;
        auto& Removed = Retired.Assets.FindChecked(Retired.Planet).Farm;
        Removed.ChangedAt = 100;
        Removed.MaterialLimit = Bag.MaterialLimit;
        Removed.Field.bBuilt = true;
        Removed.Field.Input = 1;
        Removed.Field.Output = 4;
        Removed.Field.Due = 130;
        FGHCharacterRecord RecoveredSite;
        if (!TestTrue(TEXT("星位下架先结清生产和退料，重登不再生成流水"),
            Retired.RecoverRetired(Host->Seed, 1, Host->Entry) && Retired.FarmEvents.IsEmpty() &&
            FGHCharacterRecord::Read.Execute(Host->Seed, 1, RecoveredSite) &&
            RecoveredSite.RecoverRetired(Host->Seed, 1, Host->Entry) && RecoveredSite.Drops.Num() == 2 &&
            RecoveredSite.Drops.Last().HomeId == TEXT("Closed") && RecoveredSite.Drops.Last().Amount == 1 &&
            RecoveredSite.Drops.Last().Material == Inventory::MaterialIndex(TEXT("Seed")))) return false;
        Reopened.Restore(MoveTemp(RecoveredSite));
        const auto& Local = Reopened.Offline->Session.Journal.Production;
        TestTrue(TEXT("撤星后在主星领取已预留成品"), Reopened.Current == Host->Entry &&
            Reopened.Holds.IsEmpty() && Local.Places.Num() == 2 && Local.Places[1].bLost &&
            Local.Places[1].Order.Stage == EGHOrder::Ready && Local.Away.IsEmpty());
        const auto Done = MakeShared<bool>(false);
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [this, Host, Done, Deed, Record = MoveTemp(Record)](float) mutable
        {
            *Done = true;
            const FString Target = TEXT("A1");
            {
                TGuardValue<int32> NoPort(Host->BasePort, 0);
                TestFalse(TEXT("公共目录中的星球无法开服时禁止建门"), Host->PrepareGateTarget(1, Target));
            }
            TestFalse(TEXT("家园不能作为公共虫洞目的地"), Host->PrepareGateTarget(1, Deed.Id));
            if (!TestTrue(TEXT("首次建门可启动公共星球"), Host->PrepareGateTarget(1, Target))) return false;
            auto& PublicWorld = *Host->Worlds.FindChecked(Target).Get();
            auto& PublicPlanet = PublicWorld.GetGameState<AGHGalaxyGameState>()->Planet();
            TestTrue(TEXT("空服准备真实站点且不驻留地表"), !PublicPlanet.Scene() &&
                AGHFieldStation::StationAt(PublicWorld, EGHStationSite::Port) &&
                AGHFieldStation::StationAt(PublicWorld, EGHStationSite::Service));
            if (!TestTrue(TEXT("星港区域尚未安装时禁止建门"),
                PublicPlanet.Open() && !Host->PrepareGateTarget(1, Target))) return false;
            PublicPlanet.Fail(INVTEXT("模拟公共站点故障"));
            TestFalse(TEXT("故障星球禁止建门"), Host->PrepareGateTarget(1, Target));
            PublicPlanet.Close();

            auto* World = Host->Open(Deed.Id, Deed.TemplateId);
            TArray<uint8> Initial;
            if (!TestTrue(TEXT("产权、初始世界、运单和异星计时共同入库"),
                World && GH::Home::CaptureWorld(*World, Initial) &&
                GH::Home::Save.Execute(Host->Seed, 1, Record, GH::Home::FCommit{Deed, &Initial, true}))) return false;
            TArray<uint8> Invalid, Original;
            if (!TestTrue(TEXT("家园快照长度有界，空快照不能覆盖已提交的世界"),
                GH::Home::ValidWorldSize(GH::Home::MaxWorldBytes) &&
                !GH::Home::ValidWorldSize(GH::Home::MaxWorldBytes + 1) &&
                !GH::Home::Save.Execute(Host->Seed, 1, Record, GH::Home::FCommit{Deed, &Invalid}) &&
                GH::Home::LoadWorld.IsBound() && GH::Home::LoadWorld.Execute(Host->Seed, Deed, Original) &&
                Original == Initial)) return false;
            auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
            if (!TestTrue(TEXT("正常家园可原地续租"), Planet.Open() && Host->Open(Deed.Id) == World)) return false;
            Planet.Fail(INVTEXT("模拟站点故障"));
            TestFalse(TEXT("活动场景故障阻止付费和乘机"), Host->Open(Deed.Id) != nullptr);
            Planet.Close();
            TestTrue(TEXT("空服关闭故障场景后可重新准备落地"), Host->Open(Deed.Id) == World);
            Swap(Deed.Owner, Deed.Guest);
            TestFalse(TEXT("抢租失败不能写入第二个角色"),
                GH::Home::Save.Execute(Host->Seed, 0, Record, GH::Home::FCommit{Deed, &Initial, true}));
            auto& J = Record.Journal;
            TestTrue(TEXT("未提交的交单仅修改候选"),
                Players::TurnIn(J.Quest, Cargo, J.Wallet, Record.Planet) == EGHResult::Success);
            Record.Bag.Revision = 0;
            TestFalse(TEXT("无效写入不覆盖完整档"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Record));
            return false;
        }));
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Done]{ return *Done; }));
        return true;
    }

    const auto* Deed = Registry.Find(TEXT("H3"));
    if (Step == 1)
    {
        TArray<uint8> LoadedWorld;
        FGHPlanetGeneration Generation;
        if (!TestTrue(TEXT("换槽后从签约存档重建原星球"), Deed && GH::Home::LoadWorld.IsBound() &&
            GH::Home::LoadWorld.Execute(Host->Seed, *Deed, LoadedWorld) &&
            GH::Home::ReadGeneration(LoadedWorld, Host->Seed, Generation) && Generation.PlanetId == Deed->Id &&
            Generation.TemplateId == Deed->TemplateId && GH::Planet::FHomeTerrain::Create(Generation).IsValid())) return false;
        TestFalse(TEXT("错误的银河或截断快照不能用于重建"),
            GH::Home::ReadGeneration(LoadedWorld, Host->Seed ^ 1u, Generation) ||
            GH::Home::ReadGeneration({}, Host->Seed, Generation));
        if (!TestTrue(TEXT("重启换槽后产权与访客权限跟随角色"), Deed && Deed->Owner == Registry.Names[0] &&
            Deed->Guest == Registry.Names[1] && Deed->TemplateId == TEXT("Arid") &&
            Registry.CanEnter(1, Deed->Id) && !Deed->Allows(Deed->Guest, EGHHomeRight::Manage, 1))) return false;
        // 只推进租约到截止秒，下一次专服重启将重新读取早于截止时间的真实时钟。
        Host->Homes.Advance(Deed->Until);
        const auto* Pending = Host->Homes.Find(Deed->Id);
        if (!TestTrue(TEXT("主库封存写入失败，回拨后仍冻结原租约"),
            Pending && Pending->bSealPending && !Pending->bSealed && Pending->Revision == Deed->Revision &&
            !Host->Homes.CanEnter(0, Deed->Id) && !Host->Homes.CanEnter(1, Deed->Id))) return false;
    }
    else if (!TestTrue(TEXT("重启后按到期记录补封，主人和访客均不能重入"),
        Deed && Deed->bSealed && Deed->Revision == 2 && Deed->Owner == Registry.Names[0] &&
        Deed->Guest.IsEmpty() && Deed->Until > GH::Time::Now() &&
        !Registry.CanEnter(0, Deed->Id) && !Registry.CanEnter(1, Deed->Id))) return false;

    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Host, Step, Start]
    {
        if (FPlatformTime::Seconds() - Start > 160.)
        {
            AddError(TEXT("跨进程恢复到铜丘超时"));
            return true;
        }
        const auto* Slot = Host->Players.Find(0);
        auto* PC = Slot ? Slot->Online.Get() : nullptr;
        if (!PC || !PC->GetPawn()) return false;
        auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        const auto& J = Session->State();
        const auto& Order = J.Quest.Get(5011);
        const auto* Forest = Slot->Holds.Find(TEXT("A1"));
        if (!TestTrue(TEXT("换票换槽重登，开星、关联工单、待领物品与货物保持一致"),
            Slot->Current == TEXT("B1") && Order.Origin == TEXT("A1") && Order.Destination == TEXT("B1") &&
            Order.Reward == 24 && Bag->GetSnapshot().Quantity(Inventory::Plank) == 1 &&
            !Bag->GetSnapshot().Quantity(Inventory::Wood) && Bag->ArrowCount() == 7 && J.Loot.Pending == 1 &&
            J.Skills.Knows(Skills::DefaultDash) && J.Wallet.FirstSkillMs == 1000 && J.Wallet.PlayedMs >= 1234 &&
            Forest && Forest->Jobs.Work.FindRef(0).Remaining == 1.25f && J.Production.Away.Num() == 1 &&
            J.PendingGrants().Orders.Num() == 1)) return true;
        auto Quest = J.Quest;
        auto Wallet = J.Wallet;
        const auto Result = Players::TurnIn(Quest, 5011, Wallet, Slot->Current);
        if (Step == 1)
        {
            if (!TestTrue(TEXT("中断前的收益没有生效，可重试"), !J.Wallet.Balance &&
                Result == EGHResult::Success && Wallet.Balance == 24)) return true;
            Session->CommitQuest(MoveTemp(Quest), Wallet);
            TestTrue(TEXT("提交后模拟未应答退出"), PC->SaveCharacter());
        }
        else TestTrue(TEXT("已领记录只恢复一次"), J.Quest.Completed(5011) && J.Wallet.Balance == 24 &&
            J.Wallet.FirstIncomeMs >= 1234 && Result != EGHResult::Success && Wallet.Balance == 24);
        return true;
    }));
    return true;
}
#endif
