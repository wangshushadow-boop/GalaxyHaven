#include "Economy/GHCommerce.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "UObject/UObjectGlobals.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Home/GHHome.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHGroundTransfer.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHTerrainToolComponent.h"
#include "Players/GHCharacterRecord.h"
#include "Production/GHFarmRules.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlayerSave.h"
#include "Tests/GHWorkRequest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFarmAuthorityTest, "GalaxyHaven.Server.FarmAuthority",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFarmAuthorityTest::RunTest(const FString&)
{
    if (!GH::PlayerTests::HasIsolatedSave()) return false;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        enum class ELease { Start, Pending, Retry, Sent } Lease = ELease::Start;
        int64 Deed = 0;
        int32 Journal = 0;
        FGHActorIntent Departure;
        FGHProductionOrder Manual;
        FGHJourneyRequest Dispatch;
        FGHAssetVersion BeforeWork;
        int32 Wood = 0;
        int64 Balance = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (HasAnyErrors()) return true;
        if (FPlatformTime::Seconds() - Run->Start > 150.)
        {
            AddError(TEXT("正式家园农场测试超时"));
            return true;
        }
        FGHGalaxyHost* Host = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer &&
                (Host = FGHGalaxyHost::For(*Context.World()))) break;
        const auto* Slot = Host ? Host->Players.Find(0) : nullptr;
        auto* PC = Slot ? Slot->Online.Get() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (!Pawn || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            !Pawn->Actions().Allows(EGHMotion::Interact)) return false;
        const FString HomeId = TEXT("H2");
        const bool bHome = Slot->Current == HomeId;
        if (Run->Departure.Control && !bHome) return false;
        auto* World = PC->GetWorld();
        auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        auto* Station = AGHFieldStation::StationAt(*World, bHome ? EGHStationSite::Service : EGHStationSite::Port);
        if (!Session || !Session->IsBound() || !Bag || !Station) return false;
        const auto& Log = Session->State();
        const auto& Stock = Bag->GetSnapshot();
        const FGHActorIntent Before(*Pawn);
        if (bHome && !Bag->HasChest())
        {
            if (!TestTrue(TEXT("已进入自有正式家园"), GH::Planet::Role(*World) == EGHPlanetRole::Home &&
                GH::Home::Allowed(*PC, EGHHomeRight::Manage))) return true;
            // 正式家园的出生台地禁止建箱，先到保护区外建造，再回服务站经营。
            if (GH::Planet::Protected(*World, Pawn->GetActorLocation(), 100.))
            {
                const auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
                const auto Center = Planet.Frame().ToWorld(Planet.Terrain()->Landmarks().Plateau);
                auto Anchor = Station->GetActorTransform();
                Anchor.SetLocation(Center + Station->GetActorRightVector() * (GH::Planet::SafeRadiusCm + 400.));
                if (GH::Planet::TransferToGround(*Pawn, Anchor, true) == GH::Planet::EGroundTransfer::Blocked)
                {
                    AddError(TEXT("保护区外找不到建箱落点"));
                    return true;
                }
                return false;
            }
            // 采集收益和地形共用同一次提交。预留期间的封存先于入包、任务进度和地表写入生效。
            const auto& Planet = World->GetGameState<AGHGalaxyGameState>()->Planet();
            auto* Deed = Host->Homes.Sites.FindByPredicate([&](const auto& Site){ return Site.Id == HomeId; });
            const auto& Brush = UGHTerrainToolComponent::TestBrush;
            if (!TestTrue(TEXT("可以在自有家园试挖"), Deed && !Deed->bSealPending && Brush.IsBound())) return true;
            const auto Terrain = Planet.Revision(), Inventory = Stock.Revision, Journal = Log.Revision;
            const auto Reservations = Bag->Reservations;
            Bag->Reservations.BindLambda([&]
            {
                Deed->bSealPending = true;
                return Log.PendingGrants();
            });
            const FVector Up = Pawn->GetActorUpVector();
            const FVector Eye = Pawn->GetActorLocation() + Up * 45.;
            const FVector Away = Pawn->GetActorLocation() - Planet.Frame().ToWorld(Planet.Terrain()->Landmarks().Plateau);
            const FVector Aim = (FVector::VectorPlaneProject(Away, Up).GetSafeNormal() * 1.5 - Up).GetSafeNormal();
            FText Feedback;
            const bool bApplied = Brush.Execute(FGHActorAuthority(*Pawn), GH::Planet::ETool::Dig, Eye, Aim, nullptr, Feedback);
            Bag->Reservations = Reservations;
            const bool bSealed = Deed->bSealPending;
            Deed->bSealPending = false;
            if (!bApplied && !bSealed) return false; // 等待施工范围内的碰撞和网格就绪。
            if (!TestTrue(TEXT("地形结算期间封存，原控制和库存仍有效也必须整笔撤销"),
                !bApplied && bSealed && Before.Resolve(PC) == Pawn && Planet.Revision() == Terrain &&
                Stock.Revision == Inventory && Log.Revision == Journal)) return true;
            Bag->ServerBuildChest(Before, Stock.Revision, Bag->ChestCost());
            auto Next = Stock;
            Next.Chest[GH::Inventory::Soil] = GH::Farm::BuildCost;
            ++Next.Revision;
            if (!TestTrue(TEXT("私人箱内备足一次建田材料"), Bag->HasChest() &&
                Bag->CommitSnapshot(MoveTemp(Next), Stock.Revision, Stock.Layout.Version, []{},
                    GH::Inventory::EGrant::Chest) == EGHResult::Success)) return true;
        }
        if (!GH::PlayerTests::ReachStation(*Pawn, *Station)) return false;
        if (!bHome)
        {
            auto* Home = PC->FindComponentByClass<UGHHomeComponent>();
            auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
            const auto* Site = Home ? Home->Find(HomeId) : nullptr;
            if (!TestTrue(TEXT("主星可办理正式家园租约"), Site && Travel && Slot->Current == Host->Entry)) return true;
            using ELease = FRun::ELease;
            if (Run->Lease == ELease::Start)
            {
                auto Wallet = Log.Wallet;
                Wallet.Balance = int64(Site->Rent) + FGHFarmTerms::Current().HirePrice;
                Session->CommitWallet(Wallet);
                Run->Balance = Wallet.Balance;
                Run->Deed = Site->Revision;
                Run->Journal = Log.Revision;
                Run->Lease = ELease::Pending;
                Home->ServerRequest(Before, 1, HomeId, EGHHomeAction::Rent, TEXT("Home"), Run->Deed, Run->Journal);
                PC->UnPossess();
                PC->Possess(Pawn);
                const FGHActorIntent Current(*Pawn);
                if (!TestTrue(TEXT("产权请求排队后同命重控"), Current.Resolve(PC) == Pawn &&
                    Before.Life == Current.Life && !Before.Resolve(PC))) return true;

                const int32 First = Home->BeginRequest(Current);
                TestTrue(TEXT("产权申请等待中禁止连点"), First && Home->IsWaiting() && !Home->BeginRequest(Current));
                Home->Deadline = FPlatformTime::Seconds() - 1.;
                Home->ClientResult_Implementation(Current, First, INVTEXT("迟到"));
                TestTrue(TEXT("超时停止等待，不能把迟到回执当成当前结果"),
                    !Home->IsWaiting() && Home->Status().ToString().Contains(TEXT("超时")));
                const int32 Retry = Home->BeginRequest(Current);
                Home->ClientResult_Implementation(Current, First, INVTEXT("旧请求"));
                Home->ClientResult_Implementation(Before, Retry, INVTEXT("旧角色"));
                TestTrue(TEXT("旧请求或旧角色不能结束新等待"), Retry > First && Home->IsWaiting());
                Home->ClientResult_Implementation(Current, Retry, INVTEXT("当前"));
                Home->ClientResult_Implementation(Current, Retry, INVTEXT("重复"));
                TestTrue(TEXT("产权回执只生效一次"), !Home->IsWaiting() && Home->Status().EqualTo(INVTEXT("当前")));

                // 与产权回调同一队列，等旧请求执行完再检查。开星也必须放在世界遍历之外。
                FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Home,
                    [this, Run, Home, Host, PC, Session, Current, HomeId](float)
                    {
                        auto* Walker = Current.Resolve(PC);
                        if (!TestNotNull(TEXT("当前角色仍在线"), Walker)) return false;
                        const auto Rent = [&](const FGHActorAuthority& Who)
                        {
                            return Home->Resolve(Who, HomeId, EGHHomeAction::Rent, TEXT("Home"), Run->Deed, Run->Journal);
                        };
                        const FGHActorAuthority Original(Current, *Session);
                        auto OldLife = Current, Missing = Current;
                        --OldLife.Life;
                        Missing.Source.Reset();
                        TestFalse(TEXT("旧生命拒绝有回执"), Rent({OldLife, *Session}).IsEmpty());
                        TestFalse(TEXT("空角色拒绝有回执"), Rent({Missing, *Session}).IsEmpty());
                        FGHSessionSnapshot Saved;
                        Session->ReleasePlayer(Saved);
                        Session->RestorePlayer(MoveTemp(Saved));
                        TestFalse(TEXT("旧会话拒绝有回执"), Rent(Original).IsEmpty());
                        TestFalse(TEXT("迟到的产权请求不能借用新会话"), Rent({Current, *Session}).IsEmpty());
                        const FGHActorIntent Fresh(*Walker);
                        const auto* Deed = Host->Homes.Find(HomeId);
                        if (!TestTrue(TEXT("旧控制、旧生命、空角色与旧会话不能开星或扣款"),
                            !Host->Worlds.Contains(HomeId) && Deed && Deed->Revision == Run->Deed &&
                            !Current.Resolve(PC) && Fresh.Resolve(PC) == Walker && Fresh.Life == Current.Life &&
                            Session->BindingId() != Original.Binding && Session->State().Revision == Run->Journal &&
                            Session->State().Wallet.Balance == Run->Balance)) return false;

                        auto& Loaded = FCoreUObjectDelegates::PostLoadMapWithWorld;
                        const auto Handle = Loaded.AddLambda([&](UWorld* Opened)
                        {
                            if (Opened && Host->Worlds.FindRef(HomeId).Get() == Opened)
                            {
                                PC->UnPossess();
                                PC->Possess(Walker);
                            }
                        });
                        Home->BeginRequest(Fresh);
                        const auto Denied = Rent({Fresh, *Session});
                        Loaded.Remove(Handle);
                        TestTrue(TEXT("开星中换控撤销临时世界，等待和提示同步失效"),
                            !Fresh.Resolve(PC) && Host->FailedHomes.Contains(HomeId) && !Denied.IsEmpty() &&
                            !Home->IsWaiting() && Home->Status().IsEmpty());
                        Run->Lease = ELease::Retry;
                        return false;
                    }));
                return false;
            }
            if (Run->Lease == ELease::Pending || Host->FailedHomes.Contains(HomeId)) return false;
            if (Run->Lease == ELease::Retry)
            {
                if (!TestTrue(TEXT("撤销后原报价仍有效，产权、余额和角色版本不变"),
                    Site->bFree && Site->Revision == Run->Deed && !Host->Worlds.Contains(HomeId) &&
                    Log.Wallet.Balance == Run->Balance && Log.Revision == Run->Journal)) return true;
                Home->ServerRequest(Before, Home->LastRequest + 1, HomeId, EGHHomeAction::Rent,
                    TEXT("Home"), Run->Deed, Run->Journal);
                Run->Lease = ELease::Sent;
                return false;
            }
            if (!Site->bOwner || !Site->bCanVisit) return false;
            // 退租不会开星或扣款，仍须拒绝开星时失效的操作者，哪怕报价已更新。
            Home->Resolve({Home->Requester, *Session}, HomeId, EGHHomeAction::Release,
                FString(), Site->Revision, Log.Revision);
            Site = Home->Find(HomeId);
            if (!TestTrue(TEXT("新接管只签约一次，旧角色不能退租"), Site && Site->bCanVisit &&
                Site->Revision == Run->Deed + 1 && Log.Wallet.Balance == Run->Balance - Site->Rent &&
                Log.Revision == Run->Journal + 1)) return true;
            FGHFlightPlan Plan;
            Plan.ToRevision = Site->Revision;
            Plan.Quantity = GH::Transit::Payload(Stock, Log);
            Run->Departure = Before;
            Travel->ServerVisit(Before, HomeId, Plan);
            return false;
        }
        using namespace GH::Inventory;
        const GH::WorkTests::FParticipant Owner{PC->AuthenticatedSlot(), Pawn, Session, Bag};
        auto* Journey = PC->FindComponentByClass<UGHJourney>();
        auto* Market = PC->FindComponentByClass<UGHCommerceComponent>();
        if (!TestTrue(TEXT("经营与生产入口已注册"), Market && Journey)) return true;
        if (Run->Manual.Id && Journey->HasPendingWork()) return false;
        FGHCharacterRecord Saved;
        const auto ReadHome = [&]
        {
            return FGHCharacterRecord::Read.Execute(Host->Seed, Owner.Id, Saved) ? Saved.Assets.Find(HomeId) : nullptr;
        };
        const auto Started = [&]
        {
            const auto& Job = Log.Production.Places[0].Order;
            const auto Pending = Log.PendingGrants();
            return Station->IsOperating() && Job.Id == 1 && Job.Stage == EGHOrder::Running && Job.HomeId == HomeId &&
                Job.DefinitionId == GH::WorkTests::SawPlank && Job.DurationMs > 0 &&
                Job.Consumed(Wood) == 2 && Job.Produced(Plank) == 1 && Stock.Quantity(Wood) == Run->Wood - 2 &&
                Log.Wallet.Balance == Run->Balance && Log.Revision == Run->BeforeWork.Journal + 1 &&
                Stock.Revision == Run->BeforeWork.Inventory + 1 && Stock.Layout.Version == Run->BeforeWork.Layout + 1 &&
                Pending.Orders.Num() == 1 && Pending.Orders[0].Delivery.IsValidIndex(Plank) &&
                Pending.Orders[0].Delivery[Plank] == 1 && Pending.Orders[0].Alternative.IsValidIndex(Wood) &&
                Pending.Orders[0].Alternative[Wood] == 2;
        };
        if (Run->Manual.Id)
        {
            Journey->ServerAct(Run->Dispatch);
            const auto& Job = Log.Production.Places[0].Order;
            TestTrue(TEXT("正式家园代工与手动的投入、产出、工时、交付和退料预留、版本增量一致"),
                Started() && Job.DurationMs == Run->Manual.DurationMs &&
                Job.Inputs == Run->Manual.Inputs && Job.Outputs == Run->Manual.Outputs);
            const auto* Site = ReadHome();
            TestTrue(TEXT("雇佣和代工均已入库"), Site && Site->Farm.bHired && Site->Places.Num() == 1 &&
                Site->Places[0].Order.Stage == EGHOrder::Running && Saved.Bag.Quantity(Wood) == Run->Wood - 2 &&
                Saved.Journal.Wallet.Balance == Run->Balance);
            return true;
        }
        Session->EnterCamp(*Station);
        FGHCommerceRequest Order;
        Order.Action = EGHCommerceAction::Farm;
        Order.FarmAction = EGHFarmAction::BuildField;
        Order.FarmTerms = FGHFarmTerms::Current();
        Order.Assets = FGHAssetVersion(Log, Stock);
        PC->UnPossess();
        PC->Possess(Pawn);
        const FGHActorIntent Current(*Pawn);
        if (!TestTrue(TEXT("同角色同生命重新接管，原报价仍有效"), Current.Resolve(PC) == Pawn &&
            Current.Life == Before.Life && Current.Control != Before.Control &&
            Order.Assets == FGHAssetVersion(Log, Stock))) return true;
        // 沿用同一笔有效报价，每次只替换一个授权条件。
        auto OldLife = Current, OldPawn = Current;
        --OldLife.Life;
        OldPawn.Source = Run->Departure.Source;
        for (const auto& Stale : {Before, OldLife, OldPawn})
        {
            Market->ServerRequest(Stale, 1, Order);
            if (!TestTrue(TEXT("旧控制、旧生命或原星角色不能建田或扣料"), Log.Production.Farm.Empty() &&
                Stock.Chest[GH::Inventory::Soil] == GH::Farm::BuildCost && Order.Assets == FGHAssetVersion(Log, Stock))) return true;
        }
        Market->ServerRequest(Current, 2, Order);
        if (!TestTrue(TEXT("本次接管以同一报价建田，仅结算一次"), Log.Production.Farm.Field.bBuilt &&
            !Stock.Chest[GH::Inventory::Soil] && Stock.Revision == Order.Assets.Inventory + 1 &&
            Log.Revision == Order.Assets.Journal + 1)) return true;
        const auto* Site = ReadHome();
        if (!TestTrue(TEXT("农田及扣料共同入库"), Site && Site->Farm.Field.bBuilt && Site->Chest == Stock.Chest)) return true;

        // 手动和代工均从建田后的同一快照开工。交接会撤销手动计时和占位。
        FGHOfflinePlayer Baseline, Discard;
        Session->ReleasePlayer(Baseline.Session);
        Bag->ReleasePlayer(Baseline.Inventory);
        Owner.Restore(Baseline.Session, Baseline.Inventory);
        Run->Wood = Stock.Quantity(Wood);
        Run->Balance = Log.Wallet.Balance;
        Run->BeforeWork = FGHAssetVersion(Log, Stock);
        const auto Manual = Owner.Request(EGHAction::StartRecipe, 1);
        Journey->ServerAct(Manual);
        Site = ReadHome();
        if (!TestTrue(TEXT("手动开工同步保存工单和扣料"), !Log.Production.Farm.bHired && Started() &&
            Site && Site->Places.Num() == 1 && Site->Places[0].Order.Stage == EGHOrder::Running &&
            Saved.Bag.Quantity(Wood) == Run->Wood - 2)) return true;
        Run->Manual = Log.Production.Places[0].Order;
        Session->ReleasePlayer(Discard.Session);
        Bag->ReleasePlayer(Discard.Inventory);
        Owner.Restore(MoveTemp(Baseline.Session), MoveTemp(Baseline.Inventory));
        const FGHActorIntent Fresh(*Pawn);
        if (!TestTrue(TEXT("恢复相同状态后旧请求不能再绑定工单"), !Journey->BoundSession() &&
            !Manual.Motion.Resolve(PC) && !Journey->DeferWork(Manual) && !Journey->DeferWork(Owner.Request(EGHAction::StartRecipe, 1)) &&
            Fresh.Resolve(PC) == Pawn && Fresh.Life == Current.Life && Log.Camp == Station &&
            !Station->IsOperating() && Stock.Quantity(Wood) == Run->Wood && Log.Wallet.Balance == Run->Balance &&
            Run->BeforeWork == FGHAssetVersion(Log, Stock))) return true;
        Order.FarmAction = EGHFarmAction::Hire;
        Order.Assets = Run->BeforeWork;
        Market->ServerRequest(Fresh, 3, Order);
        Run->Balance -= Order.FarmTerms.HirePrice;
        if (!TestTrue(TEXT("真实雇佣只扣报价，不耗木材，不改变背包布局"), Log.Production.Farm.bHired &&
            Order.FarmTerms.HirePrice > 0 && Log.Wallet.Balance == Run->Balance && Stock.Quantity(Wood) == Run->Wood &&
            Log.Revision == Order.Assets.Journal + 1 && Stock.Revision == Order.Assets.Inventory + 1 &&
            Stock.Layout.Version == Order.Assets.Layout)) return true;
        Run->BeforeWork = FGHAssetVersion(Log, Stock);
        Run->Dispatch = Owner.Request(EGHAction::StartRecipe, 2);
        Journey->ServerAct(Run->Dispatch);
        Journey->ServerAct(Run->Dispatch);
        Site = ReadHome();
        return !TestTrue(TEXT("重放代工请求仍等待原工人，到站前不扣料、不开工"),
            Journey->HasPendingWork(Run->Dispatch.Id) && !Station->IsOperating() && Site &&
            Site->Places.Num() == 1 && !Site->Places[0].Order.Id && Saved.Bag.Quantity(Wood) == Run->Wood &&
            Run->BeforeWork == FGHAssetVersion(Log, Stock) && Stock.Quantity(Wood) == Run->Wood);
    }));
    return true;
}
#endif
