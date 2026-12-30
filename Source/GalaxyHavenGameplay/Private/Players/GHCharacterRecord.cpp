#include "Players/GHCharacterRecord.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Production/GHOrderRules.h"
#include "Combat/GHRangedWeapons.h"
#include "Abilities/GHSkillCatalog.h"
#include "Planet/GHPlanetCatalog.h"
#include "Engine/World.h"

FGHCharacterRecord::FRead FGHCharacterRecord::Read;
FGHCharacterRecord::FWrite FGHCharacterRecord::Write;

bool FGHCharacterRecord::Valid() const
{
    using namespace GH::Inventory;
    if (Planet.IsEmpty() || Bag.Revision <= 0 || Bag.Layout.Version <= 0 || Bag.bFreeTerrain ||
        !Bag.Layout.ValidSlots() ||
        Bag.Stock.Num() != GH::Stock::SlotCount || Bag.Fractions.Num() != MaterialCount() ||
        Bag.Chest.Num() != MaterialCount() || Ammo.Spent.Num() != GH::Pack::MagazineCount() ||
        Ammo.Arrows < 0 || Ammo.Reserve < 0 || Journal.Revision <= 0 || !Journal.Wallet.Valid() ||
        !Journal.Quest.Valid(Bag.Revision) || Journal.Production.Places.Num() != 1 || !Journal.Production.Away.IsEmpty()) return false;
    // 下架不注销已学资格，仅校验持久编号，不能用当前可售目录筛掉历史记录。
    TSet<int32> Learned;
    for (int32 Id : Journal.Skills.Learned)
    {
        if (Id <= 0 || Id > GH::Skills::MaxId || Learned.Contains(Id)) return false;
        Learned.Add(Id);
    }
    const auto ValidOrder = [](const FGHProductionOrder& Order)
    {
        return Order.Id > 0 && FMath::IsFinite(Order.EndTime) && Order.EndTime >= 0. &&
            Order.Stage > EGHOrder::Idle && Order.Stage <= EGHOrder::Collected &&
            Order.Outputs.Num() == MaterialCount() && Order.Inputs.Num() == MaterialCount();
    };
    for (const auto& Pair : Orders)
        if (Pair.Key.IsEmpty() || !ValidOrder(Pair.Value)) return false;
    for (const auto& Order : Unclaimed)
        if (!ValidOrder(Order) || Order.Stage != EGHOrder::Ready) return false;
    for (const auto& Drop : Drops)
        if (Drop.Material < 0 || Drop.Material >= MaterialCount() || Drop.Amount <= 0) return false;
    return true;
}

// 正式星球只有个人公共工位。工单在一处保存，跨星预留在恢复时由工单重建。
FGHCharacterRecord FGHPlayerSlot::Capture(const UGHPlayerSession& Session, const FGHInventorySnapshot& Bag,
    const FGHAmmunition& Ammo, const FGHJournal& Journal) const
{
    FGHCharacterRecord Out;
    Out.Planet = Current;
    Out.Bag = Bag;
    Out.Ammo = Ammo;
    Out.Journal = Journal;
    Out.Journal.Wallet.PlayedMs = Session.PlayedMs();
    Out.Journal.Camp = nullptr;
    Out.Journal.Loot = {};
    Out.Journal.Production = {};
    const auto& Rewards = Session.RewardQueue();
    if (Rewards.Drops.Num() > Rewards.HeadIndex)
        Out.Drops.Append(Rewards.Drops.GetData() + Rewards.HeadIndex, Rewards.Drops.Num() - Rewards.HeadIndex);
    const auto SaveOrder = [&](const FString& Planet, const FGHProductionState& Work, double Remaining)
    {
        for (const auto& Place : Work.Places)
            if (Place.bLost && Place.Order.Stage == EGHOrder::Ready) Out.Unclaimed.Add(Place.Order);
        const auto& Order = Work.Places[0].Order;
        if (Order.Stage == EGHOrder::Idle) return;
        auto& Saved = Out.Orders.Add(Planet, Order);
        Saved.EndTime = Order.Stage == EGHOrder::Running ? FMath::Max(0., Remaining) : 0.;
    };
    const auto& Local = Journal.Production;
    SaveOrder(Current, Local, Local.Places[0].Order.EndTime - Session.GetWorld()->GetTimeSeconds());
    for (const auto& Pair : Holds)
        SaveOrder(Pair.Key, Pair.Value.Production, Pair.Value.Work.FindRef(0).Remaining);
    return Out;
}

