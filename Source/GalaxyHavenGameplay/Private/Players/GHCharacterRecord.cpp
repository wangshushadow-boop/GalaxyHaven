#include "Players/GHCharacterRecord.h"
#include "Action/GHActorIntent.h"
#include "Galaxy/GHServerTime.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Production/GHOrderRules.h"
#include "Combat/GHRangedWeapons.h"
#include "Abilities/GHSkillCatalog.h"
#include "Planet/GHPlanetCatalog.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
    bool IntentionalNoSaveSession()
    {
        const TCHAR* Cmd = FCommandLine::Get();
        const auto Flag = [Cmd](const TCHAR* Name) { return FParse::Param(Cmd, Name); };
        FString Value;
        // 调试、训练、全物品、建造测试场和自动化故意不写正式档。
        return Flag(TEXT("GHDebugTools")) || Flag(TEXT("GHDebugWindow")) || Flag(TEXT("GHDebugRecord")) ||
            Flag(TEXT("GHDebugRace")) || FParse::Value(Cmd, TEXT("GHDebugInstance="), Value) ||
            FParse::Value(Cmd, TEXT("GHDebugBridge="), Value) || Flag(TEXT("GHCombatTraining")) ||
            Flag(TEXT("GHAllItems")) || Flag(TEXT("GHTestHome")) || Flag(TEXT("GHFullBag")) ||
            (FParse::Value(Cmd, TEXT("ExecCmds="), Value) && Value.Contains(TEXT("Automation"))) ||
            FString(Cmd).Contains(TEXT("Automation RunTests")) || FString(Cmd).Contains(TEXT("Automation Now"));
    }
}

AGHInventoryPlayerController::FSave AGHInventoryPlayerController::Persist;
FGHCharacterRecord::FRead FGHCharacterRecord::Read;
FGHCharacterRecord::FWrite FGHCharacterRecord::Write;
FSimpleDelegate FGHCharacterRecord::FinalSaveFailed;

bool FGHCharacterRecord::Valid() const
{
    using namespace GH::Inventory;
    if (Planet.IsEmpty() || Bag.Revision <= 0 || Bag.Layout.Version <= 0 || Bag.bFreeTerrain ||
        !Bag.Layout.ValidSlots() ||
        Bag.Stock.Num() != GH::Stock::SlotCount || Bag.Fractions.Num() != MaterialCount() ||
        Bag.Chest.Num() != MaterialCount() || Ammo.Spent.Num() != GH::Pack::MagazineCount() ||
        Ammo.Arrows < 0 || Ammo.Reserve < 0 || Journal.Revision <= 0 || !Journal.Wallet.Valid() ||
        !Journal.Ship.Valid(MaterialCount()) ||
        !Journal.Quest.Valid(Bag.Revision) || Journal.Production.Places.Num() != 1 || !Journal.Production.Away.IsEmpty() ||
        !Journal.Production.Farm.Empty()) return false;
    // 下架不注销已学资格，仅校验持久编号，不能用当前可售目录筛掉历史记录。
    TSet<int32> Learned;
    for (int32 Id : Journal.Skills.Learned)
    {
        if (Id <= 0 || Id > GH::Skills::MaxId || Learned.Contains(Id)) return false;
        Learned.Add(Id);
    }
    // 箱内物资只认星位记录。工位零属于当前角色，其他工位以安装时的流水号区分。
    const auto Amounts = [](const TArray<int32>& Values)
    {
        return Values.Num() == MaterialCount() && !Values.ContainsByPredicate([](int32 Count){ return Count < 0; });
    };
    if (Bag.Chest.ContainsByPredicate([](int32 N){ return N != 0; })) return false;
    for (const auto& [Id, Local] : Assets)
    {
        if (Id.IsEmpty() || !Local.Farm.Valid() || !Amounts(Local.Chest) || Local.Places.IsEmpty() || Local.Places[0].Id) return false;
        TSet<int32> Seen;
        for (const auto& Place : Local.Places)
        {
            if (Place.Id < 0 || Seen.Contains(Place.Id) || Place.Station || (!Place.Id && Place.bLost)) return false;
            Seen.Add(Place.Id);
            const auto& Order = Place.Order;
            if (Order.Stage == EGHOrder::Idle)
            {
                if (Order.Id || Place.bLost) return false;
                continue;
            }
            if (Order.Id <= 0 || Order.Stage > EGHOrder::Collected || !FMath::IsFinite(Order.EndTime) ||
                Order.EndTime < 0. || Order.EndTime > MAX_flt || !Amounts(Order.Inputs) || !Amounts(Order.Outputs) ||
                (Place.bLost && !GH::Production::CanCollectOrder(Order.Stage))) return false;
        }
    }
    for (const auto& Event : Deferred)
        if (!Event.Valid(Journal.Quest.Entries.Num())) return false;
    for (const auto& Drop : Drops)
        if (Drop.Material < 0 || Drop.Material >= MaterialCount() || Drop.Amount <= 0 || !Drop.ValidSource()) return false;
    return true;
}

