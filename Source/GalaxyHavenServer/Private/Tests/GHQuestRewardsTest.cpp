#include "Rewards/GHQuestRewards.h"
#include "Inventory/GHMaterials.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Quest/GHQuestCatalog.h"
#include "Misc/AutomationTest.h"
#include "Rewards/GHRewardDraw.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestRewardsTest, "GalaxyHaven.Server.QuestRewards",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHQuestRewardsTest::RunTest(const FString&)
{
    using GH::Players::TurnIn;
    using R = EGHResult;
    using Site = EGHMonsterSite;
    using Kind = EGHQuestKind;
    constexpr FDefeatEligibility Both{true, true}, DropOnly{true, false}, Assist{false, true};
    FGHQuestCatalog Catalog;
    const FString Error = GH::Quests::LoadCatalog(Catalog, nullptr);
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    auto* Session = NewObject<UGHPlayerSession>();
    const auto& State = Session->State();
    const auto Grant = [&](int32 Monster, int32 Encounter)
    {
        return FGHQuestRewards::GrantDefeat(*Session, Catalog, {Site::Camp, Monster, Encounter, Encounter}, 13, Both, 2026);
    };
    TestTrue(TEXT("未知怪物和代次不符的营地结算不占用遭遇编号"), !Grant(0, 1) &&
        !FGHQuestRewards::GrantDefeat(*Session, Catalog, {Site::Camp, 6001, 2, 1}, 13, Both, 2026) &&
        !State.Loot.Pending && State.Revision == 1);
    const auto* CampQuest = Catalog.Find(5001);
    TestTrue(TEXT("训练兽同时推进委托并保存掉落表和实际材料"),
        GH::Quests::CheckAcceptQuest(State.Quest, 5001) == R::Success && GH::Quests::AcceptQuest(Session->Journal.Quest, CampQuest) == R::Success &&
        Grant(6001, 1) && State.Loot.Pending == 1 && State.Quest.Stage == EGHQuest::Ready &&
        State.QuestChanged == 2 && State.LootChanged == 2 &&
        State.Loot.Material == GH::Inventory::Metal && State.Loot.TableId == 7001 && State.Loot.Version > 0);
    {
        auto Quest = State.Quest;
        TestTrue(TEXT("待交单时重接原单保留进度"),
            GH::Quests::CheckAcceptQuest(Quest, 5001) == R::Already && GH::Quests::AcceptQuest(Quest, CampQuest) == R::Already &&
            Quest.Id == 5001 && Quest.Progress == State.Quest.Progress &&
            Quest.Stage == EGHQuest::Ready && Quest.Claimed.IsEmpty());
        Quest.Stage = static_cast<EGHQuest>(255);
        TestTrue(TEXT("非法阶段拒绝接单且不重置任务"),
            GH::Quests::CheckAcceptQuest(Quest, 5001) == R::Invalid && GH::Quests::AcceptQuest(Quest, CampQuest) == R::Invalid &&
            Quest.Stage == static_cast<EGHQuest>(255) && Quest.Progress == State.Quest.Progress);
    }
    const int32 Original = State.Loot.Amount, Version = State.Loot.Version;
    TestTrue(TEXT("重复击败不重抽也不改版本"), !Grant(6001, 1) && State.Revision == 2 &&
        State.Loot.Pending == 1 && State.Loot.Amount == Original);
    if (FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest")))
    {
        TestTrue(TEXT("新遭遇不会覆盖旧奖励，迟到的击败不能再次入队"), Grant(6091, 2) &&
            !Grant(6001, 1) && !Grant(6091, 2) && State.Loot.Pending == 2 && State.Revision == 3 &&
            State.Loot.Material == GH::Inventory::Metal && State.Loot.Version == Version && State.Loot.Amount == Original);
        FGHQuestProgress Player;
        FGHWallet Wallet;
        TestTrue(TEXT("委托不能相互覆盖"), GH::Quests::AcceptQuest(Player, Catalog.Find(5091)) == R::Success &&
            GH::Quests::CheckAcceptQuest(Player, 5001) == R::Busy && GH::Quests::AcceptQuest(Player, CampQuest) == R::Busy &&
            !GH::Quests::CreditDefeat(Player, Kind::Defeat, 6001) && GH::Quests::CreditDefeat(Player, Kind::Defeat, 6091) &&
            GH::Quests::AcceptQuest(Player, CampQuest) == R::Busy && Player.Id == 5091);
        Wallet.Balance = MAX_int64;
        TestTrue(TEXT("余额溢出不消耗交单资格"), TurnIn(Player, Wallet) == R::WalletLimit && Wallet.Balance == MAX_int64 &&
            Player.Stage == EGHQuest::Ready && Player.Claimed.IsEmpty());
        Wallet.Balance = 0;
        TestTrue(TEXT("交单后可接另一单，两份奖励均只发一次"), TurnIn(Player, Wallet) == R::Success &&
            GH::Quests::CheckAcceptQuest(Player, 5001) == R::Success && GH::Quests::AcceptQuest(Player, CampQuest) == R::Success &&
            GH::Quests::CheckAcceptQuest(Player, 5091) == R::Already && GH::Quests::CreditDefeat(Player, Kind::Defeat, 6001) &&
            TurnIn(Player, Wallet) == R::Success && GH::Quests::AcceptQuest(Player, Catalog.Find(5091)) == R::Already &&
            Player.Claimed.Num() == 2 && Wallet.Balance == 237);
    }
    auto* Hunter = NewObject<UGHPlayerSession>();
    const auto& Wild = Hunter->State();
    const auto Hunt = [&](int32 Id, int32 Serial)
    {
        return FGHQuestRewards::GrantDefeat(*Hunter, Catalog, {Site::Field, Id, 1, Serial}, 13, DropOnly, 2026);
    };
    const FDefeatEvent Wolf{Site::Field, 6101, 1, 1};
    TestTrue(TEXT("拒绝来源不明、角色无效、遭遇无效和场地不匹配的奖励"),
        !Grant(6101, 3) && !Hunt(6001, 1) && !Hunt(0, 1) && !Hunt(6101, 0) &&
        !FGHQuestRewards::GrantDefeat(*Hunter, Catalog, {Site::Field, 6101, 0, 1}, 13, Both, 2026) &&
        !FGHQuestRewards::GrantDefeat(*Hunter, Catalog, Wolf, INDEX_NONE, Both, 2026) &&
        !Hunter->Rewards.CanGrant(static_cast<Site>(255), 1, true, Wild.Loot) &&
        !FGHQuestRewards::GrantDefeat(*Hunter, Catalog, Wolf, 13, Assist, 2026) &&
        !Wild.Loot.Pending && Wild.Revision == 1);
    TestTrue(TEXT("击杀记录野外掉落快照，重复结算不发奖也不推进委托"),
        Hunt(6101, 1) && !Hunt(6101, 1) && Wild.Loot.Pending == 1 && Wild.Loot.TableId == 7101 &&
        Wild.Loot.Version > 0 && Wild.Loot.Amount == 1 && !Wild.Quest.Progress && Wild.QuestChanged == 1 && Wild.LootChanged == 2 &&
        (Wild.Loot.Material == GH::Inventory::Wood || Wild.Loot.Material == GH::Inventory::Stone));
    const auto Material = Wild.Loot.Material;
    {
        auto Variant = Catalog;
        for (auto& Monster : Variant.Monsters)
            if (Monster.Id == 6101) Monster.Brain = EGHMonsterBrain::CautiousHunter;
        auto* Other = NewObject<UGHPlayerSession>();
        const auto& Loot = Other->State().Loot;
        TestTrue(TEXT("同种狼仅改变策略时保留野外掉落与委托规则"),
            FGHQuestRewards::GrantDefeat(*Other, Variant, Wolf, 13, Both, 2026) &&
            Loot.TableId == Wild.Loot.TableId && Loot.Version == Wild.Loot.Version && Loot.Material == Material &&
            Loot.Amount == Wild.Loot.Amount && !Other->State().Quest.Progress);
    }
    TestTrue(TEXT("野兽和训练兽遭遇编号独立，后续掉落不替换队首"),
        FGHQuestRewards::GrantDefeat(*Hunter, Catalog, {Site::Camp, 6001, 1, 1}, 13, Both, 2026) &&
        Hunt(6102, 2) && Wild.Loot.Pending == 3 && Wild.Loot.TableId == 7101);
    const auto& Queue = Hunter->Rewards.Drops;
    TestTrue(TEXT("按击杀顺序保存野外、训练与另一种野兽的独立抽样结果"),
        Queue.Num() == 3 && Queue[0].TableId == 7101 && Queue[0].Material == Material &&
        Queue[1].TableId == 7001 && Queue[1].Material == GH::Inventory::Metal &&
        Queue[0].DrawId == GH::Rewards::MakeDrawId(-1, 13) && Queue[1].DrawId == GH::Rewards::MakeDrawId(1, 13) &&
        Queue[2].DrawId == GH::Rewards::MakeDrawId(-2, 13) && Queue[2].TableId == 7102 && Queue[2].Amount == 2 &&
        (Queue[2].Material == GH::Inventory::IronOre || Queue[2].Material == GH::Inventory::CopperOre));
    const int32 Before = Wild.Revision;
    Hunter->Journal.Loot.Pending = MAX_int32;
    TestTrue(TEXT("待领计数溢出时保留全部奖励和日志版本"),
        !Hunt(6102, 3) && Queue.Num() == 3 && Wild.Loot.Material == Material && Wild.Revision == Before);
    Hunter->Rewards.Refresh(Hunter->Journal.Loot);
    TestTrue(TEXT("失败不占用新遭遇，旧遭遇依然不能重发"),
        !Hunt(6101, 1) && !Hunt(6102, 2) && Hunt(6102, 3) && Wild.Loot.Pending == 4);

    if (FParse::Param(FCommandLine::Get(), TEXT("GHFieldHunt")))
    {
        const auto* Offer = Catalog.Find(5191);
        auto* First = NewObject<UGHPlayerSession>();
        auto* Second = NewObject<UGHPlayerSession>();
        auto& A = First->Journal;
        auto& B = Second->Journal;
        if (!TestTrue(TEXT("两人独立接取同一野外委托"),
            GH::Quests::AcceptQuest(A.Quest, Offer) == R::Success && GH::Quests::AcceptQuest(B.Quest, Offer) == R::Success &&
            A.Quest.Kind == Kind::FieldHunt && A.Quest.MonsterId == 6101 && A.Quest.Target == 2)) return false;

        TestTrue(TEXT("无资格、目标不符或委托种类不符时不提交进度"),
            !FGHQuestRewards::GrantDefeat(*First, Catalog, Wolf, 13, {}, 2026) &&
            !FGHQuestRewards::GrantDefeat(*First, Catalog, {Site::Field, 6102, 1, 1}, 13, Assist, 2026) &&
            !GH::Quests::CreditDefeat(A.Quest, Kind::Defeat, 6101) && !A.Quest.Progress && A.Revision == 1);
        auto Invalid = Catalog;
        for (auto& Table : Invalid.Tables)
            if (Table.Id == 7101) Table.Weights.Reset();
        TestTrue(TEXT("击杀者抽取失败不提交进度、掉落或序号"),
            !FGHQuestRewards::GrantDefeat(*First, Invalid, Wolf, 13, Both, 2026) &&
            !A.Quest.Progress && A.Revision == 1 && A.QuestChanged == 1 && A.LootChanged == 1 &&
            !A.Loot.Pending && First->Rewards.Drops.IsEmpty() && First->Rewards.LastFieldDefeat == 0);
        TestTrue(TEXT("同一击败每人只写一次日志，助攻不依赖抽取结果"),
            FGHQuestRewards::GrantDefeat(*First, Catalog, Wolf, 13, Both, 2026) &&
            FGHQuestRewards::GrantDefeat(*Second, Invalid, Wolf, 14, Assist, 2026) &&
            A.Quest.Progress == 1 && A.Revision == 2 && A.QuestChanged == 2 && A.LootChanged == 2 &&
            B.Quest.Progress == 1 && B.Revision == 2 && B.QuestChanged == 2 && B.LootChanged == 1 &&
            A.Loot.Pending == 1 && !B.Loot.Pending && Second->Rewards.Drops.IsEmpty());
        TestTrue(TEXT("重复通知不能给助攻补发掉落或再次推进"),
            !FGHQuestRewards::GrantDefeat(*Second, Catalog, Wolf, 14, Both, 2026) &&
            B.Revision == 2 && B.Quest.Progress == 1 && !B.Loot.Pending);

        const FDefeatEvent OtherWolf{Site::Field, 6101, 1, 2};
        TestTrue(TEXT("同代另一只狼另计一次，互换击杀者后各保留自己的掉落"),
            FGHQuestRewards::GrantDefeat(*First, Catalog, OtherWolf, 13, Assist, 2026) &&
            FGHQuestRewards::GrantDefeat(*Second, Catalog, OtherWolf, 14, Both, 2026) &&
            A.Quest.Stage == EGHQuest::Ready && A.Quest.Progress == 2 && A.Revision == 3 && A.QuestChanged == 3 &&
            B.Quest.Stage == EGHQuest::Ready && B.Quest.Progress == 2 && B.Revision == 3 && B.QuestChanged == 3 &&
            A.LootChanged == 2 && B.LootChanged == 3 && A.Loot.Pending == 1 && B.Loot.Pending == 1 &&
            First->Rewards.CanCollect(A.Loot) && Second->Rewards.CanCollect(B.Loot) &&
            First->Rewards.Drops[0].DrawId == GH::Rewards::MakeDrawId(-1, 13) &&
            Second->Rewards.Drops[0].DrawId == GH::Rewards::MakeDrawId(-2, 14));
        const FDefeatEvent Next{Site::Field, 6101, 2, 3};
        TestTrue(TEXT("过期击败不能重发，待交单时仅有击杀者可获新掉落"),
            !FGHQuestRewards::GrantDefeat(*First, Catalog, Wolf, 13, Both, 2026) &&
            !FGHQuestRewards::GrantDefeat(*First, Catalog, Next, 13, Assist, 2026) && A.Revision == 3 &&
            FGHQuestRewards::GrantDefeat(*First, Catalog, Next, 13, Both, 2026) &&
            A.Revision == 4 && A.QuestChanged == 3 && A.LootChanged == 4 && A.Loot.Pending == 2);
        B.Revision = MAX_int32;
        TestTrue(TEXT("日志版本耗尽时拒绝整笔结算"),
            !FGHQuestRewards::GrantDefeat(*Second, Catalog, Next, 14, DropOnly, 2026) &&
            B.Revision == MAX_int32 && B.Loot.Pending == 1 && B.LootChanged == 3 && Second->Rewards.LastFieldDefeat == 2);
    }
    return true;
}
#endif
