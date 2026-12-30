#include "Data/GHOfferCatalog.h"
#include "Economy/GHTradePlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHCampTest.h"
#include "Tests/GHPoseReady.h"
#include "Widgets/SViewport.h"

namespace GH::CatalogTests
{
    using A = EGHAction;
    using R = EGHResult;
    using namespace GH::Inventory;

    struct FRun
    {
        FAutomationTestBase& Test;
        bool bReject;
        const bool bObserver = FParse::Param(FCommandLine::Get(), TEXT("GHJourneyObserver"));
        const double Started = FPlatformTime::Seconds();
        int32 Step = 0;
        int32 Pending = 0;
        int32 ExpectedId = 0;
        R Expected = R::Success;
        FGHJourneyRequest Invalid;
        FGHInventorySnapshot Before;
        FGHJournal Original;
        PoseTests::FReadyPair Pair;
        bool bSawProduction = false;
        int32 PageTurns = 0;

        FRun(FAutomationTestBase& InTest, bool InReject) : Test(InTest), bReject(InReject) {}

        bool Fail(const TCHAR* Why)
        {
            Test.AddError(FString::Printf(TEXT("营地目录 第 %d 步 请求 %d 条目 %d %s"), Step, Pending, ExpectedId, Why));
            return true;
        }

        bool Wait(int32 Request, int32 Definition = 0, R Result = R::Success)
        {
            if (!Request) return Fail(TEXT("未提交操作"));
            Pending = Request;
            ExpectedId = Definition;
            Expected = Result;
            ++Step;
            return false;
        }

        bool Click(UGHJourney& Session, A Op, int32 Id, R Result = R::Success)
        {
            auto View = FSlateApplication::Get().GetGameViewport();
            const int32 LastId = Session.LastRequest().Id;
            if (!View) return false;
            if (!Camp::ClickDefinition(View.ToSharedRef(), Op, Id))
            {
                if (Id == 1091 && Camp::NextTradePage(View.ToSharedRef())) ++PageTurns;
                return false;
            }
            if (Id == 1091)
                UE_LOG(LogTemp, Display, TEXT("Catalog pagination pagesTurned=%d"), PageTurns);
            const auto& Request = Session.LastRequest();
            if (Request.Id != LastId + 1 || Request.Action != Op || Request.DefinitionId != Id) return Fail(TEXT("按钮未提交对应定义"));
            return Wait(Request.Id, Id, Result);
        }

        bool Reject(UGHJourney& Session, const FGHInventorySnapshot& Bag, const FGHOffers& Catalog)
        {
            const auto& J = Session.State();
            const auto& Workplace = J.Production.Places.Last();
            if (Step == 1)
            {
                const auto LastId = Session.LastRequest().Id;
                for (const auto Action : {A::Accept, A::Learn, A::Dash, A::Trade, A::BuildMill, A::StartRecipe, A::CraftRecipe})
                    if (Session.Send(Action) || Session.SendDefinition(Action, 0) || Session.LastRequest().Id != LastId)
                        return Fail(TEXT("缺少目录编号时不应发起请求"));
                if (Session.SendDefinition(A::Trade, 2091) || Session.SendDefinition(A::BuildMill, 1091) ||
                    Session.SendDefinition(A::StartRecipe, 8001) || Session.LastRequest().Id != LastId)
                    return Fail(TEXT("客户端接受了其他目录中的编号"));
                if (!Catalog.Shops.Find(1012) || Session.SendDefinition(A::Trade, 1012) || Session.LastRequest().Id != LastId)
                    return Fail(TEXT("家园应收到异星收购信息，但不可发起交易"));
                Before = Bag;
                Original = J;
                Invalid = Session.LastRequest();
                Invalid.Action = A::Trade;
                Invalid.Journal = J.Revision;
                Invalid.CatalogVersion = Catalog.Shops.Version;
                Invalid.PriceVersion = Offers::QuoteVersion(A::Trade, Session.GetWorld());
            }
            if (!FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Bag, 0) ||
                Original.Wallet.Balance != J.Wallet.Balance || Original.Revision != J.Revision ||
                Workplace.Order.Stage != EGHOrder::Idle || Workplace.Order.Id) return Fail(TEXT("拒绝后库存、钱包或工单发生变化"));

