#include "Tests/GHJourneyTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHItemCatalog.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHBridgeTest.h"

namespace GH::JourneyTests
{
    struct FBridgeWorkshop final : FJourneyTest
    {
        Building::FBridgeTest Bridge;
        FGHBagSlot Equipment;
        FGHInventorySnapshot ExpectedBag;
        int32 Planks = 0;
        int32 CampRevision = 0;
        int32 OwnerId = INDEX_NONE;
        const bool bReturn = FParse::Param(FCommandLine::Get(), TEXT("GHWorkshopReturn"));

        explicit FBridgeWorkshop(FAutomationTestBase& InTest) : FJourneyTest(InTest, TEXT("BridgeWorkshop"), 300.)
        {
            bFirst = !FParse::Param(FCommandLine::Get(), TEXT("GHJourneyObserver"));
        }

        bool Advance(AGHPlanetCharacter* Local, UGHJourney* Journey, UGHInventoryComponent* InventoryComponent, double) override
        {
            using namespace GH::Building;
            auto* World = Local->GetWorld();
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game || !Game->Planet().Scene() || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            const auto& Site = Game->Planet().Structures();
            if (!Site.IsReady()) return false;
            const auto& Bag = InventoryComponent->GetSnapshot();
            const auto& Layout = Bag.Layout;
            const auto& State = Journey->State();
            const auto& Workplace = State.Production.Places.Last();
            const auto& Job = Workplace.Order;
            const int32 Wood = Bag.Quantity(Inventory::Wood);
            if (!Layout.Slots.IsValidIndex(Pack::BackSlot)) return false;
            const auto& Worn = Layout.Slots[Pack::BackSlot];
            // 库存与会话挂在控制器上。独立客户端只应能看到自己的控制器。
            for (auto* PC : TActorRange<APlayerController>(World))
                if (PC != InventoryComponent->GetOwner()) return Fail(TEXT("远端玩家控制器对本机可见"));
            if (!Step && !bReturn)
            {
                InitialWood = Wood;
                Planks = Bag.Quantity(Inventory::Plank);
                if (!bFirst)
                {
                    if (Worn.Item() != Pack::EEntry::Pack || Worn.Count != 1 || !Worn.InstanceId)
                        return Fail(TEXT("观察者缺少初始背包实例"));
                    ExpectedBag = Bag;
                }
                return Send(*Journey, Action::Open, 1);
            }
            if (!IsValid(State.Camp)) return false;

            if (!bFirst)
            {
                if (Workplace.Station || Job.Id || Job.Stage != EGHOrder::Idle || Layout.BonusSlots() ||
                    !FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&ExpectedBag, &Bag, 0))
                    return Fail(TEXT("观察者的私人库存或工单不符"));
                AGHPlanetCharacter* Peer = nullptr;
                for (auto* Actor : TActorRange<AGHPlanetCharacter>(World))
                    if (Actor->GetLocalRole() == ROLE_SimulatedProxy && Actor->GetPlayerState()) Peer = Actor;
                if (!Peer) return false;
                if (Peer->FindComponentByClass<UGHInventoryComponent>() || Peer->FindComponentByClass<UGHPlayerSession>() ||
                    Peer->GetPlayerState()->FindComponentByClass<UGHInventoryComponent>() ||
                    Peer->GetPlayerState()->FindComponentByClass<UGHPlayerSession>())
                    return Fail(TEXT("远端角色暴露了库存或个人日志"));
                const int32 Id = Peer->GetPlayerState()->GetPlayerId();
                if (Step == 1)
                {
                    if (Site.Revision() != 2 || !FBridgeTest::Matches(*Game)) return false;
                    for (auto* Mill : TActorRange<AGHFieldStation>(World))
                    {
                        if (Mill->FacilityId != 8001 || !Mill->HasSupport()) continue;
                        OwnerId = Id;
                        UE_LOG(LogTemp, Display, TEXT("NetworkBridgeWorkshop joined floor=%d wood=%d pack=%llu"),
                            Mill->FloorId, Wood, Worn.InstanceId);
                        // 只有在看到完整桥和工厂后才采木，公共资源变化通知建造者开工。
                        Inventory::FAmounts Change{};
                        Change[Inventory::Wood] = 1;
                        if (ExpectedBag.PlanMaterials(Change) != Inventory::EChange::Success)
                            return Fail(TEXT("观察者无法试算采木"));
                        return Send(*Journey, Action::Harvest, 2);
                    }
                    return false;
                }
                if (Id == OwnerId || !(Peer->Hands().Appearance() & 0x100)) return false;
            }
            else if (!bReturn)
            {
                switch (Step)
                {
                case 1:
                {
                    const auto Status = Bridge.Build(*Local, *Game);
                    if (Status == EPlacement::Pending) return false;
                    if (Status != EPlacement::Ready) return Fail(TEXT("桥墩、跨梁或建造回执异常"));
                    if (Bag.Revision < Local->Construction().GetBuildReply().InventoryRevision) return false;
                    ++Step;
                    return false;
                }
                case 2: return PlaceFloor(*Local);
                case 3:
                {
                    const auto& Reply = Local->Construction().GetBuildReply();
                    if (Reply.Operation != BuildOperation || Bag.Revision < Reply.InventoryRevision) return false;
                    if (Reply.Result != EPlacement::Ready || Reply.Revision != 2) return Fail(TEXT("施工台面失败"));
                    if (Site.Revision() < 2) return false;
                    if (!FBridgeTest::Matches(*Game) || Site.Pieces().Num() != FBridgeTest::Count + 7 ||
                        Bag.StockCount(1, EGHShape::Rod2) != Stock::Capacity - 7 || Wood != InitialWood)
                        return Fail(TEXT("桥、台面或建材扣减异常"));
                    return Wait(*Journey, Journey->SendDefinition(Action::BuildMill, 8001), 4);
                }
                case 4:
                    if (!IsValid(Workplace.Station) || !Workplace.Station->HasSupport()) return false;
                    if (Workplace.Station->FacilityId != 8001 || Wood != InitialWood - 4) return Fail(TEXT("建厂费用异常"));
                    CampRevision = State.Camp->Revision;
                    UE_LOG(LogTemp, Display, TEXT("NetworkBridgeWorkshop ready floor=%d wood=%d"), Workplace.Station->FloorId, Wood);
                    ++Step;
                    return false;
                case 5:
                    if (State.Camp->Revision <= CampRevision) return false;
                    return Wait(*Journey, Journey->SendDefinition(Action::StartRecipe, 2001), 6);
                case 6:
                    if (Site.Revision() < 3 || IsValid(Workplace.Station) || Job.Stage != EGHOrder::Refund) return false;
                    if (Job.DefinitionId != 2001 || Job.FacilityId != 8001 || Job.Consumed(Inventory::Wood) != 2 ||
                        Wood != InitialWood - 6 || Bag.Quantity(Inventory::Plank) != Planks)
                        return Fail(TEXT("失厂后未保留原料或提前结算"));
                    return Send(*Journey, Action::Collect, 7);
                case 7: return Resend(*Journey, Journey->LastRequest(), 8, EExpect::Replay);
                case 8:
                    if (Job.Stage != EGHOrder::Collected || Wood != InitialWood - 4 || Bag.Quantity(Inventory::Plank) != Planks ||
                        Bag.Revision != Original.Inventory || Layout.Version != Original.Layout || State.Revision != Original.Revision)
                        return Fail(TEXT("退料或同号重放改变结算结果"));
                    if (!Local->Actions().Allows(EGHMotion::Equip)) return false;
                    for (int32 I = 0; I < Layout.Slots.Num(); ++I)
                    {
                        const auto& Slot = Layout.Slots[I];
                        if (!Layout.IsBagSlot(I) || !Slot.InstanceId || Slot.Count != 1) continue;
                        const auto* ItemDef = Pack::FindItem(Slot.Item());
                        if (!ItemDef || !ItemDef->ExtraSlots) continue;
                        Equipment = Slot;
                        return Wait(*Journey, Journey->SendEquipment(I), 9);
                    }
                    return Fail(TEXT("找不到扩容背包"));
                }
                if (Equipment != Worn || Wood != InitialWood - 4 || Bag.Quantity(Inventory::Plank) != Planks)
                    return Fail(TEXT("换装实例或退料结果错误"));
            }

