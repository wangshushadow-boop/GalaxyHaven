#include "Coop/GHGuild.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GHTransit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGuildTest, "GalaxyHaven.Server.Guild",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGuildTest::RunTest(const FString&)
{
    using namespace GH::Coop;
    using A = EGuild;
    constexpr auto Wood = GH::Inventory::Wood;
    const FString Eve = TEXT("eve"), Max = TEXT("max");
    FGHGuild State;
    FContext C;
    C.Now = 100;
    C.bHub = true;
    C.Planet = GetDefault<UGHPlanetCatalog>()->DefaultId;
    FEffect Effect;
    const auto Run = [&](const FString& Name, A Action, int32 Quantity = 0, int32 Item = GH::Inventory::Wood)
    {
        C.Me = Name;
        C.Peer = Name == Max ? Eve : Max;
        C.Action = uint8(Action);
        C.Material = Item;
        C.Quantity = Quantity;
        Effect = {};
        const bool Success = ApplyGuild(State, C, Effect).IsEmpty();
        TestTrue(TEXT("操作后公会角色唯一且库存含在途额度合法"), State.Valid());
        return Success;
    };
    if (!TestTrue(TEXT("邀请须双方同意，旧邀请不可重放"), Run(Eve, A::Create) && !Run(Max, A::Join) &&
        Run(Eve, A::Invite) && Run(Eve, A::CancelInvite) && !Run(Max, A::Join) &&
        Run(Eve, A::Invite) && Run(Max, A::Join) && !Run(Max, A::Join) && !Run(Max, A::Create))) return false;

    if (!TestTrue(TEXT("成员可存不可取，只有会长能授权和撤权"),
        !Run(Max, A::Promote) && Run(Max, A::Deposit, 4) && Effect.Materials[Wood] == -4 &&
        !Run(Max, A::Withdraw, 1) && Run(Eve, A::Promote) && Run(Max, A::Withdraw, 1) &&
        Effect.Materials[Wood] == 1 && Run(Eve, A::Demote) && !Run(Max, A::Withdraw, 1))) return false;
    TestTrue(TEXT("非法数量、非法材料、超额提取和成员解散均拒绝"),
        !Run(Eve, A::Withdraw, 4) && !Run(Max, A::Deposit, -1) && !Run(Eve, A::Deposit, MAX_int32) &&
        !Run(Max, A::Deposit, 1, INDEX_NONE) && !Run(Max, A::Disband));
    if (!TestTrue(TEXT("不同角色共同建设，重复提交不消耗材料"),
        Run(Eve, A::Build) && Effect.Materials[GH::Inventory::Plank] == -GuildPlanks &&
        !Run(Eve, A::Build) && Run(Max, A::Build) && !Run(Max, A::Build))) return false;

    C.bHub = false;
    C.bResource = true;
    C.Planet = TEXT("A1");
    const auto Price = GH::Transit::Quote(EGHRoute::Freight, C.Planet, GetDefault<UGHPlanetCatalog>()->DefaultId, 8);
    if (!TestTrue(TEXT("资源星按现有运价托运，不可远程取货"),
        Price.Valid() && !Run(Eve, A::Withdraw, 1) && !Run(Max, A::Deposit, 1) &&
        Run(Max, A::Ship, 8) && Effect.Materials[Wood] == -8 && Effect.Coins == -Price.Coins &&
        !Run(Eve, A::Ship, 1) && !Run(Eve, A::Arrive))) return false;
    C.bHub = true;
    C.bResource = false;
    C.Planet = GetDefault<UGHPlanetCatalog>()->DefaultId;
    if (!TestTrue(TEXT("退会不撤单，预占仓位不可透支"), !Run(Max, A::Ship, 1) && Run(Max, A::Leave) &&
        !Run(Max, A::Deposit, 1) && !Run(Eve, A::Disband) && !Run(Eve, A::Deposit, GuildLimit - 10) &&
        Run(Eve, A::Deposit, GuildLimit - 11))) return false;
    auto Reloaded = State;
    C.Now += Price.Seconds;
    TestTrue(TEXT("重连、到期、回拨、重复刷新仅入账一次"),
        !AdvanceGuild(Reloaded, C.Now - 1) && AdvanceGuild(Reloaded, C.Now) &&
        Reloaded.Pending.Num() == 1 && Reloaded.Pending[0].Entry.Action == uint8(A::Arrive) &&
        Reloaded.Pending[0].Entry.Actor == Max && Reloaded.Pending[0].Entry.Balance == GuildLimit &&
        !AdvanceGuild(Reloaded, C.Now - 5) && !AdvanceGuild(Reloaded, C.Now + 1) &&
        Reloaded.Pending.IsEmpty() && Reloaded.Find(Eve)->Stock[Wood] == GuildLimit && Reloaded.Valid());
    State = MoveTemp(Reloaded);
    if (!TestTrue(TEXT("两会共同签约才生效"), Run(Max, A::Create) && !Run(Max, A::Accept) &&
        Run(Eve, A::Propose) && !Run(Max, A::Propose) && !State.Ally(*State.Find(Max)) && Run(Max, A::Accept) &&
        State.Ally(*State.Find(Max)) == State.Find(Eve) && !Run(Max, A::Withdraw, 1))) return false;
    auto View = GuildView(State, Max, Eve);
    const auto* Shared = View.Ally(*View.Find(Max));
    TestTrue(TEXT("只共享货站，不向盟友下发仓库和账本"), Shared && Shared->bDepot &&
        Shared->Stock.IsEmpty() && !Shared->Id && !Shared->EntryCount && !Shared->Shipment.At);
    C.bHub = false;
    C.bResource = true;
    C.Planet = TEXT("A1");
    if (!TestTrue(TEXT("可经盟友货站托运到本会"), Run(Max, A::Ship, 8) &&
        State.Find(Max)->Shipment.At == C.Now + Price.Seconds && !State.Find(Eve)->Shipment.At)) return false;
    View = GuildView(State, Eve, Max);
    TestTrue(TEXT("盟友看不到货单和待写流水"), View.Find(Max) &&
        !View.Find(Max)->Shipment.At && View.Pending.IsEmpty() && View.Ledger.IsEmpty() &&
        State.Find(Max)->Shipment.At && State.Pending.Num() == 1);
    TestTrue(TEXT("无关角色不会收到其他公会的信息"), GuildView(State, TEXT("guest"), {}).Charters.IsEmpty());
    auto Single = State;
    const int64 Arrival = C.Now + Price.Seconds;
    TestTrue(TEXT("跳过未到期批次，第二个公会到站也能触发结算"),
        !State.HasArrivals(Arrival - 1) && State.HasArrivals(Arrival));
    TestTrue(TEXT("同批到站按不同公会分开记账"), Run(Eve, A::Ship, 2, GH::Inventory::Plank) &&
        AdvanceGuild(State, Arrival) && !State.HasArrivals(Arrival) && State.Pending.Num() == 2 &&
        State.Pending[0].GuildId != State.Pending[1].GuildId && State.Valid());
    State = MoveTemp(Single);
    C.bHub = true;
    C.bResource = false;
    C.Planet = GetDefault<UGHPlanetCatalog>()->DefaultId;
    C.Now += Price.Seconds;
    if (!TestTrue(TEXT("解盟后货物仍归发货公会，双方可再次结盟"), Run(Eve, A::Break) &&
        !Run(Max, A::Disband) && AdvanceGuild(State, C.Now) && State.Find(Max)->Stock[Wood] == 8 &&
        Run(Max, A::Withdraw, 8) && Run(Max, A::Propose) && Run(Eve, A::Accept))) return false;
    TestTrue(TEXT("盟友可以协作建设，解盟保留双方资产"), Run(Max, A::Build) && Run(Eve, A::Assist) &&
        State.Pending.Num() == 1 && State.Pending[0].GuildId == State.Find(Max)->Id &&
        Run(Max, A::Break) && !Run(Eve, A::Assist) && State.Find(Max)->bDepot &&
        State.Find(Eve)->Stock[Wood] == GuildLimit && !State.Ally(*State.Find(Eve)));
    if (!TestTrue(TEXT("解散空会后允许重新入会"), Run(Max, A::Disband) && Run(Eve, A::Invite) && Run(Max, A::Join))) return false;
    C.Me = Eve;
    C.Peer = TEXT("new");
    C.Action = uint8(A::Transfer);
    TestTrue(TEXT("更换名单不转移旧成员的权限"), !ApplyGuild(State, C, Effect).IsEmpty());
    View = State;
    View.Charters[0].Stock[Wood] = GuildLimit + 1;
    const int64 Id = State.Find(Eve)->Id;
    TestTrue(TEXT("拒绝超限存档，超过一页后仍连续记账"), !View.Valid() && Run(Eve, A::Withdraw, 1) &&
        Run(Eve, A::Deposit, 1) && State.Find(Eve)->EntryCount > LedgerPageSize && State.Pending.Num() == 1 &&
        State.Pending[0].Seq == State.Find(Eve)->EntryCount && State.Ledger.IsEmpty());
    TestTrue(TEXT("移交保留公会编号，同名会长解散重建后另立新账"),
        Run(Eve, A::Transfer) && State.Find(Max)->Id == Id && !Run(Eve, A::Withdraw, 1) && Run(Max, A::Remove) &&
        !Run(Max, A::Disband) && Run(Max, A::Withdraw, GuildLimit) && Run(Max, A::Disband) && State.Charters.IsEmpty() &&
        Run(Max, A::Create) && State.Find(Max)->Id > Id && !State.Find(Max)->EntryCount);
    return true;
}
#endif