            // 同一个请求号连续更换定义，必须先命中冲突检查，不能用新报价重新执行。
            auto Request = Invalid;
            Request.Id += Step == 2 ? 1 : Step;
            Request.DefinitionId = 1091;
            R Denial = R::Invalid;
            switch (Step)
            {
            case 1: Request.DefinitionId = MAX_int32; break;
            case 2: break;
            case 3: Request.DefinitionId = 2091; break;
            case 4: Request.CatalogVersion = Catalog.Recipes.Version; Denial = R::Stale; break;
            case 5: --Request.PriceVersion; Denial = R::Stale; break;
            case 6: case 7:
                Request.Action = Step == 6 ? A::CraftRecipe : A::StartRecipe;
                Request.CatalogVersion = Catalog.Recipes.Version;
                if (Step == 6) Request.DefinitionId = 0;
                break;
            case 8: Request.DefinitionId = 0; break;
            case 9: Request.DefinitionId = 1002; --Request.Inventory; Denial = R::Stale; break;
            case 10: Request.DefinitionId = 1002; --Request.Layout; Denial = R::Stale; break;
            case 11:
                Request.Action = A(11); // 未分配的命令编号。
                Request.DefinitionId = Request.CatalogVersion = 0;
                Request.PriceVersion = 0;
                break;
            case 12: Request.DefinitionId = 1012; break; // 绕过客户端，按有效目录和报价提交异星收购。
            default:
                UE_LOG(LogTemp, Display, TEXT("NetworkCatalogReject OK driver=%d rejected=12 shops=%d recipes=%d facilities=%d"),
                    !bObserver, Catalog.Shops.Version, Catalog.Recipes.Version, Catalog.Facilities.Version);
                return true;
            }
            Session.ServerAct(Request);
            return Wait(Request.Id, Request.DefinitionId, Denial);
        }

