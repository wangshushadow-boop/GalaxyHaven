#include "Players/GHCharacterRecord.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Combat/GHRangedWeapons.h"
#include "Data/GHBusinessDefaults.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Misc/CommandLine.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCharacterStoreTest, "GalaxyHaven.Server.CharacterStore",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCharacterStoreTest::RunTest(const FString&)
{
    using namespace GH;
    int32 Step = INDEX_NONE;
    FString Run;
    if (!FParse::Value(FCommandLine::Get(), TEXT("GHSaveTest="), Run) ||
        !FParse::Value(FCommandLine::Get(), TEXT("GHSaveStep="), Step) ||
        !FGHCharacterRecord::Read.IsBound() || !FGHCharacterRecord::Write.IsBound()) return false;
    FGHGalaxyHost* Host = nullptr;
    for (const auto& C : GEngine->GetWorldContexts())
        if (C.World() && C.World()->GetNetMode() == NM_DedicatedServer && (Host = FGHGalaxyHost::For(*C.World()))) break;
    if (!Host) return false;

    constexpr int32 Cargo = 5011;
    FGHCharacterRecord Visitor;
    if (!TestTrue(TEXT("交换登录槽位后新角色仍为空档"), FGHCharacterRecord::Read.Execute(
        Host->Seed, Step ? 1 : 0, Visitor) && Visitor.Planet.IsEmpty())) return false;
    if (!Step)
    {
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
        auto& Work = Record.Orders.Add(TEXT("A1"));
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
        if (!TestTrue(TEXT("入库运单和异星计时"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Record))) return false;
        FGHCharacterRecord Retired = Record;
        Retired.Journal.Skills.RecordLearning(3100);
        TestTrue(TEXT("未在售的技能仍可存档"), Retired.Valid());
        Retired.Journal.Skills.RecordLearning(3100);
        TestFalse(TEXT("重复学习记录拒绝写入"), Retired.Valid());
        Retired.Journal.Skills = Record.Journal.Skills;
        Retired.Planet = TEXT("Closed");
        Retired.Orders.Reset();
        Retired.Orders.Add(Retired.Planet, Work);
        FGHPlayerSlot Reopened;
        Reopened.Restore(MoveTemp(Retired), Host->Entry);
        const auto& Local = Reopened.Offline->Session.Journal.Production;
        TestTrue(TEXT("撤星后在主星领取已预留成品"), Reopened.Current == Host->Entry &&
            Reopened.Holds.IsEmpty() && Local.Places.Num() == 2 && Local.Places[1].bLost &&
            Local.Places[1].Order.Stage == EGHOrder::Ready && Local.Away.IsEmpty());
        auto& J = Record.Journal;
        if (!TestTrue(TEXT("未提交的交单仅修改候选"),
            Players::TurnIn(J.Quest, Cargo, J.Wallet, Record.Planet) == EGHResult::Success)) return false;
        Record.Bag.Revision = 0;
        return TestFalse(TEXT("无效写入不覆盖完整档"), FGHCharacterRecord::Write.Execute(Host->Seed, 1, Record));
    }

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
            Forest && Forest->Work.FindRef(0).Remaining == 1.25f && J.Production.Away.Num() == 1 &&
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