            if (Site.Revision() != 3 || !FBridgeTest::Matches(*Game) || IsValid(Workplace.Station)) return false;
            for (auto* Station : TActorRange<AGHFieldStation>(World))
                if (Station->FloorId) return false;
            if (bFirst && (Job.Stage != EGHOrder::Collected || Job.DefinitionId != 2001 || !Layout.BonusSlots() ||
                !(Local->Hands().Appearance() & 0x100))) return false;
            if (bReturn)
            {
                // 营地已恢复。首次打开必须走新连接裁决，再发同号只能重放，均不得写入权益。
                if (!Step)
                {
                    ExpectedBag = Bag;
                    return Send(*Journey, Action::Open, 1);
                }
                const auto& Reply = Journey->Last();
                if (Request.Id != 1 || Request.Action != Action::Open || Request.Journal != State.Revision ||
                    Reply.Revision != State.Revision || Reply.Inventory != Bag.Revision || Reply.Layout != Layout.Version ||
                    !FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&ExpectedBag, &Bag, 0))
                    return Fail(TEXT("重连请求窗口或恢复的权益错误"));
                if (Step == 1) return Resend(*Journey, Request, 2, EExpect::Replay);
            }
            int32 Fixed = 0;
            for (const auto& Part : Site.Pieces()) Fixed += int32(Part.Fixed());
            UE_LOG(LogTemp, Display, TEXT("NetworkBridgeWorkshop OK role=%s player=%d build=3 wood=%d order=%d pack=%llu layout=%d inventory=%d terrain=%d seed=%u surface=%08x fixed=%d"),
                bReturn ? TEXT("return") : bFirst ? TEXT("owner") : TEXT("observer"), Local->GetPlayerState()->GetPlayerId(),
                Wood, Job.Id, Worn.InstanceId, Layout.Version, Bag.Revision, Game->Planet().Revision(),
                Game->GetChart().Generation.TerrainSeed, Game->Planet().Scene()->PlateauCRC(), Fixed);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBridgeWorkshopNetworkTest, "GalaxyHaven.Network.BridgeWorkshop",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBridgeWorkshopNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::JourneyTests::FBridgeWorkshop>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
