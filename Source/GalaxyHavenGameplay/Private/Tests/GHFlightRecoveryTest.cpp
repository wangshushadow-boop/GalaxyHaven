#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Containers/Ticker.h"
#include "UObject/UObjectGlobals.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlanetLanding.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Home/GHHome.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHGroundTransfer.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFlightRecoveryTest, "GalaxyHaven.Server.FlightRecovery",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFlightRecoveryTest::RunTest(const FString&)
{
    // 每次断开由启动器以同一玩家凭据重新连接入口。只注入故障，交接和重登走实际连接。
    enum class EStep { Before, Depart, AfterCommit, Respawn, Return, Reboard, BeforeCommit, Offline, Retry, Done };
    struct FRun
    {
        EStep Step = EStep::Before;
        double Start = FPlatformTime::Seconds();
        FGHActorIntent BeforeRespawn;
        TWeakObjectPtr<AGHPlanetCharacter> Blocker;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        auto& Step = Run->Step;
        if (FPlatformTime::Seconds() - Run->Start > 450.)
        {
            AddError(FString::Printf(TEXT("换星恢复超时，步骤 %d"), int32(Step)));
            return true;
        }
        FGHGalaxyHost* Host = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer &&
                (Host = FGHGalaxyHost::For(*Context.World()))) break;
        auto* Slot = Host ? Host->Players.Find(0) : nullptr;
        if (!Slot) return false;
        const auto& Entry = Host->Entry;
        const bool bHome = Entry == TEXT("H1");
        auto* PC = Slot->Online.Get();
        if (Step == EStep::Offline)
        {
            const auto* Hub = Host->Worlds.FindRef(Entry).Get();
            if (PC || !Hub || Hub->GetGameState<AGHGalaxyGameState>()->Planet().Scene()) return false;
            if (!TestTrue(TEXT("站点故障后保留原星快照"), Slot->Current == TEXT("A1") && Slot->Offline &&
                Slot->Offline->Inventory.Snapshot.Quantity(GH::Inventory::Wood) == 6)) return true;
            const auto& Cargo = Slot->Offline->Session.Journal.Ship;
            if (!bHome && !TestTrue(TEXT("目标故障不扣燃料、不改变货舱"),
                Cargo.Fuel == 4 && Cargo.Quantity == 8 && Cargo.Material == GH::Inventory::Plank)) return true;
            Step = EStep::Retry;
            UE_LOG(LogTemp, Display, TEXT("FlightRecovery offline=3"));
            return false;
        }
        if (!PC) return false;
        auto* World = PC->GetWorld();
        auto* Game = World->GetGameState<AGHGalaxyGameState>();
        const auto& Id = Game->GetChart().Generation.PlanetId;
        auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        auto* Pawn = PC->GetPawn<AGHPlanetCharacter>();
        if (Step == EStep::BeforeCommit && Id == Entry)
        {
            if (!TestTrue(TEXT("未通过落地校验前仍属来源星"), !Session->IsBound() && !Pawn &&
                Slot->Current == TEXT("A1") && Slot->Offline.IsSet())) return true;
            Game->Planet().Fail(INVTEXT("测试公共站点初始化失败"));
            Step = EStep::Offline;
            return false;
        }
        if (!Session->IsBound()) return false;
        const auto& Stock = Bag->GetSnapshot();
        if (!TestTrue(TEXT("只恢复一次随身物品且无航费"), Slot->Current == Id && !Slot->Offline &&
            Stock.Quantity(GH::Inventory::Wood) == (Step == EStep::Before ? 5 : 6) && !Session->State().Wallet.Balance))
            return true;
        if (Step == EStep::AfterCommit && Id == TEXT("A1"))
        {
            if (!TestNull(TEXT("归属提交后尚未分配角色"), Pawn)) return true;
            const auto& Cargo = Session->State().Ship;
            if (!bHome && !TestTrue(TEXT("提交时只扣一程燃料"), Cargo.Fuel == 4 && Cargo.Quantity == 8)) return true;
            Step = EStep::Respawn;
            auto* Landing = PC->FindComponentByClass<UGHPlanetLanding>();
            if (!TestTrue(TEXT("归属提交后独立等待场景确认"), Landing && Landing->Deadline.bCommitted)) return true;
            Landing->Deadline.Timer.until = FPlatformTime::Seconds();
            Landing->PollLanding();
            if (!TestTrue(TEXT("落地超时释放连接并保留目的地"), !Landing->Region() &&
                Slot->Online.IsExplicitlyNull() && Slot->Current == Id && Slot->Offline.IsSet())) return true;
            UE_LOG(LogTemp, Display, TEXT("FlightRecovery offline=2"));
            return false;
        }
        if (!Pawn) return false;
        auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
        if (Step == EStep::Before)
        {
            if (!bHome)
            {
                auto* Panel = PC->FindComponentByClass<UGHHomeComponent>();
                TGuardValue<GH::Home::FRegistry> Registry(Host->Homes, GH::Home::FRegistry{});
                TGuardValue<TArray<FGHHomeView>> Views(Panel->Homes, TArray<FGHHomeView>{});
                Host->Homes.Names = {TEXT("pilot")};
                auto& Site = Host->Homes.Sites.AddDefaulted_GetRef();
                Site.Id = TEXT("H2");
                Site.Owner = Host->Homes.Names[0];
                Site.Gate = Entry;
                Site.Revision = 1;
                Panel->Refresh();
                for (bool bIsolated : {true, false})
                {
                    Host->SetHomeIsolation(Site.Id, bIsolated);
                    const auto* View = Panel->Find(Site.Id);
                    TestTrue(TEXT("隔离启停同步更新星图权限和虫洞，不修改产权版本"),
                        View && View->Revision == 1 && View->bCanVisit != bIsolated &&
                        (bIsolated ? View->Gate.IsEmpty() : View->Gate == Entry));
                }
            }
            GH::Inventory::FAmounts Delta{};
            Delta[GH::Inventory::Wood] = 1;
            FText Error;
            if (!TestTrue(TEXT("入场写入可辨认的库存"), Bag->ApplyMaterials(Delta, Stock.Revision, Error))) return true;
            FGHFlightPlan Remote;
            Remote.Quantity = GH::Transit::Payload(Stock, Session->State());
            Travel->Depart(FGHActorAuthority(*Pawn), TEXT("A1"), Remote, false);
            if (!TestTrue(TEXT("远程登船不创建目标世界"), !Host->Worlds.Contains(TEXT("A1")) &&
                !Slot->Flight.Id.IsValid() && PC->GetPawn() == Pawn)) return true;
            Step = EStep::Depart;
            PC->RejectLanding(INVTEXT("测试出发前断线"));
            UE_LOG(LogTemp, Display, TEXT("FlightRecovery offline=1"));
            return false;
        }
        const auto& Work = Session->State().Production;
        if (bHome && Id == TEXT("A1"))
        {
            const auto& Homes = Game->GetChart().Homes;
            if (!TestTrue(TEXT("家园实测模板、仓库和工单隔离"), Homes.Num() == 1 &&
                Homes[0].Resources.Contains(TEXT("木材 3 份/株")) && !Homes[0].Resources.Contains(TEXT("预览")) &&
                !Bag->HasChest() && !Stock.Chest[GH::Inventory::Stone] && !Session->State().Camp &&
                Work.Places[0].Order.Stage == EGHOrder::Idle && Work.Away.Num() == 1 && Work.Away[0].Id == 71))
                return true;
        }
        if (Step == EStep::Respawn)
        {
            if (!TestTrue(TEXT("重登最后已提交星"), Id == TEXT("A1"))) return true;
            if (!bHome && !TestTrue(TEXT("重登不重复收取航费"), Session->State().Ship.Fuel == 4)) return true;
            const auto& Center = Pawn->LandingPose;
            auto* Other = World->SpawnActor<AGHExplorerCharacter>(Center.GetLocation(), Center.Rotator());
            if (!TestNotNull(TEXT("占用首选复活点"), Other)) return true;
            Other->GetCharacterMovement()->DisableMovement();
            Run->Blocker = Other;
            Run->BeforeRespawn.Capture(*Pawn);
            Pawn->GetAbilitySystemComponent()->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 0.f);
            Pawn->GetCharacterMovement()->DisableMovement();
            Pawn->ReturnToLanding();
            Step = EStep::Return;
            return false;
        }
        if (Step == EStep::Return)
        {
            if (!Pawn->Health() || !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
            if (!TestTrue(TEXT("拥堵时在保护区换位复活"), Run->Blocker.IsValid() &&
                Pawn->Actions().Life() == Run->BeforeRespawn.Life + 1 && GH::Planet::Protected(*World, Pawn->GetActorLocation()) &&
                FVector::Dist(Pawn->GetActorLocation(), Run->Blocker->GetActorLocation()) > 100.)) return true;
            Run->Blocker->Destroy();
            Step = EStep::Reboard;
        }
        if (Step == EStep::Done)
        {
            if (Id != Entry) return false;
            TestTrue(TEXT("故障解除后可零星币返航"), AGHFieldStation::Ready(*World));
            const auto& Cargo = Session->State().Ship;
            if (!bHome) TestTrue(TEXT("两次交接、重复请求与断线重试后守恒"),
                !Cargo.Fuel && Cargo.Quantity == 8 && Cargo.Material == GH::Inventory::Plank);
            if (bHome)
            {
                const auto& Order = Work.Places[0].Order;
                TestTrue(TEXT("回到原星恢复箱子和暂停的工单"), Bag->HasChest() && Stock.Chest[GH::Inventory::Stone] == 1 &&
                    Work.Away.IsEmpty() && Order.Id == 71 && Order.Stage == EGHOrder::Running &&
                    Order.EndTime > World->GetTimeSeconds() && Session->State().Camp == AGHFieldStation::StationAt(*World, EGHStationSite::Service));
            }
            return true;
        }
        if (Step != EStep::Depart && Step != EStep::Reboard && Step != EStep::Retry) return false;
        const bool bOutbound = Step == EStep::Depart;
        if (!TestTrue(TEXT("重连未误判为返航"), Id == (bOutbound ? Entry : TEXT("A1")))) return true;
        const auto* Port = AGHFieldStation::StationAt(*World, EGHStationSite::Port);
        if (!Port || !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
        const auto Rebind = [Session]
        {
            FGHSessionSnapshot Saved;
            Session->ReleasePlayer(Saved);
            Session->RestorePlayer(MoveTemp(Saved));
        };
        if (bHome && bOutbound)
        {
            // 测试家园单独放置一只箱子和一张长工单，使错误地随身搬运或清空可观测。
            GH::Inventory::FAmounts Materials{};
            Materials[GH::Inventory::Wood] = Bag->ChestCost();
            Materials[GH::Inventory::Stone] = 1;
            FText Error;
            if (!TestTrue(TEXT("准备建箱材料"), Bag->ApplyMaterials(Materials, Stock.Revision, Error))) return true;
            const FGHActorIntent Builder(*Pawn);
            auto Expired = Builder;
            --Expired.Life;
            const auto BeforeChest = Stock.Revision;
            Bag->ServerBuildChest(Expired, BeforeChest, Bag->ChestCost());
            if (!TestTrue(TEXT("前一生命建箱不得生成实体或扣料"), !Bag->HasChest() && Stock.Revision == BeforeChest)) return true;
            Bag->ServerBuildChest(Builder, BeforeChest, Bag->ChestCost());
            const int32 Revision = Stock.Revision;
            auto* Chest = Bag->Storage.Get();
            if (!TestNotNull(TEXT("建成私人箱"), Chest)) return true;
            Bag->ServerTransfer(FGHActorIntent(*Pawn), 1, nullptr, GH::Inventory::Stone, true, 1, Revision);
            if (!TestTrue(TEXT("旧箱体失效后不能改用当前箱子"), Stock.Revision == Revision &&
                !Stock.Chest[GH::Inventory::Stone])) return true;
            Bag->ServerTransfer(Expired, 1, Chest, GH::Inventory::Stone, true, 1, Revision);
            if (!TestTrue(TEXT("旧请求不能操作当前私人箱"), Stock.Revision == Revision && !Stock.Chest[GH::Inventory::Stone])) return true;
            const auto First = Bag->PendingTransfer.Begin(Builder);
            Bag->ClientTransferResult_Implementation(Expired, First, GH::Inventory::Stone, 0, Revision, EGHResult::Stale);
            if (!TestTrue(TEXT("迟到回执不能结束新角色的存取等待"), Bag->IsPending())) return true;
            Rebind();
            Bag->ServerTransfer(Builder, First, Chest, GH::Inventory::Stone, true, 1, Revision);
            PC->ResetClientRequests();
            if (!TestTrue(TEXT("原地换绑取消存取等待，拒绝旧请求"), !Bag->PendingTransfer.bWaiting && !Bag->IsPending() &&
                Stock.Revision == Revision && !Stock.Chest[GH::Inventory::Stone])) return true;
            const FGHActorIntent Viewer(*Pawn);
            const auto Retry = Bag->PendingTransfer.Begin(Viewer);
            Bag->ClientTransferResult_Implementation(Builder, Retry, GH::Inventory::Stone, 0, Revision, EGHResult::Stale);
            Bag->ClientTransferResult_Implementation(Viewer, First, GH::Inventory::Stone, 0, Revision, EGHResult::Stale);
            if (!TestTrue(TEXT("同角色旧回执不能结束新存取"), Bag->IsPending())) return true;
            Bag->ClientTransferResult_Implementation(Viewer, Retry, GH::Inventory::Stone, 1, Revision + 1, EGHResult::Success);
            if (!TestTrue(TEXT("成功回执等待对应库存同步"), !Bag->PendingTransfer.bWaiting && Bag->IsPending())) return true;
            Rebind();
            PC->ResetClientRequests();
            if (!TestTrue(TEXT("原会话的库存版本不阻塞新存取"), !Bag->ConfirmedRevision && !Bag->IsPending())) return true;
            Bag->ServerTransfer(FGHActorIntent(*Pawn), 2, Chest, GH::Inventory::Stone, true, 2, Revision);
            if (!TestTrue(TEXT("拒绝与预览不符的数量，库存版本不变"),
                Stock.Revision == Revision && !Stock.Chest[GH::Inventory::Stone])) return true;
            {
                const auto Before = Stock;
                const auto Reservations = Bag->Reservations;
                Bag->Reservations.BindLambda([&]
                {
                    Chest->SetOwner(nullptr);
                    return Session->State().PendingGrants();
                });
                Bag->ServerTransfer(FGHActorIntent(*Pawn), 3, Chest, GH::Inventory::Stone, true, 1, Revision);
                Bag->Reservations = Reservations;
                const bool bRevoked = !Chest->GetOwner();
                Chest->SetOwner(PC);
                if (!TestTrue(TEXT("提交前失去箱子归属，背包和箱子不变"), bRevoked &&
                    FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Stock, 0))) return true;
            }
            const auto InterruptTransfer = [&](bool bToChest, bool bRelease = false)
            {
                const FGHActorAuthority Author(*Pawn);
                const auto Before = Stock;
                const auto Reservations = Bag->Reservations;
                FGHSessionSnapshot Saved;
                Bag->Reservations.BindLambda([&]
                {
                    if (bRelease) Session->ReleasePlayer(Saved);
                    else
                    {
                        PC->UnPossess();
                        PC->Possess(Pawn);
                    }
                    return Session->State().PendingGrants();
                });
                Bag->ServerTransfer(Author.Actor, 3, Chest, GH::Inventory::Stone, bToChest, 1, Stock.Revision);
                Bag->Reservations = Reservations;
                if (bRelease) Session->RestorePlayer(MoveTemp(Saved));
                return !Author.Player() && !Author.Actor.Matches(*Pawn) &&
                    Author.Actor.Life == Pawn->Actions().Life() && FGHActorAuthority(*Pawn).Player() == Pawn &&
                    FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Stock, 0);
            };
            if (!TestTrue(TEXT("存箱结算时换会话或重控，背包和箱子不变"),
                InterruptTransfer(true, true) && InterruptTransfer(true))) return true;
            Bag->ServerTransfer(FGHActorIntent(*Pawn), 4, Chest, GH::Inventory::Stone, true, 1, Revision);
            if (!TestTrue(TEXT("新请求仅存入一份石材，取出时重控不变"),
                Bag->HasChest() && Stock.Chest[GH::Inventory::Stone] == 1 && InterruptTransfer(false))) return true;
            Session->EnterCamp(*AGHFieldStation::StationAt(*World, EGHStationSite::Service));
            FGHProductionOrder Order;
            Order.Id = 71;
            Order.DefinitionId = 2001;
            Order.DurationMs = 60000;
            Order.Stage = EGHOrder::Running;
            Order.Outputs.Init(0, GH::Inventory::MaterialCount());
            Order.Outputs[GH::Inventory::Plank] = 1;
            Session->CommitOrder(0, MoveTemp(Order));
        }
        if (!bHome && !AGHFieldStation::AtPort(*Pawn))
        {
            auto Anchor = Port->GetActorTransform();
            Anchor.AddToTranslation(-Port->GetActorRightVector() * 140.);
            GH::Planet::TransferToGround(*Pawn, Anchor, true);
            return false;
        }
        if (!bHome && !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        if (bHome)
        {
            const auto Stand = Port->GetActorLocation() + Port->GetActorUpVector() * 110. - Port->GetActorRightVector() * 140.;
            Pawn->SetActorLocationAndRotation(Stand, Port->GetActorRotation(), false, nullptr, ETeleportType::TeleportPhysics);
        }
        if (!TestTrue(TEXT("星港复核"), AGHFieldStation::AtPort(*Pawn))) return true;
        if (bOutbound)
        {
            TGuardValue<int32> NoPort(Host->BasePort, 0);
            FGHFlightPlan Unavailable;
            Unavailable.Quantity = GH::Transit::Payload(Stock, Session->State());
            Travel->Depart(FGHActorAuthority(*Pawn), TEXT("A2"), Unavailable, true);
            if (!TestTrue(TEXT("开星失败不会释放角色或遗留许可"), PC->GetPawn() == Pawn &&
                Session->IsBound() && !Slot->Flight.Id.IsValid() && !Host->Worlds.Contains(TEXT("A2")))) return true;
        }
        const FString Target = bOutbound ? TEXT("A1") : Entry;
        FGHFlightPlan Plan;
        if (!bHome)
        {
            Plan.Route = EGHRoute::Ship;
            Plan.Material = GH::Inventory::Plank;
            if (bOutbound)
            {
                auto Equipped = Session->State();
                Equipped.Ship.bOwned = true;
                Equipped.Ship.Fuel = 8;
                Equipped.Ship.Material = Plan.Material;
                Equipped.Ship.Quantity = 8;
                ++Equipped.Revision;
                Session->PublishSettlement(Equipped);
            }
        }
        Plan.Quantity = GH::Transit::Payload(Stock, Session->State());
        const FGHActorIntent Intent(*Pawn);
        if (bOutbound && !bHome)
        {
            const FGHAssetVersion Before(Session->State(), Stock);
            Travel->ServerPort(Intent, EGHPortAction::BuildGate, Target, INDEX_NONE, 0, Before, 0);
            if (!TestTrue(TEXT("建门已排队"), Travel->IsBoarding())) return true;
            Rebind();
            if (!TestTrue(TEXT("换绑立即解除旧建门等待"), !Travel->IsBoarding() && !Intent.Resolve(PC))) return true;
            Travel->ServerVisit(Intent, Target, Plan);
            if (!TestFalse(TEXT("换绑前的请求不能重新候船"), Travel->IsBoarding())) return true;
            Travel->ServerVisit(FGHActorIntent(*Pawn), Target, Plan);
            if (!TestTrue(TEXT("同一角色可重新候船"), Travel->IsBoarding())) return true;
            Rebind();
            if (!TestFalse(TEXT("原地换绑解除旧候船等待"), Travel->IsBoarding())) return true;
            // 等排队的建门和候船都执行完，再在实际开星回调中换绑。
            const FGHActorAuthority Next(*Pawn);
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Travel,
                [this, Travel, Host, Next, Target, Plan, Rebind, Before, Session, Bag](float)
                {
                    auto* Walker = Next.Player();
                    if (!TestTrue(TEXT("失效的排队请求不能开星或续排"), Walker && !Travel->IsBoarding() &&
                        !Host->Worlds.Contains(Target))) return false;
                    auto& Loaded = FCoreUObjectDelegates::PostLoadMapWithWorld;
                    const auto Handle = Loaded.AddLambda([&](UWorld* Opened)
                    {
                        if (Opened && Host->Worlds.FindRef(Target).Get() == Opened) Rebind();
                    });
                    Travel->Depart(Next, Target, Plan, true);
                    Loaded.Remove(Handle);
                    const auto* Live = Host->Players.Find(0);
                    const auto Fresh = FGHActorIntent::From(Travel->GetOwner());
                    if (!TestTrue(TEXT("开星时同人同生命换绑，旧授权不能扣费或交接"),
                        Live && !Live->Flight.Id.IsValid() && !Next.Player() && !Next.Actor.Resolve(Travel->GetOwner()) &&
                        Fresh.Current() == Walker && Fresh.Life == Next.Actor.Life &&
                        Session->IsBound() && FGHAssetVersion(Session->State(), Bag->GetSnapshot()) == Before)) return false;
                    Travel->ServerVisit(Fresh, Target, Plan);
                    Travel->ServerVisit(Fresh, Target, Plan);
                    return false;
                }));
            Step = EStep::AfterCommit;
            return false;
        }
        Travel->ServerVisit(Intent, Target, Plan);
        Travel->ServerVisit(Intent, Target, Plan);
        if (Step == EStep::Reboard)
        {
            Travel->Depart({Run->BeforeRespawn, *Session}, Target, Plan, true);
            Travel->ClientBoarding_Implementation(Run->BeforeRespawn, 5);
            Travel->ClientResult_Implementation(Run->BeforeRespawn, INVTEXT("旧航班回执"));
            if (!TestTrue(TEXT("前一生命的候船回调不能抢先交接或解除新航班等待"),
                Travel->IsBoarding() && !Travel->ReadyAt && !Slot->Flight.Id.IsValid() && PC->GetPawn() == Pawn && Session->IsBound()))
                return true;
        }
        Step = bOutbound ? EStep::AfterCommit : Step == EStep::Reboard ? EStep::BeforeCommit : EStep::Done;
        return false;
    }));
    return true;
}
#endif
