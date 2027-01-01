#include "Galaxy/GHShipComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Coop/GHCoopComponent.h"
#include "Economy/GHCommerce.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHPlayerSession.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlayerSave.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHShipPilotTest, "GalaxyHaven.Server.ShipPilot",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHShipPilotTest::RunTest(const FString&)
{
    if (!GH::PlayerTests::HasIsolatedSave()) return false;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Launched = -1.;
        int32 FirstLaunch = 0;
        FGHActorIntent Previous;
        FGHActorAuthority Interrupted;
        bool bServiceChecked = false;
        bool bManualLanding = false;
        bool bRenewed = false;
        bool bAutoLanding = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 140.)
        {
            AddError(TEXT("飞船驾驶测试超时"));
            return true;
        }
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            auto* World = Context.World();
            if (!World || World->GetNetMode() != NM_DedicatedServer) continue;
            auto* PC = Cast<AGHInventoryPlayerController>(World->GetFirstPlayerController());
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Pawn) continue;
            auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
            auto* Ship = PC->FindComponentByClass<UGHShipComponent>();
            auto* Host = FGHGalaxyHost::For(*World);
            auto* PortControl = PC->FindComponentByClass<UGHPlanetTravel>();
            auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
            if (!TestTrue(TEXT("驾驶控制器和玩家会话已注册"), Host && PortControl && Bag &&
                Ship && Session && Session->IsBound())) return true;
            const auto& Log = Session->State();
            auto& Move = *Pawn->GetCharacterMovement();
            const FGHActorIntent Intent(*Pawn);
            if (Pawn->IsShipLanding())
            {
                if (!TestTrue(TEXT("着陆时保留驾驶、禁用动作并限速"), Pawn->IsPiloting() &&
                    !Pawn->Actions().Allows(EGHMotion::Interact) && !Pawn->Actions().Allows(EGHMotion::Jump) &&
                    !Move.IsFlying() && Move.Velocity.Dot(Move.GetGravityDirection()) <= 401.)) return true;
                if (Run->Launched >= 0.)
                {
                    Run->bAutoLanding = true;
                    if (!TestTrue(TEXT("付费航段耗尽后转入受控降落"), Run->bRenewed &&
                        World->GetTimeSeconds() - Run->Launched >= 19.9 && !Log.Ship.Fuel)) return true;
                }
                return false;
            }
            if (Run->Launched >= 0.)
            {
                const double Elapsed = World->GetTimeSeconds() - Run->Launched;
                if (Pawn->IsPiloting())
                {
                    Run->bRenewed = Log.Ship.Fuel == 0;
                    if (Run->bRenewed ? Elapsed < 9.9 || Elapsed > 21. : Elapsed > 11.)
                    {
                        AddError(TEXT("专服未按十秒一份燃油结算"));
                        return true;
                    }
                    return false;
                }
                TestTrue(TEXT("燃油耗尽后仅在真实着地时退出驾驶"), Run->bAutoLanding && !Log.Ship.Fuel &&
                    Move.IsMovingOnGround() && Pawn->HasGroundSupport(6.f) && Pawn->Actions().Allows(EGHMotion::Interact));
                FGHCharacterRecord Saved;
                TestTrue(TEXT("持久化船权、空油箱和已卸货背包"),
                    FGHCharacterRecord::Read.Execute(Host->Seed, PC->AuthenticatedSlot(), Saved) &&
                    Saved.Journal.Ship.bOwned && !Saved.Journal.Ship.Fuel && !Saved.Journal.Ship.Quantity &&
                    !Saved.Journal.Wallet.Balance && Saved.Bag.Quantity(GH::Inventory::Wood) ==
                    Bag->GetSnapshot().Quantity(GH::Inventory::Wood));
                return true;
            }
            if (Run->FirstLaunch && !Run->bManualLanding)
            {
                if (Pawn->HasGroundSupport(6.f)) return false;
                // 一期续航已推进日志，仍可按本次起飞的版本降落。
                Ship->ContinueFlight(Ship->Flight, Run->FirstLaunch);
                Ship->ServerPilot(Intent, false, Run->FirstLaunch);
                Ship->ServerPilot(Intent, false, Run->FirstLaunch);
                Ship->ServerPilot(Intent, true, Log.Revision);
                if (!TestTrue(TEXT("重复起降请求不打断着陆且不再扣油"), Pawn->IsShipLanding() &&
                    Move.IsFalling() && Log.Ship.Fuel == 3)) return true;
                Run->bManualLanding = true;
                return false;
            }
            if (Run->bManualLanding && !TestTrue(TEXT("手动着陆后恢复地面操作"),
                !Pawn->IsPiloting() && Pawn->CanTakeOff() && Log.Ship.Fuel == (Run->Interrupted.Binding ? 2 : 3))) return true;
            const bool bService = Run->Previous.Control && !Run->bServiceChecked;
            auto* Station = AGHFieldStation::StationAt(*World, bService ? EGHStationSite::Service : EGHStationSite::Port);
            if (!Station) continue;
            if (!GH::PlayerTests::ReachStation(*Pawn, *Station)) return false;
            if (bService)
            {
                if (!Move.IsMovingOnGround()) return false;
                auto* Market = PC->FindComponentByClass<UGHCommerceComponent>();
                auto* Coop = PC->FindComponentByClass<UGHCoopComponent>();
                if (!TestTrue(TEXT("市场和协作入口已注册"), Market && Coop)) return true;
                Session->EnterCamp(*Station);
                const auto& Stock = Bag->GetSnapshot();
                GH::Inventory::FAmounts Extra{};
                Extra[GH::Inventory::Wood] = 1;
                FText Error;
                if (!TestTrue(TEXT("准备一份挂单材料"), Bag->ApplyMaterials(Extra, Stock.Revision, Error))) return true;
                const auto Wood = Stock.Quantity(GH::Inventory::Wood);
                FGHCommerceRequest Sale;
                Sale.Action = EGHCommerceAction::List;
                Sale.Material = GH::Inventory::Wood;
                Sale.Quantity = Sale.UnitPrice = 1;
                Sale.Assets = FGHAssetVersion(Log, Stock);
                constexpr auto Topic = EGHCoopTopic::Guild;
                Coop->ServerRequest(Intent, 1, {Topic});
                const auto* Guild = Host->Coop.Find(Topic);
                if (!TestNotNull(TEXT("刷新公会不要求资产版本"), Guild)) return true;
                const FGHCoopIntent Create{Topic, uint8(GH::Coop::EGuild::Create), INDEX_NONE, 0, Guild->Revision, Sale.Assets};

                // 服务站位置与报价完全相同，只有发起角色、控制或生命代次不同。
                auto NoPawn = Intent, OldLife = Intent;
                NoPawn.Source.Reset();
                --OldLife.Life;
                for (const auto& Stale : {Run->Previous, OldLife, NoPawn})
                {
                    Market->ServerRequest(Stale, 1, Sale);
                    Coop->ServerRequest(Stale, 2, Create);
                }
                if (!TestTrue(TEXT("旧授权不能挂单或创建公会"),
                    Sale.Assets == FGHAssetVersion(Log, Stock) && Guild->Revision == Create.Revision)) return true;
                Market->Pending.Begin(Run->Previous);
                Coop->Pending.Begin(Run->Previous);
                TestFalse(TEXT("换控后旧请求不再阻塞操作"), Market->IsWaiting() || Coop->IsWaiting());
                const auto SaleId = Market->Pending.Begin(Intent);
                const auto GuildId = Coop->Pending.Begin(Intent);
                Market->ClientResult_Implementation(Run->Previous, SaleId, {}, {}, INVTEXT("旧市场回执"), 0);
                Market->ClientResult_Implementation(OldLife, SaleId, {}, FGHFarmTerms::Current(), INVTEXT("旧农场回执"), 0);
                Coop->ClientResult_Implementation(OldLife, GuildId, Topic, {}, {}, {}, 0, INVTEXT("旧协作回执"));
                TestTrue(TEXT("晚到回执不覆盖当前面板或结束新请求"), Market->IsWaiting() && Coop->IsWaiting() &&
                    !Market->Revision && !Market->FarmTerms.HirePrice && !Coop->Serial);
                const TArray<FGHMarketEntry> Rows{FGHMarketEntry{}};
                FGHCoopState Cached;
                Cached.Revision = 1;
                Market->ClientResult_Implementation(Intent, SaleId, Rows, FGHFarmTerms::Current(), INVTEXT("市场"), 1);
                Coop->ClientResult_Implementation(Intent, GuildId, Topic, Cached, TEXT("甲"), TEXT("乙"), 1, INVTEXT("公会"));
                TestTrue(TEXT("仅本次回执更新面板并解除等待"), !Market->IsWaiting() && !Coop->IsWaiting() &&
                    Market->Entries.Num() == 1 && Market->FarmTerms.HirePrice && !Coop->Me.IsEmpty() && Coop->View.Revision);

                const auto OldSale = Market->Pending.Begin(Intent);
                const auto OldGuild = Coop->Pending.Begin(Intent);
                FGHSessionSnapshot Saved;
                Session->ReleasePlayer(Saved);
                Session->RestorePlayer(MoveTemp(Saved));
                // 通知到达之前客户端仍持有旧报价。原请求即使沿用完全相同的资产与公会版本，也不能成交。
                const auto RejectOld = [&]
                {
                    Market->ServerRequest(Intent, OldSale, Sale);
                    Coop->ServerRequest(Intent, OldGuild, Create);
                    return Sale.Assets == FGHAssetVersion(Log, Stock) && Stock.Quantity(GH::Inventory::Wood) == Wood &&
                        Guild->Revision == Create.Revision;
                };
                if (!TestTrue(TEXT("换绑通知前已阻止原会话挂单和创建公会"), !Intent.Resolve(PC) && RejectOld())) return true;
                PC->ResetClientRequests();
                const FGHActorIntent Fresh(*Pawn);
                TestTrue(TEXT("同角色原地换绑清除等待、报价和旧协作资料"), Fresh.Resolve(PC) == Pawn &&
                    Fresh.Life == Intent.Life && Fresh.Control != Intent.Control &&
                    !Market->Pending.bWaiting && !Coop->Pending.bWaiting && Market->Entries.IsEmpty() && !Market->FarmTerms.HirePrice &&
                    !Market->ClockOffset && Market->Feedback.IsEmpty() && !Coop->View.Revision && Coop->Me.IsEmpty() &&
                    Coop->Peer.IsEmpty() && Coop->Feedback.IsEmpty() && !Coop->ClockOffset);
                const auto NextSale = Market->Pending.Begin(Fresh);
                const auto NextGuild = Coop->Pending.Begin(Fresh);
                if (!TestTrue(TEXT("通知后迟到的交易仍不能结算"), RejectOld())) return true;
                Market->ClientResult_Implementation(Intent, OldSale, Rows, FGHFarmTerms::Current(), INVTEXT("上一会话"), 1);
                Coop->ClientResult_Implementation(Intent, OldGuild, Topic, Cached, TEXT("甲"), TEXT("乙"), 1, INVTEXT("上一会话"));
                Market->ClientResult_Implementation(Fresh, OldSale, Rows, FGHFarmTerms::Current(), INVTEXT("旧请求"), 1);
                Coop->ClientResult_Implementation(Fresh, OldGuild, Topic, Cached, TEXT("甲"), TEXT("乙"), 1, INVTEXT("旧请求"));
                TestTrue(TEXT("同一角色不能接收旧会话或旧编号的回执"), Market->IsWaiting() && Coop->IsWaiting() &&
                    Market->Entries.IsEmpty() && Coop->Me.IsEmpty());
                Coop->ServerRequest(Fresh, NextGuild, Create);
                if (!TestTrue(TEXT("换绑后可以相同报价创建公会，不改变个人资产"),
                    Guild->Revision == Create.Revision + 1 && Sale.Assets == FGHAssetVersion(Log, Stock))) return true;
                Market->ServerRequest(Fresh, NextSale, Sale);
                if (!TestTrue(TEXT("换绑后可按原报价挂单一次"), Stock.Quantity(GH::Inventory::Wood) == Wood - 1)) return true;
                Market->ClientResult_Implementation(Fresh, NextSale, {}, {}, {}, 2);
                Coop->ClientResult_Implementation(Fresh, NextGuild, Topic, {}, {}, {}, 2, {});
                TestFalse(TEXT("新会话的回执正常结束等待"), Market->IsWaiting() || Coop->IsWaiting());
                Run->bServiceChecked = true;
                return false;
            }
            if (!Pawn->CanTakeOff()) return false;
            if (!Run->Previous.Control)
            {
                // 登船期间同一控制器接回同一角色，不改变生命、日志或星港位置。
                Run->Previous = Intent;
                FGHFlightPlan Plan;
                Plan.Quantity = GH::Transit::Payload(Bag->GetSnapshot(), Log);
                PortControl->Requester = Intent;
                PortControl->bWaiting = true;
                PortControl->ClientResult_Implementation(Intent, INVTEXT("星港操作已完成"));
                if (!TestTrue(TEXT("完成后显示本次回执"), !PortControl->IsBoarding() && !PortControl->Status().IsEmpty())) return true;
                const FGHActorAuthority Original(Intent, *Session);
                PortControl->ScheduleDeparture(Original, TEXT("A1"), Plan, 1);
                if (!TestTrue(TEXT("候船期间锁定当前角色"), PortControl->IsBoarding())) return true;
                PC->UnPossess();
                PC->Possess(Pawn);
                PortControl->Depart(Original, TEXT("A1"), Plan, true);
                Ship->ClientNotice_Implementation(Intent, INVTEXT("旧驾驶回执"));
                if (!TestTrue(TEXT("重新接管取消旧航班和提示"), !PortControl->IsBoarding() &&
                    PortControl->Status().IsEmpty() && !Pawn->WasToolRejected() &&
                    Intent.Life == Pawn->Actions().Life() && Intent.Control != Pawn->ControlId() &&
                    PC->GetPawn() == Pawn && Session->IsBound())) return true;
                return false;
            }
            if (!Run->FirstLaunch)
            {
                Ship->ServerPilot(Intent, true, Log.Revision);
                if (!TestFalse(TEXT("未购船不能起飞"), Pawn->IsPiloting())) return true;
                using A = EGHPortAction;
                using namespace GH::Transit;
                const auto& Stock = Bag->GetSnapshot();
                auto Wallet = Log.Wallet;
                Wallet.Balance = ShipPrice + 2;
                Session->CommitWallet(Wallet);
                GH::Inventory::FAmounts Delta{};
                Delta[GH::Inventory::Wood] = 4;
                FText Error;
                if (!TestTrue(TEXT("准备木材"), Bag->ApplyMaterials(Delta, Stock.Revision, Error))) return true;
                const int32 Wood = Stock.Quantity(GH::Inventory::Wood);
                const FGHAssetVersion Preview(Log, Stock);
                PortControl->ServerPort(Run->Previous, A::BuyShip, {}, INDEX_NONE, 0, Preview, 0);
                if (!TestTrue(TEXT("控制权已变更，旧购船请求不能扣款"),
                    !Log.Ship.bOwned && Log.Revision == Preview.Journal && Log.Wallet.Balance == Wallet.Balance)) return true;
                for (auto Field : {&FGHAssetVersion::Journal, &FGHAssetVersion::Inventory, &FGHAssetVersion::Layout})
                {
                    auto Stale = Preview;
                    --(Stale.*Field);
                    PortControl->ServerPort(Intent, A::BuyShip, {}, INDEX_NONE, 0, Stale, 0);
                    if (!TestTrue(TEXT("任一资产版本过期时都不能购船"),
                        !Log.Ship.bOwned && Log.Revision == Preview.Journal && Log.Wallet.Balance == Wallet.Balance)) return true;
                }
                // 连续提交同一份预览，只有首个请求可改变船舱、背包和余额。
                const auto SubmitTwice = [&](A Action, int32 Item, int32 Count)
                {
                    const FGHAssetVersion Before(Log, Stock);
                    for (int32 I = 0; I < 2; ++I)
                        PortControl->ServerPort(Intent, Action, FString(), Item, Count, Before, 0);
                    return Log.Revision == Before.Journal + 1;
                };
                if (!TestTrue(TEXT("购船与加油各付款一次"),
                    SubmitTwice(A::BuyShip, INDEX_NONE, 0) && Log.Ship.bOwned && Log.Wallet.Balance == 2 &&
                    Log.Ship.Fuel == InitialFuel && SubmitTwice(A::Refuel, INDEX_NONE, 2) &&
                    Log.Ship.Fuel == InitialFuel + 2 && !Log.Wallet.Balance)) return true;
                const int32 BeforeLoading = Payload(Stock, Log);
                if (!TestTrue(TEXT("装货只从背包转出一次且载荷不变"),
                    SubmitTwice(A::Load, GH::Inventory::Wood, 2) && Log.Ship.Material == GH::Inventory::Wood &&
                    Log.Ship.Quantity == 2 && Stock.Quantity(GH::Inventory::Wood) == Wood - 2 &&
                    BeforeLoading >= Wood && Payload(Stock, Log) == BeforeLoading)) return true;
                FGHCharacterRecord Loaded;
                if (!TestTrue(TEXT("读回同一笔背包与船舱变更"),
                    FGHCharacterRecord::Read.Execute(Host->Seed, PC->AuthenticatedSlot(), Loaded) &&
                    Loaded.Journal.Ship.Quantity == 2 && Loaded.Bag.Quantity(GH::Inventory::Wood) == Wood - 2)) return true;
                if (!TestTrue(TEXT("卸货后清空货舱，木材守恒"),
                    SubmitTwice(A::Unload, GH::Inventory::Wood, 2) && !Log.Ship.Quantity &&
                    Log.Ship.Material == INDEX_NONE && Stock.Quantity(GH::Inventory::Wood) == Wood &&
                    Payload(Stock, Log) == BeforeLoading)) return true;

                // 首航手动续航，第二航中途换绑，第三航使用真实专服时钟。
                auto Equipped = Log;
                Equipped.Ship.Fuel = 5;
                ++Equipped.Revision;
                Session->PublishSettlement(Equipped);
                auto PreviousLife = Intent;
                --PreviousLife.Life;
                Ship->ServerPilot(Run->Previous, true, Log.Revision);
                Ship->ServerPilot(PreviousLife, true, Log.Revision);
                Ship->ServerPilot(Intent, true, Log.Revision - 1);
                if (!TestTrue(TEXT("过期请求不扣油"), !Pawn->IsPiloting() && Log.Ship.Fuel == 5)) return true;
                const int32 Revision = Log.Revision;
                Ship->ServerPilot(Intent, true, Revision);
                Ship->ServerPilot(Intent, true, Log.Revision);
                if (!TestTrue(TEXT("起飞只扣一份油并禁止其他动作"), Pawn->IsPiloting() && Move.IsFlying() &&
                    Log.Ship.Fuel == 4 && !Pawn->Actions().Allows(EGHMotion::Strike) &&
                    !Pawn->Actions().Allows(EGHMotion::Interact) && !Pawn->Actions().Allows(EGHMotion::Equip))) return true;
                Ship->ContinueFlight({Run->Previous, *Session}, Log.Revision);
                Ship->ServerPilot(Run->Previous, false, Log.Revision);
                if (!TestTrue(TEXT("旧续航和降落不能影响当前航段"), Move.IsFlying() &&
                    !Pawn->IsShipLanding() && Log.Ship.Fuel == 4)) return true;
                Run->FirstLaunch = Log.Revision;
                return false;
            }
            Ship->ServerPilot(Intent, true, Log.Revision);
            if (!Run->Interrupted.Binding)
            {
                Run->Interrupted = Ship->Flight;
                const auto Revision = Log.Revision;
                FGHSessionSnapshot Saved;
                Session->ReleasePlayer(Saved);
                Session->RestorePlayer(MoveTemp(Saved));
                if (!TestTrue(TEXT("原地换绑立即转入受控降落"), !Intent.Resolve(PC) && Pawn->IsShipLanding() &&
                    FGHActorIntent(*Pawn).Resolve(PC) == Pawn && Intent.Life == Pawn->Actions().Life())) return true;
                Ship->ContinueFlight(Run->Interrupted, Revision);
                if (!TestTrue(TEXT("旧航段不扣新会话燃油"),
                    !Run->Interrupted.Player() && Pawn->IsShipLanding() && Log.Revision == Revision && Log.Ship.Fuel == 2))
                    return true;
                return false;
            }
            Ship->ContinueFlight(Run->Interrupted, Log.Revision);
            Ship->ServerPilot(Intent, false, Run->FirstLaunch);
            if (!TestTrue(TEXT("旧会话续航和旧降落请求不影响再次起飞"), Pawn->IsPiloting() &&
                !Pawn->IsShipLanding() && Move.IsFlying() && Log.Ship.Fuel == 1)) return true;
            Run->Launched = World->GetTimeSeconds();
            return false;
        }
        return false;
    }));
    return true;
}
#endif