        bool Tick()
        {
            const auto* BuyMetalPrice = GH::Debug::Find(TEXT("Economy.BuyMetalPrice"));
            const auto* OrderPlanks = GH::Debug::Find(TEXT("Crafting.OrderPlanks"));
            if (!BuyMetalPrice || !OrderPlanks) return Fail(TEXT("未找到测试所需的报价参数"));
            if (FPlatformTime::Seconds() - Started > 85.) return Fail(TEXT("等待同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            if (!Pawn || !Inventory || !Session || !State || World->GetNetMode() != NM_Client) return false;
            const auto& Bag = Inventory->GetSnapshot();
            const auto& J = Session->State();
            const auto& Workplace = J.Production.Places.Last();
            const auto& Catalog = State->Catalogs().Offers();
            if (!Catalog.Shops.Version || !Catalog.Recipes.Version || !Catalog.Facilities.Version ||
                !Bag.Revision || !Bag.Layout.Version) return false;
            if (Pending)
            {
                const auto& Reply = Session->Last();
                if (Reply.Id != Pending || Reply.DefinitionId != ExpectedId) return false;
                if (Reply.bReplay || Reply.Result != Expected)
                    return Fail(*FString::Printf(TEXT("期望 %d 实际 %d 重放 %d"), int32(Expected), int32(Reply.Result), Reply.bReplay));
                if (J.Revision < Reply.Revision || Bag.Revision < Reply.Inventory ||
                    Bag.Layout.Version < Reply.Layout) return false;
                Pending = 0;
            }
            if (!Step)
            {
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                bool bPeer = false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                    if (Other->GetLocalRole() == ROLE_SimulatedProxy)
                        bPeer = Pair.Ready(*Pawn, *Other, !bObserver);
                if (!bPeer) return false;
                const auto Price = GH::Economy::Price(Catalog.Shops.Find(1091), World);
                const auto* Added = Catalog.Recipes.Find(2091);
                if (!Price || Price->Coins != -7 || Price->Item != Plank || Price->Quantity != 1 ||
                    !Added || Added->DurationMs.Get(World) != 2000 || !Catalog.Facilities.Find(8001))
                    return Fail(TEXT("没有收到服务端独有的商品和配方"));
                if (Catalog.Shops.Find(2091) || Catalog.Recipes.Find(1091) || Catalog.Facilities.Find(2091) ||
                    Catalog.Shops.Version == Catalog.Recipes.Version)
                    return Fail(TEXT("测试商品、配方与设施未独立发布"));
                if (!bReject)
                {
                    // 无调试权限的客户端仍应看到 CSV 基线。
                    const auto MetalPrice = GH::Economy::Price(Catalog.Shops.Find(1004), World);
                    const auto* Basic = Catalog.Recipes.Find(2001);
                    if (!MetalPrice || MetalPrice->Coins != -GH::Debug::Read(nullptr, BuyMetalPrice->Id) ||
                        !Basic || Basic->Quantity.Get(World) != GH::Debug::Read(nullptr, OrderPlanks->Id))
                        return Fail(TEXT("客户端未采用 CSV 业务基线"));
                }
                InitialWood = Bag.Quantity(Wood);
                return Wait(Session->Send(A::Open));
            }
            if (!IsValid(J.Camp)) return false;
            if (bReject) return Reject(*Session, Bag, Catalog);
            if (Step == 1)
            {
                auto& Slate = FSlateApplication::Get();
                const FKeyEvent Key(EKeys::J, FModifierKeysState(), 0, false, 0, 0);
                Slate.ProcessKeyDownEvent(Key);
                Slate.ProcessKeyUpEvent(Key);
                ++Step;
                return false;
            }
            if (bObserver)
            {
                bSawProduction |= J.Camp->IsOperating();
                if (Step == 2) return Click(*Session, A::Trade, 1091, R::Funds);
                if (!bSawProduction || J.Camp->IsOperating()) return false;
                if (J.Wallet.Balance || Workplace.Order.Id || Bag.Quantity(Plank) || Bag.Quantity(Wood) != InitialWood)
                    return Fail(TEXT("其他玩家的交易影响了观察者"));
            }
            else
            {
                switch (Step)
                {
                case 2: return Wait(Session->Send(A::Mine));
                case 3: return Click(*Session, A::Trade, 1001);
                case 4:
                    if (J.Wallet.Balance != 20 || Bag.Quantity(Metal) != 1) return Fail(TEXT("原有交易不等价"));
                    return Click(*Session, A::Trade, 1091);
                case 5:
                    if (J.Wallet.Balance != 13 || Bag.Quantity(Plank) != 1) return Fail(TEXT("新增商品扣费或入包错误"));
                    return Click(*Session, A::StartRecipe, 2091);
                case 6:
                    if (Workplace.Order.DefinitionId != 2091 || Workplace.Order.DurationMs != 2000 || Workplace.Order.Consumed(Wood) != 3 ||
                        Workplace.Order.Produced(Plank) != 2 || InitialWood != 4 || Bag.Quantity(Wood) != 1)
                        return Fail(TEXT("批量配方未按定义扣料或封存产量"));
                    if (Workplace.Order.Stage != EGHOrder::Ready) return false;
                    return Wait(Session->Send(A::Collect));
                case 7: return Wait(Session->Send(A::Collect), 0, R::NotReady);
                default:
                    if (Workplace.Order.Stage != EGHOrder::Collected || Bag.Quantity(Plank) != 3 || J.Wallet.Balance != 13)
                        return Fail(TEXT("成品丢失或重复领取"));
                }
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkCatalog OK driver=%d balance=%lld planks=%d shops=%d recipes=%d facilities=%d"),
                !bObserver, J.Wallet.Balance, Bag.Quantity(Plank),
                Catalog.Shops.Version, Catalog.Recipes.Version, Catalog.Facilities.Version);
            return true;
        }

        int32 InitialWood = 0;
    };
}

#define GH_CATALOG_TEST(Name, Reject) \
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGH##Name##NetworkTest, "GalaxyHaven.Network." #Name, \
        EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter) \
    bool FGH##Name##NetworkTest::RunTest(const FString&) \
    { \
        const auto Run = MakeShared<GH::CatalogTests::FRun>(*this, Reject); \
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); })); \
        return true; \
    }

GH_CATALOG_TEST(Catalog, false)
GH_CATALOG_TEST(CatalogReject, true)
#undef GH_CATALOG_TEST
#endif