// 当前星和离星资产共用一种格式。跨星预留由工单重建，不保存 Actor 或世界时钟。
FGHCharacterRecord FGHPlayerSlot::Capture(const UGHPlayerSession& Session, const FGHInventorySnapshot& Bag,
    const FGHAmmunition& Ammo, const FGHJournal& Journal) const
{
    FGHCharacterRecord Out;
    Out.Planet = Current;
    if (!Session.PendingFarmEvents.IsEmpty())
    {
        Out.FarmPlanet = Current;
        Out.FarmEvents = Session.PendingFarmEvents;
    }
    Out.Bag = Bag;
    Out.Ammo = Ammo;
    Out.Journal = Journal;
    Out.Journal.Wallet.PlayedMs = Session.PlayedMs();
    Out.Journal.Camp = nullptr;
    Out.Journal.Loot = {};
    Out.Journal.Production = {};
    const auto& Rewards = Session.RewardQueue();
    Out.Deferred = Rewards.Pending;
    if (Rewards.Drops.Num() > Rewards.HeadIndex)
        Out.Drops.Append(Rewards.Drops.GetData() + Rewards.HeadIndex, Rewards.Drops.Num() - Rewards.HeadIndex);
    Out.Bag.Chest.Init(0, GH::Inventory::MaterialCount());
    const auto SaveSite = [&](const FString& Id, const TArray<int32>& Chest, const FGHProductionState& Work,
        const TMap<int32, FGHPausedWork>* Paused)
    {
        if (Work.Farm.Empty() && Work.Places.Num() == 1 && Work.Places[0].Order.Stage == EGHOrder::Idle &&
            !Chest.ContainsByPredicate([](int32 N){ return N != 0; })) return;
        auto& Site = Out.Assets.Add(Id);
        Site.Chest = Chest;
        Site.Farm = Work.Farm;
        for (const auto& Place : Work.Places)
        {
            if (!Place.Selectable()) continue;
            auto& Saved = Site.Places.Add_GetRef(Place);
            Saved.Station = nullptr;
            auto& Job = Saved.Order;
            if (Job.Stage == EGHOrder::Running)
                Job.EndTime = Paused ? Paused->FindRef(Place.Id).Remaining :
                    FMath::Max(0., Job.EndTime - Session.GetWorld()->GetTimeSeconds());
        }
    };
    SaveSite(Current, Bag.Chest, Journal.Production, nullptr);
    for (const auto& Pair : Holds)
        SaveSite(Pair.Key, Pair.Value.Inventory.Chest, Pair.Value.Jobs.Production, &Pair.Value.Jobs.Work);
    return Out;
}

// 家园公共工位与私人设施同样退料。只有撤下的公共星球按原先预留的成品结算。
static EGHOrder RecoveryStage(const FGHProductionOrder& Order)
{
    return GH::Production::FinishOrder(Order.Stage, !Order.Refundable());
}

FString FGHPlanetAssets::Manifest(const TArray<int32>& Stock, TConstArrayView<FGHWorkplace> Work,
    const FGHFarmState& SiteFarm, int64 Until)
{
    auto Returned = Stock;
    if (!SiteFarm.Recover(Returned, Until)) return TEXT("无法核对农场物资，暂不可回收");
    FString Items = GH::Inventory::MaterialSummary(Returned);
    if (!Items.IsEmpty()) Items = (SiteFarm.Empty() ? TEXT("箱内物资  ") : TEXT("箱内及农场物资  ")) + Items;
    for (const auto& Place : Work)
    {
        const auto& Job = Place.Order;
        const auto Stage = RecoveryStage(Job);
        if (!GH::Production::CanCollectOrder(Stage)) continue;
        const bool bRefund = Stage == EGHOrder::Refund;
        if (!Items.IsEmpty()) Items += TEXT("\n");
        Items += FString::Printf(TEXT("工位 %d · 工单 %d  %s  %s"), Place.Id, Job.Id,
            bRefund ? TEXT("退料") : TEXT("成品"), *GH::Inventory::MaterialSummary(bRefund ? Job.Inputs : Job.Outputs));
    }
    return Items;
}