void FGHPlayerSlot::Restore(FGHCharacterRecord&& Record, const FString& Entry)
{
    const auto Open = [](const FString& Planet)
    {
        const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(Planet);
        return Site && Site->Role != EGHPlanetRole::TestHome;
    };
    Current = Open(Record.Planet) ? Record.Planet : Entry;
    auto& Data = Offline.Emplace();
    Data.Inventory.Snapshot = MoveTemp(Record.Bag);
    Data.Inventory.Ammo = MoveTemp(Record.Ammo);
    Data.Session.Journal = MoveTemp(Record.Journal);
    Data.Session.Rewards.Drops = MoveTemp(Record.Drops);
    auto& Work = Data.Session.Journal.Production;
    for (auto& Pair : Record.Orders)
    {
        const double Remaining = Pair.Value.EndTime;
        Pair.Value.EndTime = 0.;
        if (!Open(Pair.Key))
        {
            // 撤星只交付已预留的成品，沿用失厂工单的营地领取流程。
            if (Pair.Value.Stage == EGHOrder::Running) Pair.Value.Stage = GH::Production::FinishOrder(Pair.Value.Stage, true);
            if (Pair.Value.Stage == EGHOrder::Ready) Record.Unclaimed.Add(MoveTemp(Pair.Value));
        }
        else if (Pair.Key == Current)
        {
            Data.Session.Production.Add(0).Remaining = float(Remaining);
            Work.Places[0].Order = MoveTemp(Pair.Value);
        }
        else
        {
            auto& Hold = Holds.Add(Pair.Key);
            Hold.Chest.Init(0, GH::Inventory::MaterialCount());
            Hold.Work.Add(0).Remaining = float(Remaining);
            auto& Place = Hold.Production.Places[0];
            Place.Order = MoveTemp(Pair.Value);
            Work.AddAway(Place);
        }
    }
    for (auto& Order : Record.Unclaimed)
    {
        auto& Places = Current == Entry ? Work.Places : Holds.FindOrAdd(Entry).Production.Places;
        auto& Site = Places.AddDefaulted_GetRef();
        Site.bLost = true;
        Site.Id = Places.Num() - 1;
        Site.Order = MoveTemp(Order);
        if (Current != Entry) Work.AddAway(Site);
    }
    if (auto* Hub = Holds.Find(Entry); Hub && Hub->Chest.IsEmpty())
        Hub->Chest.Init(0, GH::Inventory::MaterialCount());
}

bool GH::Players::SaveCandidate(AActor* Owner, const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    if (!FGHCharacterRecord::Write.IsBound()) return true;
    auto* Player = Cast<AGHInventoryPlayerController>(Owner);
    return Player && Player->WriteCharacter(Bag, Journal);
}

bool GH::Players::CommitCharacter(AActor* Owner)
{
    auto* Player = Cast<AGHInventoryPlayerController>(Owner);
    if (!Player || Player->SaveCharacter()) return true;
    Player->RejectLanding(INVTEXT("本次结算未保存，请重新登录。"));
    return false;
}

// 换装、弹药消耗及计时完工在本帧模拟结束后合并写入。
void AGHInventoryPlayerController::AfterSimulation(UWorld* World, ELevelTick, float)
{
    if (World == GetWorld() && !SaveCharacter())
        RejectLanding(INVTEXT("角色保存失败，已断开连接。请检查存档空间后重试。"));
}

bool AGHInventoryPlayerController::SaveCharacter(bool bForce)
{
    if (bWriteFailed) return false;
    if (!FGHCharacterRecord::Write.IsBound() || !Session->IsBound()) return true;
    const auto& Bag = Inventory->GetSnapshot();
    const auto& Journal = Session->State();
    if (!bForce && NextClockSave > FPlatformTime::Seconds() && SavedJournal == Journal.Revision &&
        SavedBag == Bag.Revision && SavedLayout == Bag.Layout.Version && SavedAmmo == Inventory->Ammunition()) return true;
    bWriteFailed = !WriteCharacter(Bag, Journal);
    return !bWriteFailed;
}

bool AGHInventoryPlayerController::WriteCharacter(const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    if (bWriteFailed || !Session->IsBound()) return false;
    const auto* Host = FGHGalaxyHost::For(*GetWorld());
    const auto* Slot = Host ? Host->Players.Find(PlayerSlot) : nullptr;
    const auto& Ammo = Inventory->Ammunition();
    if (!Slot || Slot->Online.Get(true) != this ||
        !FGHCharacterRecord::Write.Execute(Host->Seed, PlayerSlot, Slot->Capture(*Session, Bag, Ammo, Journal)))
        return false;

    SavedJournal = Journal.Revision;
    SavedBag = Bag.Revision;
    SavedLayout = Bag.Layout.Version;
    SavedAmmo = Ammo;
    NextClockSave = FPlatformTime::Seconds() + 15.;
    return true;
}
