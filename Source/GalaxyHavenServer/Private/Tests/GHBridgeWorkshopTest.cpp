#include "Galaxy/GHGalaxyGameState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockMaterial.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Tests/AutomationCommon.h"

namespace GH::BridgeWorkshop
{
    using namespace GH::Inventory;
    using namespace GH::Building;

    struct FPlayer
    {
        UGHPlayerSession* Session;
        UGHInventoryComponent* Inventory;
        const FGHInventorySnapshot& Bag() const { return Inventory->GetSnapshot(); }
        const FGHJournal& Journal() const { return Session->State(); }
        uint64 PackId() const
        {
            const auto& Slots = Bag().Layout.Slots;
            if (!Slots.IsValidIndex(GH::Pack::BackSlot)) return 0;
            const auto& Worn = Slots[GH::Pack::BackSlot];
            return Worn.Count == 1 ? Worn.InstanceId : 0;
        }
    };

    static bool SameBag(const FGHInventorySnapshot& A, const FGHInventorySnapshot& B)
    {
        return FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&A, &B, 0);
    }

    // 只对照玩家权益。角色、连接、请求序号和回执都会随重连更换。
    struct FAccount
    {
        FGHInventorySnapshot Bag;
        FGHJournal Journal;
        FGHAmmunition Ammo;
        bool bChest = false;

        void Save(const FPlayer& Player)
        {
            Bag = Player.Bag();
            Journal = Player.Journal();
            Ammo = Player.Inventory->Ammunition();
            bChest = Player.Inventory->HasChest();
        }

        bool Matches(const FPlayer& Player) const
        {
            const auto& Current = Player.Inventory->Ammunition();
            return SameBag(Bag, Player.Bag()) &&
                FGHJournal::StaticStruct()->CompareScriptStruct(&Journal, &Player.Journal(), 0) &&
                Ammo.Arrows == Current.Arrows && Ammo.Reserve == Current.Reserve &&
                Ammo.Spent == Current.Spent && bChest == Player.Inventory->HasChest();
        }

        bool ChangeWood(int32 Count)
        {
            FAmounts Change{};
            Change[Wood] = Count;
            return Bag.PlanMaterials(Change) == EChange::Success;
        }

        // 按实际桥件逐根核账，追加台面时不得重扣桥料。
        bool Construction(const TArray<FPiece>& Parts, int32 From)
        {
            for (int32 I = From; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                if (!P.Fixed() || !P.Intact() || (From && (P.Spec.Material != Block::Wood ||
                    P.Spec.Shape != EGHShape::Rod2))) return false;
                const int32 Slot = Stock::Index(P.Spec.Material, P.Spec.Shape);
                if (!Bag.Stock.IsValidIndex(Slot) || --Bag.Stock[Slot] < 0) return false;
            }
            ++Bag.Revision;
            return true;
        }
    };

    constexpr int32 BridgeCount = 7, PlatformCount = 7;
    enum class EBridgeWorkshopStep { Bridge, Mill, Join, Start, Refund, Wear, Leave, Return };

    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        EBridgeWorkshopStep Step = EBridgeWorkshopStep::Bridge;
        TWeakObjectPtr<UGHPlayerSession> Owner, Peer;
        TWeakObjectPtr<AGHFieldStation> Camp, Mill;
        TWeakObjectPtr<AGHHomeScene> Scene;
        FAccount Builder, Guest;
        int32 Floor = 0, Order = 0, RunningRevision = 0;
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBridgeWorkshopTest, "GalaxyHaven.Server.BridgeWorkshop",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBridgeWorkshopTest::RunTest(const FString&)
{
    using namespace GH::BridgeWorkshop;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestTrue(TEXT("需要全物品、野外和平的专服"), World &&
        FParse::Param(FCommandLine::Get(), TEXT("GHAllItems")) &&
        FParse::Param(FCommandLine::Get(), TEXT("GHWildPeace")))) return false;
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run, World]
    {
        auto& R = *Run;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("桥与工坊阶段 %d，%s"), int32(R.Step), Reason));
            return true;
        };
        if (!IsValid(World) || FPlatformTime::Seconds() - R.Start > 300.) return Fail(TEXT("世界失效或超时"));
        auto* Game = World->GetGameState<AGHGalaxyGameState>();
        auto* Scene = Game ? Game->Planet().Scene() : nullptr;
        if (!Scene || !Scene->IsReady()) return false;
        auto& Buildings = Game->Planet().Structures();
        const auto& Parts = Buildings.Pieces();
        const int32 Build = Buildings.Revision();
        const auto& Generation = Game->GetChart().Generation;
        if (Generation.PlanetId != TEXT("H1") || Game->Planet().Revision() || Build > 3)
            return Fail(TEXT("星球或施工版本不符"));

        // 甲单独落地。以后按乙的原会话定位双方，绝不依赖控制器枚举顺序或旧角色编号。
        TArray<FPlayer, TInlineAllocator<2>> Players;
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            auto* PC = It->Get();
            if (!PC || !PC->GetNetConnection() || !PC->GetPawn<AGHPlanetCharacter>()) continue;
            auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
            auto* Inventory = PC->FindComponentByClass<UGHInventoryComponent>();
            if (Session && Session->IsBound() && Inventory && IsValid(Session->State().Camp))
                Players.Add({Session, Inventory});
        }
        if (Players.Num() > 2) return Fail(TEXT("多余玩家"));
        if (R.Step == EBridgeWorkshopStep::Bridge && R.Owner.IsExplicitlyNull())
        {
            if (Players.IsEmpty()) return false;
            if (Players.Num() != 1 || Build || Players[0].Bag().Revision != 1) return Fail(TEXT("甲未独立开局"));
            R.Owner = Players[0].Session;
            R.Camp = Players[0].Journal().Camp.Get();
            R.Scene = Scene;
            R.Builder.Save(Players[0]);
        }
        if (R.Scene.Get() != Scene || !R.Camp.IsValid()) return Fail(TEXT("原场景或营地失效"));
        for (const auto& Player : Players)
            if (Player.Journal().Camp != R.Camp.Get()) return Fail(TEXT("营地不一致"));
        if (Players.Num() == 2 && (Players[0].Session == R.Peer.Get() || Players[1].Session == R.Owner.Get()))
            Players.Swap(0, 1);
        if (!R.Peer.IsExplicitlyNull() && (Players.IsEmpty() || Players.Last().Session != R.Peer.Get()))
            return Fail(TEXT("乙的在线会话中断"));

        if (R.Step == EBridgeWorkshopStep::Leave)
        {
            if (Build != 3 || !R.Guest.Matches(Players.Last())) return Fail(TEXT("离服期间乙的权益或建筑变化"));
            // 临时失去角色不代表登出。GameMode 交接离线快照后才会解除会话绑定。
            if (Players.Num() == 2 || (R.Owner.IsValid() && R.Owner->IsBound())) return false;
            UE_LOG(LogTemp, Display, TEXT("ServerBridgeWorkshop offline"));
            R.Step = EBridgeWorkshopStep::Return;
            return false;
        }
        if (R.Step == EBridgeWorkshopStep::Return && Players.Num() != 2) return false;
        if (Players.IsEmpty() || (R.Step != EBridgeWorkshopStep::Return && Players[0].Session != R.Owner.Get()))
            return Fail(TEXT("甲提前离服"));
        const auto& Owner = Players[0];
        const auto& J = Owner.Journal();
        const auto& Workplace = J.Production.Places.Last();
        const auto& Bag = Owner.Bag();
        if (R.Step == EBridgeWorkshopStep::Bridge)
        {
            if (!Build) return false;
            if (Build != 1 || Parts.Num() != BridgeCount || !R.Builder.Construction(Parts, 0) || !SameBag(R.Builder.Bag, Bag))
                return Fail(TEXT("首笔建桥或方材扣款错误"));
            R.Step = EBridgeWorkshopStep::Mill;
        }
        if (R.Step == EBridgeWorkshopStep::Mill)
        {
            if (!Workplace.Station) return false;
            if (Build != 2 || Parts.Num() != BridgeCount + PlatformCount || !R.Builder.Construction(Parts, BridgeCount) ||
                !R.Builder.ChangeWood(-4) || !SameBag(R.Builder.Bag, Bag) ||
                Workplace.Station->FacilityId != 8001 || !Workplace.Station->HasSupport() || Workplace.Order.Id)
                return Fail(TEXT("铺台、建厂或扣料错误"));
            R.Mill = Workplace.Station.Get();
            R.Floor = Workplace.Station->FloorId;
            UE_LOG(LogTemp, Display, TEXT("ServerBridgeWorkshop built build=2 bridge=%d floor=%d wood=%d"),
                BridgeCount, R.Floor, Bag.Quantity(Wood));
            R.Step = EBridgeWorkshopStep::Join;
        }
        if (Players.Num() != 2) return false;
        const auto& Peer = Players[1];
        const int32 PeerWood = Peer.Bag().Quantity(Wood);
        if (R.Step == EBridgeWorkshopStep::Join)
        {
            if (Peer.Bag().Revision != 1 || PeerWood != Bag.Quantity(Wood) + 4 ||
                !Peer.PackId() || Peer.Bag().Layout.Slots[GH::Pack::BackSlot].Item() != GH::Pack::EEntry::Pack ||
                !Owner.PackId() || Peer.PackId() == Owner.PackId() ||
                Peer.Bag().Stock.Num() != GH::Stock::SlotCount ||
                Peer.Bag().Stock.ContainsByPredicate([](int32 Count){ return Count != GH::Stock::Capacity; }) ||
                Peer.Journal().Production.Places.Last().Station || Peer.Journal().Production.Places.Last().Order.Id || Workplace.Station.Get() != R.Mill.Get())
                return Fail(TEXT("乙继承了甲的施工或私人权益"));
            R.Peer = Peer.Session;
            R.Guest.Save(Peer);
            if (!R.Guest.ChangeWood(1)) return Fail(TEXT("乙无法试算采木"));
            R.Step = EBridgeWorkshopStep::Start;
        }
        if (R.Step == EBridgeWorkshopStep::Start)
        {
            if (Workplace.Order.Stage == EGHOrder::Idle) return false;
            auto* Mill = R.Mill.Get();
            if (Build != 2 || !Mill || Mill != Workplace.Station.Get() || !Mill->IsOperating() ||
                !Mill->HasSupport() || !R.Guest.Matches(Peer) ||
                Workplace.Order.Stage != EGHOrder::Running || Workplace.Order.FacilityId != 8001 || Workplace.Order.DefinitionId != 2001 ||
                Workplace.Order.Id <= 0 || Workplace.Order.Consumed(Wood) != 2 || Workplace.Order.Produced(Plank) != 1)
                return Fail(TEXT("采集、真实工单或受保护台面不符"));
            // 正式选址可能跨接缝。按实际承重件编号记录七根台面的覆盖，击毁后设施可能已销毁。
            const auto Supports = Mill->ProtectedSupports();
            if (Supports.Num() < PlatformCount - 1 || Supports.Num() > PlatformCount || Mill->FloorId != R.Floor)
                return Fail(TEXT("工厂足迹或击毁目标不符"));
            int32 Mask = 0, I = INDEX_NONE;
            for (int32 Id : Supports)
            {
                const int32 Index = Parts.IndexOfByPredicate([Id](const FPiece& P){ return P.Id == Id; });
                if (Id <= BridgeCount || Id > BridgeCount + PlatformCount || Index < BridgeCount ||
                    !Parts[Index].Fixed() || !Parts[Index].Intact())
                    return Fail(TEXT("承重件不属于完整固定台面"));
                const int32 Bit = 1 << (Id - BridgeCount - 1);
                if (Mask & Bit) return Fail(TEXT("承重件重复"));
                Mask |= Bit;
                if (Id == R.Floor) I = Index;
            }
            if (I == INDEX_NONE) return Fail(TEXT("击毁目标未实际承重"));
            const auto Material = Parts[I].Spec.Material;
            const int32 Power = Block::MaxHP(Material, World) + Block::DamageReduction(Material);
            R.Order = Workplace.Order.Id;
            R.RunningRevision = J.Revision;
            const auto Result = Buildings.HitModules(I, Parts[I].Pose().GetLocation(), Power, 0., [] { return true; });
            if (Result == EPlacement::Pending) return false;
            if (Result != EPlacement::Ready || Buildings.Revision() != 3 || !R.Builder.ChangeWood(-2) ||
                !SameBag(R.Builder.Bag, Bag)) return Fail(TEXT("承重件未击毁或开工扣费异常"));
            UE_LOG(LogTemp, Display, TEXT("ServerBridgeWorkshop hit build=3 floor=%d supports=%d order=%d wood=%d peerWood=%d"),
                R.Floor, Mask, R.Order, Bag.Quantity(Wood), PeerWood);
            R.Step = EBridgeWorkshopStep::Refund;
            return false;
        }
        if (Build != 3 || Workplace.Order.Id != R.Order || !R.Guest.Matches(Peer))
            return Fail(TEXT("工单、乙的私人权益或建筑版本改变"));
        if (R.Step == EBridgeWorkshopStep::Refund)
        {
            if (Workplace.Order.Stage == EGHOrder::Running || R.Mill.IsValid()) return false;
            if (Workplace.Station || J.FacilityChanged != R.RunningRevision + 1 ||
                (Workplace.Order.Stage != EGHOrder::Refund && Workplace.Order.Stage != EGHOrder::Collected) ||
                (Workplace.Order.Stage == EGHOrder::Refund && !SameBag(R.Builder.Bag, Bag)) ||
                !R.Builder.ChangeWood(2)) return Fail(TEXT("失厂未转退料或提前入包"));
            UE_LOG(LogTemp, Display, TEXT("ServerBridgeWorkshop refund order=%d"), R.Order);
            R.Step = EBridgeWorkshopStep::Wear;
        }
        if (R.Step == EBridgeWorkshopStep::Wear)
        {
            if (Workplace.Order.Stage != EGHOrder::Collected || !Bag.Layout.BonusSlots()) return false;
            const auto& Worn = Bag.Layout.Slots[GH::Pack::BackSlot];
            const int32 From = R.Builder.Bag.Layout.Slots.IndexOfByKey(Worn);
            if (!Owner.PackId() || Owner.PackId() == Peer.PackId() ||
                R.Builder.Bag.PlanEquipment(From, true) != EChange::Success ||
                !SameBag(R.Builder.Bag, Bag) || J.Revision != R.RunningRevision + 3)
                return Fail(TEXT("领料未恰好一次或扩容装备错误"));
            R.Builder.Save(Owner);
            R.Step = EBridgeWorkshopStep::Leave;
        }
        else if (R.Step != EBridgeWorkshopStep::Return || R.Owner.Get() == Owner.Session || !R.Builder.Matches(Owner))
            return Fail(TEXT("重连没有恢复甲的原始库存或工单"));
        int32 Fixed = 0;
        for (const auto& P : Parts)
        {
            if (P.Id == R.Floor ? !P.bRemoved : !P.Fixed() || (P.Id <= BridgeCount && !P.Intact()))
                return Fail(TEXT("台面缺口或桥体异常"));
            Fixed += int32(P.Fixed());
        }
        if (Fixed != BridgeCount + PlatformCount - 1) return Fail(TEXT("固定构件数量不符"));
        UE_LOG(LogTemp, Display, TEXT("ServerBridgeWorkshop %s build=3 wood=%d peerWood=%d pack=%llu peerPack=%llu journal=%d terrain=%d seed=%u surface=%08x fixed=%d"),
            R.Step == EBridgeWorkshopStep::Leave ? TEXT("snapshot") : TEXT("OK"), Bag.Quantity(Wood), PeerWood,
            Owner.PackId(), Peer.PackId(), J.Revision, Game->Planet().Revision(), Generation.TerrainSeed, Scene->PlateauCRC(), Fixed);
        return R.Step == EBridgeWorkshopStep::Return;
    }));
    return true;
}
#endif