// 物资取回沿用个人待领队列，工单沿用营地交付预留。
bool FGHCharacterRecord::RecoverHome(const FString& Id, int64 Until, int64 RecoveredAt)
{
    const FString& Hub = GetDefault<UGHPlanetCatalog>()->DefaultId;
    if (Id.IsEmpty() || Id == Hub) return false;
    auto* Site = Assets.Find(Id);
    if (!Site) return true;
    const int32 Before = FarmEvents.Num();
    if (!Site->Farm.Recover(Site->Chest, Until, RecoveredAt, &FarmEvents)) return false;
    if (FarmEvents.Num() != Before) FarmPlanet = Id;
    FGHPlanetAssets Closed;
    Assets.RemoveAndCopyValue(Id, Closed);
    if (Journal.Revision < MAX_int32) ++Journal.Revision;
    Journal.FacilityChanged = Journal.LootChanged = Journal.Revision;
    for (int32 I = 0; I < Closed.Chest.Num(); ++I)
        if (Closed.Chest[I]) Drops.Add(FGHRewardDrop{0, 0, 0, I, Closed.Chest[I], Id});
    for (auto& Place : Closed.Places)
    {
        auto& Job = Place.Order;
        Job.Stage = RecoveryStage(Job);
        if (!GH::Production::CanCollectOrder(Job.Stage)) continue;
        auto& Local = Assets.FindOrAdd(Hub);
        if (Local.Places.IsEmpty())
        {
            Local.Chest.Init(0, GH::Inventory::MaterialCount());
            Local.Places.AddDefaulted();
        }
        auto& Claim = Local.Places.AddDefaulted_GetRef();
        Claim.bLost = true;
        Claim.SourcePlaceId = Place.Id;
        Claim.Order = MoveTemp(Job);
        Claim.Order.EndTime = 0.;
    }
    if (auto* Local = Assets.Find(Hub))
        for (int32 I = 1; I < Local->Places.Num(); ++I) Local->Places[I].Id = I;
    return true;
}

void FGHPlayerSlot::FinishRecovery(const FString& Id, UGHPlayerSession& Session, FGHCharacterRecord&& Saved)
{
    // 数据库已提交。保留主星原有公共工位的实体和定时器，只刷新代领单及异地预留。
    Holds.Remove(Id);
    auto& J = Session.Journal;
    auto& Local = J.Production;
    Local.Places.SetNum(1);
    if (auto* Hub = Saved.Assets.Find(Current))
        for (auto& Site : Hub->Places)
            if (Site.bLost) Local.Places.Add(MoveTemp(Site));
    RebuildAway(Local);
    Session.PublishRewards(Saved);
    J.Revision = Saved.Journal.Revision;
    J.FacilityChanged = Saved.Journal.FacilityChanged;
}

// 下架星位没有产权操作入口。登录时逐星结清，写入失败时仍可从该星位重试。
bool FGHCharacterRecord::RecoverRetired(uint32 Seed, int32 Slot, const FString& Entry)
{
    const auto Open = [](const FString& Id)
    {
        const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(Id);
        return Site && Site->Role != EGHPlanetRole::TestHome;
    };
    if (!Open(Planet)) Planet = Entry;
    const int64 Now = GH::Time::Now();
    TArray<FString> Planets;
    Assets.GetKeys(Planets);
    for (const auto& Id : Planets)
    {
        if (Open(Id)) continue;
        if (!RecoverHome(Id, 0, Now) || !Write.IsBound() || !Write.Execute(Seed, Slot, *this)) return false;
        FarmEvents.Reset();
        FarmPlanet.Reset();
    }
    return true;
}

FText FGHPlayerSlot::Load(uint32 Seed, int32 Id, const FString& Entry)
{
    if (!Current.IsEmpty() || !Online.IsExplicitlyNull()) return {};
    if (!FGHCharacterRecord::Read.IsBound())
    {
        // 正式专服必须读到角色库。漏掉 -GHCharacters= 也不能当成新角色。故意不写正式档的会话仍可空档进入。
        if (IsRunningDedicatedServer() && !IntentionalNoSaveSession())
            return INVTEXT("无法读取角色存档，请检查存档版本或其他专服是否占用。");
        return {};
    }
    FGHCharacterRecord Saved;
    if (!FGHCharacterRecord::Read.Execute(Seed, Id, Saved))
        return INVTEXT("无法读取角色存档，请检查存档版本或其他专服是否占用。");
    if (Saved.Planet.IsEmpty()) return {};
    if (!Saved.RecoverRetired(Seed, Id, Entry)) return INVTEXT("下架星球物资未结清，请重新登录。");
    Restore(MoveTemp(Saved));
    return {};
}

