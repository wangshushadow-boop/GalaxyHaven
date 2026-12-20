#include "Journey/GHJourneyService.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Journey/GHJourneyPlans.h"
#include "Journey/GHQuestCatalog.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestRewardsTest, "GalaxyHaven.Server.QuestRewards",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHQuestRewardsTest::RunTest(const FString&)
{
    using namespace GH::Journey;
    using R = EGHResult;
    FGHQuestCatalog Catalog;
    const FString Error = GH::Quests::LoadCatalog(Catalog, nullptr);
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    auto* Session = NewObject<UGHJourney>();
    const auto& State = Session->State();
    const auto Grant = [&](int32 Monster, int32 Encounter)
    {
        return FGHJourneyService::GrantDefeat(*Session, Catalog, Monster, Encounter, 13, 2026);
    };
    TestTrue(TEXT("未知怪物不占用遭遇编号"), !Grant(0, 1) && !State.PendingLoot && State.Revision == 1);
    TestTrue(TEXT("首次结算保存掉落表和实际材料"), Grant(6001, 1) && State.PendingLoot == 1 &&
        State.LootMaterial == GH::Inventory::Metal && State.LootTableId == 7001 && State.LootVersion > 0);
    const int32 Original = State.LootAmount, Version = State.LootVersion;
    TestTrue(TEXT("重复击败不重抽也不改版本"), !Grant(6001, 1) && State.Revision == 2 &&
        State.PendingLoot == 1 && State.LootAmount == Original);
    if (FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest")))
    {
        TestTrue(TEXT("新遭遇不会覆盖旧奖励，迟到的击败不能再次入队"), Grant(6091, 2) &&
            !Grant(6001, 1) && !Grant(6091, 2) && State.PendingLoot == 2 && State.Revision == 3 &&
            State.LootMaterial == GH::Inventory::Metal && State.LootVersion == Version && State.LootAmount == Original);
        FGHJournal Player;
        TestTrue(TEXT("委托不能相互覆盖"), AcceptQuest(Player, Catalog.Find(5091)) == R::Success &&
            AcceptQuest(Player, Catalog.Find(5001)) == R::Busy && !CreditDefeat(Player, 6001) &&
            CreditDefeat(Player, 6091) && AcceptQuest(Player, Catalog.Find(5001)) == R::Busy);
        Player.Balance = MAX_int64;
        TestTrue(TEXT("余额溢出不消耗交单资格"), TurnIn(Player) == R::Funds && Player.Balance == MAX_int64 &&
            Player.Quest == EGHQuest::Ready && Player.ClaimedQuests.IsEmpty());
        Player.Balance = 0;
        TestTrue(TEXT("交单后可接另一单，两份奖励均只发一次"), TurnIn(Player) == R::Success &&
            AcceptQuest(Player, Catalog.Find(5001)) == R::Success && CreditDefeat(Player, 6001) &&
            TurnIn(Player) == R::Success && AcceptQuest(Player, Catalog.Find(5091)) == R::Already &&
            Player.ClaimedQuests.Num() == 2 && Player.Balance == 237);
    }
    auto* Hunter = NewObject<UGHJourney>();
    const auto& Loot = Hunter->State();
    const auto Hunt = [&](int32 Id, int32 Serial)
    {
        return FGHJourneyService::GrantDefeat(*Hunter, Catalog, Id, Serial, 13, 2026, true);
    };
    TestTrue(TEXT("拒绝来源不明、角色无效、遭遇无效和行为不匹配的奖励"),
        !Grant(6101, 3) && !Hunt(6001, 1) && !Hunt(0, 1) && !Hunt(6101, 0) &&
        !FGHJourneyService::GrantDefeat(*Hunter, Catalog, 6101, 1, INDEX_NONE, 2026, true) &&
        !Loot.PendingLoot && Loot.Revision == 1);
    TestTrue(TEXT("击杀记录野外掉落快照，重复结算不发奖也不推进委托"),
        Hunt(6101, 1) && !Hunt(6101, 1) && Loot.PendingLoot == 1 && Loot.LootTableId == 7101 &&
        Loot.LootVersion > 0 && Loot.LootAmount == 1 && !Loot.QuestProgress &&
        (Loot.LootMaterial == GH::Inventory::Wood || Loot.LootMaterial == GH::Inventory::Stone));
    const auto Material = Loot.LootMaterial;
    TestTrue(TEXT("野兽和训练兽遭遇编号独立，后续掉落不替换队首"),
        FGHJourneyService::GrantDefeat(*Hunter, Catalog, 6001, 1, 13, 2026) &&
        Hunt(6102, 2) && Loot.PendingLoot == 3 && Loot.LootTableId == 7101);
    const auto& Queue = Hunter->Drops;
    TestTrue(TEXT("按击杀顺序保存野外、训练与另一种野兽的独立抽样结果"),
        Queue.Num() == 3 && Queue[0].TableId == 7101 && Queue[0].Material == Material &&
        Queue[1].TableId == 7001 && Queue[1].Material == GH::Inventory::Metal &&
        Queue[0].DrawId != Queue[1].DrawId && Queue[2].TableId == 7102 && Queue[2].Amount == 2 &&
        (Queue[2].Material == GH::Inventory::IronOre || Queue[2].Material == GH::Inventory::CopperOre));
    const int32 Before = Loot.Revision;
    Hunter->Journal.PendingLoot = MAX_int32;
    TestTrue(TEXT("待领计数溢出时保留全部奖励和日志版本"),
        !Hunt(6102, 3) && Queue.Num() == 3 && Loot.LootMaterial == Material && Loot.Revision == Before);
    Hunter->RefreshLoot(Hunter->Journal);
    TestTrue(TEXT("失败不占用新遭遇，旧遭遇依然不能重发"),
        !Hunt(6101, 1) && !Hunt(6102, 2) && Hunt(6102, 3) && Loot.PendingLoot == 4);
    return true;
}
#endif
