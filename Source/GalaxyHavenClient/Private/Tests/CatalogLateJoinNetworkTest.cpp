#include "Data/GHOfferCatalog.h"
#include "Economy/GHTradePlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

namespace GH::CatalogLateJoin
{
    using A = EGHAction;
    using R = EGHResult;
    using P = EGHParam;
    enum class EStep { Open, Begin, Tune, TuneRecipe, RejectRecipe, TuneFacility, Sync, WaitPeer, FirstPickup, Restock, Mine, Sell, Buy, SecondOrder,
                       Full, Expand, SecondPickup, OldPrice, NewPrice };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        EStep Step = EStep::Open;
        double Started = FPlatformTime::Seconds();
        int32 Pending = 0, Edit = 0, InitialWood = 0, InitialPlanks = 0;
        FGHJourneyRequest Purchase;

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("CatalogLateJoin 阶段=%d 请求=%d %s"), int32(Step), Pending, Reason));
            return true;
        }

        bool Tick()
        {
            const auto* BuyMetalPrice = GH::Debug::Find(TEXT("Economy.BuyMetalPrice"));
            const auto* OrderWood = GH::Debug::Find(TEXT("Crafting.OrderWood"));
            const auto* OrderPlanks = GH::Debug::Find(TEXT("Crafting.OrderPlanks"));
            const auto* MillWoodKey = GH::Debug::Find(TEXT("Crafting.MillWood"));
            if (!BuyMetalPrice || !OrderWood || !OrderPlanks || !MillWoodKey) return Fail(TEXT("未找到测试所需的报价参数"));
            if (FPlatformTime::Seconds() - Started > 120.) return Fail(TEXT("等待同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!Pawn || !Game || !Game->Planet().Scene() || !Game->Planet().Scene()->IsReady()) return false;
            auto* Service = PC->FindComponentByClass<UGHDebugComponent>();
            auto* Session = PC->FindComponentByClass<UGHJourney>();
            const auto* Stock = PC->FindComponentByClass<UGHInventoryComponent>();
            if (!Service || !Service->SessionId() || !Session || !Stock || !Stock->GetSnapshot().Revision) return false;
            const auto& Catalog = Game->Catalogs().Offers();
            if (!Catalog.Shops.Version || !Catalog.Recipes.Version || !Catalog.Facilities.Version) return false;
            if (!Catalog.Shops.Find(1091) || !Catalog.Recipes.Find(2091)) return Fail(TEXT("未收到专服附加目录"));
            const auto& J = Session->State();
            const auto& Workplace = J.Production.Places.Last();
            const auto& Reply = Session->Last();
            const auto& Bag = Stock->GetSnapshot();
            const bool bWriter = Service->CanWrite();
            constexpr int32 RecipeId = 2001;
            constexpr int32 MetalId = 1004;
            const auto Price = GH::Economy::Price(Catalog.Shops.Find(MetalId), World);
            const auto* Recipe = Offers::ResolveDefinition(A::StartRecipe, RecipeId, World);
            const auto* Mill = Offers::ResolveDefinition(A::BuildMill, 8001, World);
            if (!Price || !Recipe || !Mill || Mill->Inputs.Num() != 1 || Mill->Inputs[0].Item != Inventory::Wood)
                return Fail(TEXT("缺失基础价格、配方或设施费用"));
            const int32 MillWood = Mill->Inputs[0].Quantity.Get(World);
            const auto QuotesMatch = [World](int32 Trade, int32 Work, int32 Build)
            {
                return Offers::QuoteVersion(A::Trade, World) == Offers::RulesVersion + Trade &&
                    Offers::QuoteVersion(A::StartRecipe, World) == Offers::RulesVersion + Work &&
                    Offers::QuoteVersion(A::BuildMill, World) == Offers::RulesVersion + Build;
            };

            if (Step == EStep::Open)
            {
                FString Instance;
                FParse::Value(FCommandLine::Get(), TEXT("GHDebugInstance="), Instance);
                if (bWriter != (Instance == TEXT("Client1"))) return Fail(TEXT("调参授权错误"));
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (bWriter && (Price->Coins != -15 || Recipe->Quantity.Get(World) != 1 ||
                    MillWood != 4 || !QuotesMatch(0, 0, 0)))
                    return Fail(TEXT("调参前的价格、配方或设施费用错误"));
                InitialWood = Bag.Quantity(Inventory::Wood);
                InitialPlanks = Bag.Quantity(Inventory::Plank);
                Pending = Session->Send(A::Open);
                Step = bWriter ? EStep::Begin : EStep::Sync;
                return false;
            }
            if (Pending)
            {
                if (Reply.Id != Pending) return false;
                const auto Expected = Step == EStep::OldPrice ? R::Stale : Step == EStep::NewPrice ? R::Funds :
                    Step == EStep::Full ? R::NoRoom : R::Success;
                if (Reply.Result != Expected || Reply.bReplay)
                    return Fail(*FString::Printf(TEXT("预期裁决=%d 实际=%d"), int32(Expected), int32(Reply.Result)));
                if (J.Revision < Reply.Revision || Bag.Revision < Reply.Inventory || Bag.Layout.Version < Reply.Layout)
                    return false;
                Pending = 0;
            }
            if (!IsValid(J.Camp)) return false;
            if (Step == EStep::Begin)
            {
                Pending = Session->SendDefinition(A::StartRecipe, RecipeId);
                Step = EStep::Tune;
                return false;
            }
            if (Step == EStep::Tune)
            {
                if (Workplace.Order.Stage != EGHOrder::Running || Workplace.Order.Id != 1 || Workplace.Order.DefinitionId != RecipeId || Workplace.Order.Produced(Inventory::Plank) != 1)
                    return Fail(TEXT("旧工单未按开工时配方锁定"));
                Edit = Service->Submit({{BuyMetalPrice->Id,18}});
                if (!Edit) return Fail(TEXT("调参提交失败"));
                Step = EStep::TuneRecipe;
                return false;
            }
            if (Step == EStep::TuneRecipe)
            {
                if (Service->Last().Request != Edit) return false;
                if (Service->Last().Status != TEXT("Applied")) return Fail(*Service->Last().Status);
                if (!Catalog.Shops.Revision) return false;
                if (Price->Coins != -18 || Recipe->Quantity.Get(World) != 1 || MillWood != 4 || !QuotesMatch(1, 0, 0))
                    return Fail(TEXT("商品调价影响了配方或设施"));
                Edit = Service->Submit({{OrderWood->Id,3},{OrderPlanks->Id,5}});
                if (!Edit) return Fail(TEXT("超限配方提交失败"));
                Step = EStep::RejectRecipe;
                return false;
            }
            if (Step == EStep::RejectRecipe)
            {
                const auto& Refusal = Service->Last();
                if (Refusal.Request != Edit) return false;
                if (Refusal.Status != TEXT("Invalid") || !Refusal.Detail.Contains(TEXT("Recipes.Quantity")) ||
                    Refusal.Revision != 0 || Catalog.Recipes.Revision != 0 || Recipe->Quantity.Get(World) != 1)
                    return Fail(TEXT("超限配方未整批拒绝或影响了旧报价"));
                // 四木制三板时购料花 16，转售得 15。只提高产量会被收支校验拒绝。
                Edit = Service->Submit({{OrderWood->Id,4},{OrderPlanks->Id,3}});
                if (!Edit) return Fail(TEXT("配方调参提交失败"));
                Step = EStep::TuneFacility;
                return false;
            }
            if ((Step == EStep::TuneFacility || Step == EStep::Sync) && bWriter)
            {
                if (Service->Last().Request != Edit) return false;
                if (Service->Last().Status != TEXT("Applied")) return Fail(*Service->Last().Status);
            }
            const auto* Store = Service->Tuning();
            if (!Store || !Store->Revision(BuyMetalPrice->Id) || !Store->Revision(OrderPlanks->Id)) return false;
            // 调参回执与公开目录分别复制。等到两者都到达，再核对显示值和提交版本。
            if (Catalog.Shops.Revision != Store->Revision(BuyMetalPrice->Id) ||
                Catalog.Recipes.Revision != Store->Revision(OrderPlanks->Id)) return false;
            if (Step == EStep::TuneFacility)
            {
                if (Price->Coins != -18 || Recipe->Quantity.Get(World) != 3 || MillWood != 4 ||
                    Store->Revision(MillWoodKey->Id) || !QuotesMatch(1, 1, 0))
                    return Fail(TEXT("配方调参不应改变设施用料或报价版本"));
                Edit = Service->Submit({{MillWoodKey->Id,3}});
                if (!Edit) return Fail(TEXT("设施调参提交失败"));
                Step = EStep::Sync;
                return false;
            }
            if (!Store->Revision(MillWoodKey->Id) || Catalog.Facilities.Revision != Store->Revision(MillWoodKey->Id)) return false;
            if (Price->Coins != -18 || Recipe->Quantity.Get(World) != 3 || MillWood != 3 || !QuotesMatch(1, 1, 1))
                return Fail(TEXT("商品、配方或设施未独立同步数值和报价版本"));

            if (!bWriter)
            {
                if (Workplace.Order.Stage != EGHOrder::Idle || Workplace.Order.Id || Workplace.Order.DefinitionId || Workplace.Order.Produced(Inventory::Plank) || J.Wallet.Balance ||
                    J.Quest.Get(5001).Stage != EGHQuest::Available || J.Loot.Pending || Bag.Quantity(Inventory::Wood) != InitialWood ||
                    Bag.Quantity(Inventory::Plank) != InitialPlanks || Bag.Quantity(Inventory::Metal))
                    return Fail(TEXT("晚加入者收到他人进度或拒绝时库存变化"));
                if (Step == EStep::Sync)
                {
                    Purchase.Motion.Capture(*Pawn);
                    Purchase.Action = A::Trade;
                    Purchase.Id = Session->LastRequest().Id + 1;
                    Purchase.Journal = J.Revision;
                    Purchase.Inventory = Bag.Revision;
                    Purchase.Layout = Bag.Layout.Version;
                    Purchase.CatalogVersion = Catalog.Shops.Version;
                    Purchase.DefinitionId = MetalId;
                    Purchase.PriceVersion = Offers::RulesVersion;
                    Pending = Purchase.Id;
                    Session->ServerAct(Purchase);
                    Step = EStep::OldPrice;
                    return false;
                }
                if (Purchase.Journal != J.Revision || Purchase.Inventory != Bag.Revision || Purchase.Layout != Bag.Layout.Version)
                    return Fail(TEXT("拒绝交易修改了个人版本"));
                if (Step == EStep::OldPrice)
                {
                    // 除请求编号外只更新报价版本。新报价应通过版本检查，再因余额不足拒绝。
                    Pending = ++Purchase.Id;
                    Purchase.PriceVersion = Offers::QuoteVersion(A::Trade, World);
                    Session->ServerAct(Purchase);
                    Step = EStep::NewPrice;
                    return false;
                }
            }
            else
            {
                if (Step == EStep::Sync)
                {
                    UE_LOG(LogTemp, Display, TEXT("NetworkCatalogLateJoin ready"));
                    Step = EStep::WaitPeer;
                }
                // 第二单开工时恰好能装下。加工期间交易买入一块木板，让实际领取空间不足。
                if (Step == EStep::Restock)
                {
                    if (Bag.Quantity(Inventory::Wood) != InitialWood - 1) return Fail(TEXT("补采木材数量错误"));
                    Pending = Session->SendDefinition(A::StartRecipe, RecipeId);
                    Step = EStep::Mine;
                    return false;
                }
                if (Step == EStep::Mine)
                {
                    if (Workplace.Order.Id != 2 || Bag.MaterialLimit != 4 || Bag.Quantity(Inventory::Plank) != InitialPlanks + 1)
                        return Fail(TEXT("第二单开工时库存错误"));
                    Pending = Session->Send(A::Mine);
                    Step = EStep::Sell;
                    return false;
                }
                if (Step == EStep::Sell)
                {
                    Pending = Session->SendDefinition(A::Trade, 1001);
                    if (!Pending) return Fail(TEXT("未能提交卖出金属请求"));
                    Step = EStep::Buy;
                    return false;
                }
                if (Step == EStep::Buy)
                {
                    Pending = Session->SendDefinition(A::Trade, 1091);
                    if (!Pending) return Fail(TEXT("未能提交买入木板请求"));
                    Step = EStep::SecondOrder;
                    return false;
                }
                if (Step == EStep::WaitPeer || Step == EStep::SecondOrder)
                {
                    const int32 Order = Step == EStep::WaitPeer ? 1 : 2;
                    if (Workplace.Order.Id != Order || Workplace.Order.Produced(Inventory::Plank) != (Order == 1 ? 1 : 3) || Workplace.Order.DefinitionId != RecipeId)
                        return Fail(TEXT("新旧工单产量或编号错误"));
                    if (Game->PlayerArray.Num() < 2 || Workplace.Order.Stage != EGHOrder::Ready) return false;
                    Pending = Session->Send(A::Collect);
                    Step = Order == 1 ? EStep::FirstPickup : EStep::Full;
                    return false;
                }
                if (Step == EStep::Full)
                {
                    const auto& Request = Session->LastRequest();
                    if (Workplace.Order.Stage != EGHOrder::Ready || Workplace.Order.Id != 2 || Workplace.Order.Produced(Inventory::Plank) != 3 ||
                        Bag.Quantity(Inventory::Plank) != InitialPlanks + 2 || Request.Inventory != Bag.Revision ||
                        Request.Layout != Bag.Layout.Version || Request.Journal != J.Revision)
                        return Fail(TEXT("满包拒绝后工单或物品变化"));
                    Edit = Service->Submit({{P::MaterialLimit,5}});
                    if (!Edit) return Fail(TEXT("扩容调参提交失败"));
                    Step = EStep::Expand;
                    return false;
                }
                if (Step == EStep::Expand)
                {
                    if (Service->Last().Request != Edit) return false;
                    if (Service->Last().Status != TEXT("Applied")) return Fail(*Service->Last().Status);
                    if (Bag.MaterialLimit != 5) return false;
                    Pending = Session->Send(A::Collect);
                    Step = EStep::SecondPickup;
                    return false;
                }
                const bool bFirst = Step == EStep::FirstPickup;
                if (Workplace.Order.Stage != EGHOrder::Collected || Bag.Quantity(Inventory::Plank) != InitialPlanks + (bFirst ? 1 : 5) ||
                    Bag.Quantity(Inventory::Wood) != InitialWood - (bFirst ? 2 : 5))
                    return Fail(TEXT("领取数量或开工扣料错误"));
                if (bFirst)
                {
                    Pending = Session->Send(A::Harvest);
                    Step = EStep::Restock;
                    return false;
                }
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkCatalogLateJoin OK writer=%d price=18 planks=%d order=%d"),
                bWriter, Bag.Quantity(Inventory::Plank), Workplace.Order.Id);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCatalogLateJoinTest,"GalaxyHaven.Network.CatalogLateJoin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHCatalogLateJoinTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::CatalogLateJoin::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