void FGHPlayerSlot::Restore(FGHCharacterRecord&& Record)
{
    Current = MoveTemp(Record.Planet);
    auto& Data = Offline.Emplace();
    Data.Inventory.Snapshot = MoveTemp(Record.Bag);
    Data.Inventory.Ammo = MoveTemp(Record.Ammo);
    Data.Session.Journal = MoveTemp(Record.Journal);
    Data.Session.Rewards.Pending = MoveTemp(Record.Deferred);
    Data.Session.Rewards.Drops = MoveTemp(Record.Drops);
    auto& Work = Data.Session.Journal.Production;
    for (auto& [Id, Local] : Record.Assets)
    {
        auto* Hold = Id == Current ? nullptr : &Holds.Add(Id);
        auto& Jobs = Hold ? Hold->Jobs.Work : Data.Session.Production;
        auto& Production = Hold ? Hold->Jobs.Production : Work;
        Production.Farm = Local.Farm;
        auto& Places = Production.Places;
        (Hold ? Hold->Inventory.Chest : Data.Inventory.Snapshot.Chest) = MoveTemp(Local.Chest);
        Places = MoveTemp(Local.Places);
        for (auto& Place : Places)
        {
            if (Place.Order.Stage == EGHOrder::Running)
            {
                Jobs.Add(Place.Id).Remaining = float(Place.Order.EndTime);
                Place.Order.EndTime = 0.;
            }
            if (Hold) Work.AddAway(Place);
        }
    }
}

bool GH::Players::SaveCandidate(AActor* Owner, const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    if (!FGHCharacterRecord::Write.IsBound()) return !FGHCharacterRecord::Read.IsBound();
    auto* Player = Cast<AGHInventoryPlayerController>(Owner);
    return Player && Player->WriteCharacter(Bag, Journal, true);
}

bool GH::Players::SaveCandidate(const FGHActorAuthority& Author, const FGHInventorySnapshot& Bag)
{
    const auto* Session = Author.BoundSession();
    return Session && Author.Player() && SaveCandidate(Session->GetOwner(), Bag, Session->State());
}

bool GH::Players::CommitCharacter(const FGHActorAuthority& Author)
{
    // 场景提交后可以换控。只写原会话，失败时也不得断开后来绑定的角色。
    auto* Session = Author.BoundSession();
    if (!Session || !IsValid(Session->GetOwner())) return false;
    auto* Player = Cast<AGHInventoryPlayerController>(Session->GetOwner());
    if (!Player || Player->SaveCharacter()) return true;
    if (Author.BoundSession()) Player->RejectLanding(INVTEXT("本次结算未保存，请重新登录。"));
    return false;
}

// 换装、弹药消耗及计时完工在本帧模拟结束后合并写入。
void AGHInventoryPlayerController::AfterSimulation(UWorld* World, ELevelTick, float)
{
    if (World != GetWorld() || !Session->IsBound()) return;
    const double Now = FPlatformTime::Seconds();
    if (!bWriteFailed && Now >= NextHomeCheck) Inventory->SyncStock.ExecuteIfBound(false);
    if (!SaveCharacter()) return RejectLanding(INVTEXT("角色保存失败，已断开连接。请检查存档空间后重试。"));
    if (NextHomeCheck > Now) return;
    NextHomeCheck = Now + 1.;
    FindComponentByClass<UGHHomeComponent>()->Refresh();
    if (GH::Home::Allowed(*this, EGHHomeRight::Visit)) return;
    Handoff.ReturnToHub();
}

bool AGHInventoryPlayerController::SaveCharacter(bool bLeaving)
{
    if (bWriteFailed) return false;
    if (bLeaving) Inventory->SyncStock.ExecuteIfBound(false);
    if (!Session->IsBound()) return true;
    if (!FGHCharacterRecord::Write.IsBound()) return !FGHCharacterRecord::Read.IsBound();
    bWriteFailed = !WriteCharacter(Inventory->GetSnapshot(), Session->State(), bLeaving);
    return !bWriteFailed;
}

bool AGHInventoryPlayerController::WriteCharacter(const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce)
{
    if (bWriteFailed || !Session->IsBound()) return false;
    return Persist.IsBound() && Persist.Execute(*this, Bag, Journal, bForce);
}

void AGHInventoryPlayerController::MarkCharacterSaved(const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    Session->MarkSaved();
    SavedAssets = FGHAssetVersion(Journal, Bag);
    SavedAmmo = Inventory->Ammunition();
    NextClockSave = FPlatformTime::Seconds() + 15.;
}

// 角色外的业务事务也会写入整份存档。只发布结算改变的字段，保留当前星球的箱子与工位。
void AGHInventoryPlayerController::PublishSettlement(FGHCharacterRecord&& Saved)
{
    MarkCharacterSaved(Saved.Bag, Saved.Journal);
    PublishSettlement(MoveTemp(Saved.Bag), Saved.Journal);
}

void AGHInventoryPlayerController::PublishSettlement(FGHInventorySnapshot&& Bag, const FGHJournal& Journal)
{
    Session->PublishSettlement(Journal);
    Inventory->PublishSavedLayout(MoveTemp(Bag));
}
