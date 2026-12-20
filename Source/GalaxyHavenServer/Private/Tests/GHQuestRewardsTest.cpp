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
    return true;
}
#endif
