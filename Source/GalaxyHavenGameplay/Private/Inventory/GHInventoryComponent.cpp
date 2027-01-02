#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Inventory/GHInventoryPlacement.h"
#include "Home/GHHome.h"
#include "Home/GHHomeFixtures.h"
#include "Combat/GHRangedWeapons.h"
#include "Inventory/WoodTransfer.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include <gametools/inventory/batch.hpp>
#include <gametools/inventory/transfer.hpp>
#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHItemRows.h"
#endif

namespace GH::Inventory
{
    EGHResult InventoryResult(EChange Change)
    {
        switch (Change)
        {
        case EChange::Success: return EGHResult::Success;
        case EChange::Insufficient: return EGHResult::Missing;
        case EChange::Already: return EGHResult::Already;
        case EChange::DeliveryBlocked: return EGHResult::DeliveryBlocked;
        case EChange::NoCapacity:
        case EChange::NoSlot: return EGHResult::NoRoom;
        case EChange::Stale: return EGHResult::Stale;
        case EChange::Exhausted: return EGHResult::InventoryLimit;
        default: return EGHResult::Invalid;
        }
    }

    static int32 TransferLimit(const UWorld* World, uint8 Item)
    {
        return int32(Debug::Read(World,Item == Wood ? EGHParam::WoodTransfer : EGHParam::MaterialTransfer));
    }
}

int32 FGHInventorySnapshot::ReceiveAmount(int32 Item, int32 Count) const
{
    using namespace gametools::inventory;
    if (Item < 0 || Item >= GH::Inventory::MaterialCount()) return 0;
    return plan_transfer(Count, Quantity(Item), Limit(Item), Count, TransferPolicy::AllowPartial).quantity;
}

GH::Inventory::EChange FGHInventorySnapshot::PrepareMaterials(TOptional<GH::Inventory::FAmounts> Totals,
    const GH::Inventory::FAmounts& Deltas, GH::Inventory::EGrant Grant, FGHBagLayout& Candidate,
    GH::Pack::EEntry Product) const
{
    using namespace GH::Inventory;
    using namespace gametools::inventory;
    const int32 Last = Grant == EGrant::Delivery ? MAX_int32 : LastRegularVersion;
    if (Revision <= 0 || Layout.Version <= 0) return EChange::Stale;
    if (Revision >= Last || Layout.Version >= Last) return EChange::Exhausted;
    if (!Totals || (Product == GH::Pack::EEntry::Empty && Deltas == FAmounts{}) ||
        (Grant == EGrant::Delivery && Product != GH::Pack::EEntry::Empty)) return EChange::Invalid;

    FAmounts Limits;
    for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Limit(I);
    const auto Result = apply_batch(*Totals, Deltas, Limits);
    if (Result == BatchStatus::InsufficientSource) return EChange::Insufficient;
    if (Result == BatchStatus::NoCapacity) return EChange::NoCapacity;
    if (Result != BatchStatus::Success) return EChange::Invalid;
    if (&Candidate != &Layout) Candidate = Layout;
    return Candidate.Reconcile(*Totals, Product);
}

GH::Inventory::EChange FGHInventorySnapshot::PlanMaterials(const GH::Inventory::FAmounts& Deltas,
    GH::Inventory::EGrant Grant, GH::Pack::EEntry Product)
{
    using namespace GH::Inventory;
    const auto Result = PrepareMaterials(Layout.Materials(), Deltas, Grant, Layout, Product);
    if (Result == EChange::Success) ++Revision;
    return Result;
}

GH::Inventory::EChange FGHInventorySnapshot::MoveSlot(int32 From, int32 To, int32 Amount, int32 ExpectedVersion)
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    if (Revision <= 0) return EChange::Stale;
    const bool bWear = IsWearSlot(From) || IsWearSlot(To);
    if (bWear && Revision >= LastRegularVersion) return EChange::Exhausted;
    const auto Result = Layout.Move(From,To,Amount,ExpectedVersion);
    if (Result == EChange::Success && bWear) ++Revision;
    return Result;
}

GH::Inventory::EChange FGHInventorySnapshot::PlanEquipment(int32 From, bool bEquip)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    if (!Layout.Slots.IsValidIndex(From)) return EChange::Invalid;
    const auto& Slot = Layout.Slots[From];
    const int32 Worn = WearSlot(Slot.Item());
    if (Slot.Count != 1 || Worn == INDEX_NONE) return EChange::Invalid;
    if (bEquip && From == Worn) return EChange::Already;
    if (bEquip ? !Layout.IsBagSlot(From) : From != Worn) return EChange::Invalid;
    const int32 To = bEquip ? Worn : Layout.FreeSlot();
    if (To == INDEX_NONE) return EChange::NoSlot;
    return MoveSlot(From, To, 1, Layout.Version);
}

TOptional<FGHBagLayout> FGHInventorySnapshot::PlanLoadout(TConstArrayView<uint8> Wear)
{
    using namespace GH::Pack;
    if (Wear.Num() > Wearables) return {};
    FGHInventorySnapshot Trial;
    auto& Bag = Trial.Layout;
    Trial.Revision = Bag.Version = 1;
    Bag.Slots.SetNum(Total);
    for (const uint8 Id : Wear)
    {
        // 借用首格穿戴。若换下另一件，表示配置重复占用同一部位。
        Bag.Slots[0] = FGHBagSlot(EEntry(Id), 1, Bag.NextInstance++);
        if (Trial.PlanEquipment(0, true) != GH::Inventory::EChange::Success || Bag.Slots[0].Count) return {};
    }
    return MoveTemp(Bag);
}

GH::Inventory::EChange UGHInventoryComponent::ChangeInventory(TFunctionRef<GH::Inventory::EChange()> Change)
{
    using namespace GH::Inventory;
    const int32 Revision = Snapshot.Revision, Layout = Snapshot.Layout.Version;
    const auto Pending = PendingGrants();
    if (!IsValid(this) || Snapshot.Revision != Revision || Snapshot.Layout.Version != Layout) return EChange::Stale;
    if (!Pending.NeedsCheckAfterWrite(Snapshot)) return Change();

    // 只在此处变更库存本身，地上物、设备状态和网络通知须在成功之后发布。
    auto Before = Snapshot;
    const auto Result = Change();
    if (Result != EChange::Success) return Result;
    const auto Status = Pending.Check(Snapshot);
    if (Status != EChange::Success) Snapshot = MoveTemp(Before);
    return Status;
}

EGHResult UGHInventoryComponent::CommitSnapshot(FGHInventorySnapshot&& Next, int32 ExpectedRevision, int32 ExpectedLayoutVersion,
    TFunctionRef<void()> CommitRelated, GH::Inventory::EGrant Grant, const FGHInventoryReservation* Proposed,
    TFunctionRef<bool()> Authorized)
{
    using namespace GH::Inventory;
    const bool bChest = Grant == EGrant::Chest;
    const auto Current = [&] { return Snapshot.Revision == ExpectedRevision && Snapshot.Layout.Version == ExpectedLayoutVersion; };
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || ExpectedRevision == MAX_int32 ||
        ExpectedLayoutVersion <= 0 || ExpectedLayoutVersion == MAX_int32 || !Current() ||
        Next.Revision != ExpectedRevision + 1 || Next.Layout.Version != ExpectedLayoutVersion + (bChest ? 0 : 1)) return EGHResult::Stale;
    if (Grant != EGrant::Delivery && Next.ChangesLeft() < 0) return InventoryResult(EChange::Exhausted);
    // 工单领取须提供提交后的整组预留。实时查询预留时，回调不得转交原角色的操作或覆盖新库存。
    if (Grant == EGrant::Delivery && !Proposed) return EGHResult::Invalid;
    const auto* BeforeGather = Grant == EGrant::Gather ? &Snapshot : nullptr;
    const auto Status = Proposed ? Proposed->Check(Next, BeforeGather) : PendingGrants().Check(Next, BeforeGather);
    // 动作由发起方携带原授权。库存层只负责在最后一次预留回调之后检查，不能重新认领操作者。
    if (!IsValid(this) || !Authorized() || !Current()) return EGHResult::Stale;
    if (Status != EChange::Success) return InventoryResult(Status);
    if (BeforeGather)
    {
        if (!CommitHarvest.IsBound()) return EGHResult::NotReady;
        const auto Result = CommitHarvest.Execute(Snapshot, Next);
        if (Result != EGHResult::Success) return Result;
    }
    if (bChest)
    {
        Snapshot.Chest = MoveTemp(Next.Chest);
        Snapshot.Revision = Next.Revision;
    }
    else Snapshot = MoveTemp(Next);
    CommitRelated();
    if (bChest) GetOwner()->ForceNetUpdate();
    else PublishLayout();
    return EGHResult::Success;
}

void UGHInventoryComponent::PublishSavedLayout(FGHInventorySnapshot&& Saved)
{
    check(GetOwner()->HasAuthority());
    if (Saved.Revision != Snapshot.Revision)
    {
        check(Saved.Revision == Snapshot.Revision + 1 && Saved.Layout.Version == Snapshot.Layout.Version + 1);
        Snapshot.Layout = MoveTemp(Saved.Layout);
        Snapshot.Revision = Saved.Revision;
    }
    GetOwner()->ForceNetUpdate();
}

UGHInventoryComponent* UGHInventoryComponent::ForPlayer(const AGHPlanetCharacter& Pawn)
{
    if (!IsValid(&Pawn) || Pawn.IsActorBeingDestroyed()) return nullptr;
    auto* PC = Cast<APlayerController>(Pawn.GetController());
    if (!IsValid(PC) || PC->IsActorBeingDestroyed() || PC->GetPawn() != &Pawn) return nullptr;
    auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
    return IsValid(Bag) && Bag->Snapshot.Revision ? Bag : nullptr;
}

void UGHInventoryComponent::BindEquipment(AGHPlanetCharacter& Pawn)
{
    if (!Pawn.HasAuthority() || Pawn.GetController() != GetOwner() || !Pawn.IsPlayerControlled()) return;
    WearChanged.BindUObject(&Pawn.Hands(), &UGHEquipmentComponent::SetWorn);
    ArrowAvailabilityChanged.Unbind();
    if (auto* Ranged = Pawn.Ranged())
        ArrowAvailabilityChanged.BindUObject(Ranged, &UGHRangedComponent::SetArrowAvailability);
    PublishLayout();
    ArrowAvailabilityChanged.ExecuteIfBound(Ammo.Arrows > 0);
}

void UGHInventoryComponent::UnbindEquipment(AGHPlanetCharacter& Pawn)
{
    // 换角时新角色可能已经接管同一个背包。
    if (WearChanged.IsBoundToObject(&Pawn.Hands())) WearChanged.Unbind();
    if (Pawn.Ranged() && ArrowAvailabilityChanged.IsBoundToObject(Pawn.Ranged())) ArrowAvailabilityChanged.Unbind();
}

AGHPlanetCharacter* UGHInventoryComponent::InteractionPawn(const FGHActorIntent& Intent, EGHHomeRight Right) const
{
    auto* Pawn = Snapshot.Revision ? Intent.Resolve(GetOwner()) : nullptr;
    return Pawn && GH::Home::Allowed(*Pawn, Right) ? Pawn : nullptr;
}

void UGHInventoryComponent::PublishLayout()
{
    WearChanged.ExecuteIfBound(Snapshot.Layout.Worn(), Snapshot.Layout.BonusSlots() > 0);
    GetOwner()->ForceNetUpdate();
}

UGHInventoryComponent::UGHInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHInventoryComponent::RefreshLimits(EGHParam Id)
{
    if (Id != EGHParam::WoodLimit && Id != EGHParam::MaterialLimit) return;
    if (Snapshot.Revision >= GH::Inventory::LastRegularVersion) return;
    const int32 Wood = int32(GH::Debug::Read(GetWorld(),EGHParam::WoodLimit));
    const int32 Other = int32(GH::Debug::Read(GetWorld(),EGHParam::MaterialLimit));
    if (Wood == Snapshot.WoodLimit && Other == Snapshot.MaterialLimit) return;
    const auto Result = ChangeInventory([&]
    {
        Snapshot.WoodLimit = Wood;
        Snapshot.MaterialLimit = Other;
        if (Snapshot.Revision) ++Snapshot.Revision;
        return GH::Inventory::EChange::Success;
    });
    if (Snapshot.Revision && Result == GH::Inventory::EChange::Success)
    {
        SyncStock.ExecuteIfBound(true);
        GetOwner()->ForceNetUpdate();
    }
}

void UGHInventoryComponent::BeginPlay()
{
    Super::BeginPlay();
    if (GetOwner()->HasAuthority())
        if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>())
            Store->Changed.AddUObject(this,&UGHInventoryComponent::RefreshLimits);
}

void UGHInventoryComponent::RestorePlayer(FGHPlayerInventory&& Saved)
{
    using namespace GH::Inventory;
    if (!GetOwner()->HasAuthority() || Snapshot.Revision) return;
    Snapshot = MoveTemp(Saved.Snapshot);
    Ammo = MoveTemp(Saved.Ammo);
    Storage = Saved.Storage.Get();
    Saved = {};
    if (Storage) Storage->SetOwner(GetOwner());
    RefreshLimits(EGHParam::WoodLimit);
    if (!Snapshot.Revision)
    {
        if (const auto* Bow = GH::Pack::FindRanged(GH::Pack::EEntry::Bow))
            Ammo.Arrows = int32(Bow->Capacity.Get(GetWorld()));
        Ammo.Reserve = 999;
        Ammo.Spent.Init(0, GH::Pack::MagazineCount());
        FAmounts Initial{};
        Snapshot.Chest.Init(0, MaterialCount());
        Snapshot.Stock.Init(0, GH::Stock::SlotCount);
        Snapshot.Fractions.Init(0, MaterialCount());
        Initial[Wood] = FMath::Min(InitialBag,Snapshot.WoodLimit);
#if WITH_DEV_AUTOMATION_TESTS
        const bool bAllItems = GetOwner()->GetNetMode() == NM_DedicatedServer &&
            FParse::Param(FCommandLine::Get(),TEXT("GHAllItems"));
        if (bAllItems)
        {
            Snapshot.Stock.Init(GH::Stock::Capacity, GH::Stock::SlotCount);
            // 测试开局保留采集和购买的空间，后续仍按正常上限结算。
            for (uint8 Item = 0; Item < MaterialCount(); ++Item)
                Initial[Item] = FMath::Max(1, Snapshot.Limit(Item) / 2);
        }
        else if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHFullBag")))
        {
            Snapshot.Stock.Init(1024, GH::Stock::SlotCount);
            Snapshot.bFreeTerrain = true;
            for (int32 Item = 0; Item < MaterialCount(); ++Item)
                Initial[Item] = Item == Wood ? Snapshot.WoodLimit : Snapshot.MaterialLimit;
            UE_LOG(LogTemp,Display,TEXT("GalaxyHaven full bag player=%s items=%d wood=%d stone=%d"),
                *GetOwner()->GetName(),MaterialCount(),Initial[Wood],Initial[Stone]);
        }
        else if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHJourneyTest")))
            Initial[Soil] = FMath::Min(40,Snapshot.MaterialLimit);
        if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHPlatformStock")))
        {
            // 生产联机夹具。七根并排铺台面，额外一根石材仅供现场换料报价。
            Snapshot.Stock[GH::Stock::Index(1,EGHShape::Rod2)] = 7;
            Snapshot.Stock[GH::Stock::Index(2,EGHShape::Rod2)] = 1;
        }
#endif
        Snapshot.Layout.Initialize(Initial);
#if WITH_DEV_AUTOMATION_TESTS
        if (bAllItems)
        {
            // 保留初始穿戴和快捷栏，只补目录中尚未获得的装备。
            using namespace GH::Pack;
            auto& Layout = Snapshot.Layout;
            for (const auto& Pair : ItemCatalog().Items)
            {
                const EEntry Entry = Pair.Key;
                if (GH::Pack::MaterialIndex(Entry) != ResourceCount || Layout.Has(Entry)) continue;
                const int32 Slot = Layout.FreeSlot();
                if (Slot == INDEX_NONE)
                {
                    UE_LOG(LogTemp, Warning, TEXT("全物品测试背包已满，未放入 %s 及后续物品"), *Pair.Value.Label);
                    break;
                }
                Layout.Slots[Slot] = FGHBagSlot(Entry, 1, Layout.NextInstance++);
            }
        }
#endif
        Snapshot.Revision = 1;
    }
    PublishLayout();
    ArrowAvailabilityChanged.ExecuteIfBound(Ammo.Arrows > 0);
}

void UGHInventoryComponent::ReleasePlayer(FGHPlayerInventory& Out)
{
    if (!GetOwner()->HasAuthority() || !Snapshot.Revision) return;
    Reservations.Unbind();
    CommitHarvest.Unbind();
    CommitTransfer.Unbind();
    SyncStock.Unbind();
    WearChanged.Unbind();
    ArrowAvailabilityChanged.Unbind();
    if (HasChest() && Storage->GetOwner() == GetOwner()) Storage->SetOwner(nullptr);
    Out = {MoveTemp(Snapshot), MoveTemp(Ammo), Storage.Get()};
    Snapshot = {};
    Ammo = {};
    Storage = nullptr;
}

void UGHInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Ammo, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Snapshot, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Storage, COND_OwnerOnly);
}

bool UGHInventoryComponent::CommitMagazine(int32 Index, int32 Spent, int32 Loaded)
{
    if (!GetOwner()->HasAuthority() || !Snapshot.Revision || !Ammo.Spent.IsValidIndex(Index) ||
        Spent < 0 || Spent > MAX_uint8 || Loaded < 0 || Loaded > Ammo.Reserve) return false;
    Ammo.Spent[Index] = uint8(Spent);
    Ammo.Reserve -= Loaded;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UGHInventoryComponent::RestoreMagazine(int32 Index, int32 Spent, int32 Reserve)
{
    if (!GetOwner()->HasAuthority() || !Snapshot.Revision || !Ammo.Spent.IsValidIndex(Index) ||
        Spent < 0 || Spent > MAX_uint8 || Reserve < 0) return false;
    Ammo.Spent[Index] = uint8(Spent);
    Ammo.Reserve = Reserve;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UGHInventoryComponent::SpendArrow()
{
    if (!GetOwner()->HasAuthority() || Ammo.Arrows <= 0) return false;
    if (--Ammo.Arrows == 0) ArrowAvailabilityChanged.ExecuteIfBound(false);
    GetOwner()->ForceNetUpdate();
    return true;
}

int32 UGHInventoryComponent::MakeArrows(int32 ExpectedRevision, int32 WoodCost, int32 Bundle, int32 Capacity,
    TFunctionRef<bool()> CanMake)
{
    using namespace gametools::inventory;
    if (!GetOwner()->HasAuthority() || ExpectedRevision != Snapshot.Revision || WoodCost <= 0) return 0;
    const int32 Before = Ammo.Arrows;
    const auto Plan = plan_transfer(Bundle, Before, Capacity, Bundle, TransferPolicy::AllowPartial);
    if (Plan.status != TransferStatus::Success) return 0;
    GH::Inventory::FAmounts Cost{};
    Cost[GH::Inventory::Wood] = -WoodCost;
    auto Next = Snapshot;
    if (Next.PlanMaterials(Cost) != GH::Inventory::EChange::Success) return 0;
    const auto Result = CommitSnapshot(MoveTemp(Next), ExpectedRevision, Snapshot.Layout.Version, [&]
    {
        Ammo.Arrows += Plan.quantity;
        if (!Before) ArrowAvailabilityChanged.ExecuteIfBound(true);
    }, GH::Inventory::EGrant::Materials, nullptr, [&]{ return CanMake() && Ammo.Arrows == Before; });
    return Result == EGHResult::Success ? Plan.quantity : 0;
}

void UGHInventoryComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetWorld())
        if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>()) Store->Changed.RemoveAll(this);
    Super::EndPlay(Reason);
}

void UGHInventoryComponent::ServerMove_Implementation(const FGHActorIntent& Intent, int32 From, int32 To, int32 Amount, int32 LayoutVersion)
{
    using namespace GH::Inventory;
    auto* Pawn = InteractionPawn(Intent, EGHHomeRight::Visit);
    if (!Pawn) return ClientMoveRejected(Intent, EGHResult::Blocked);
    // 普通移堆只更新布局，穿脱与营地换装一样，候选库存通过预留和角色复核后才发布。
    if (!GH::Pack::IsWearSlot(From) && !GH::Pack::IsWearSlot(To))
    {
        const auto Result = ChangeInventory([&]{ return Snapshot.MoveSlot(From, To, Amount, LayoutVersion); });
        if (Result != EChange::Success) return ClientMoveRejected(Intent, InventoryResult(Result));
        return GetOwner()->ForceNetUpdate();
    }
    const auto Result = ChangeWearables(FGHActorAuthority(*Pawn), LayoutVersion,
        [&](FGHInventorySnapshot& Next){ return Next.MoveSlot(From, To, Amount, LayoutVersion); });
    if (Result != EGHResult::Success) ClientMoveRejected(Intent, Result);
}

EGHResult UGHInventoryComponent::ChangeWearables(const FGHActorAuthority& Wearer, int32 LayoutVersion,
    TFunctionRef<GH::Inventory::EChange(FGHInventorySnapshot&)> Plan)
{
    using namespace GH::Inventory;
    const auto CanChange = [&]
    {
        const auto* Pawn = GH::Home::AuthorizedPlayer(Wearer, EGHHomeRight::Visit);
        return Pawn && ForPlayer(*Pawn) == this && Pawn->Hands().CanChangeWearables();
    };
    if (Snapshot.Layout.Version != LayoutVersion) return EGHResult::Stale;
    if (!CanChange()) return EGHResult::Blocked;
    const int32 Revision = Snapshot.Revision;
    auto Next = Snapshot;
    if (const auto Result = Plan(Next); Result != EChange::Success) return InventoryResult(Result);
    return CommitSnapshot(MoveTemp(Next), Revision, LayoutVersion, []{}, EGrant::Materials, nullptr, CanChange);
}

void UGHInventoryComponent::ClientMoveRejected_Implementation(const FGHActorIntent& Intent, EGHResult Reason)
{
    const FMoveFailure Failure{Intent, Reason};
    if (Failure.AppliesTo(GetOwner())) MoveFailure = Failure;
}

void UGHInventoryComponent::ServerSort_Implementation(const FGHActorIntent& Intent, int32 LayoutVersion)
{
    using namespace GH::Inventory;
    if (!InteractionPawn(Intent, EGHHomeRight::Visit)) return ClientMoveRejected(Intent, EGHResult::Blocked);
    if (!Snapshot.Revision) return ClientMoveRejected(Intent, EGHResult::NotReady);
    const auto Result = InventoryResult(ChangeInventory([&] { return Snapshot.Layout.Sort(LayoutVersion); }));
    if (Result == EGHResult::Success) GetOwner()->ForceNetUpdate();
    else ClientMoveRejected(Intent, Result);
}

// 同一份移堆结果用于临界版本的预览和专服实际提交。调用前已核对箱子归属和材料下标。
static GH::Inventory::EChange ApplyTransfer(FGHInventorySnapshot& Stock, GH::Inventory::FAmounts Totals,
    uint8 Item, bool bToChest, int32 Amount, int32 Expected)
{
    using namespace GH::Inventory;
    int32& Held = Totals[Item];
    int32 Stored = Stock.Chest[Item], Revision = Stock.Revision;
    if (!TryMove(bToChest ? Held : Stored, bToChest ? Stored : Held,
        Revision, Expected, Amount, Stock.Limit(Item))) return EChange::Stale;
    const auto Result = Stock.Layout.Reconcile(Totals);
    if (Result != EChange::Success) return Result;
    Stock.Chest[Item] = Stored;
    Stock.Revision = Revision;
    return EChange::Success;
}

GH::Interaction::FOption UGHInventoryComponent::ChestOption(FGHChestPreview* Out) const
{
    using namespace GH::Inventory;
    GH::Interaction::FOption Option(GH::Interaction::EVerb::OpenChest);
    const auto Intent = FGHActorIntent::From(GetOwner());
    auto* Chest = Storage.Get();
    if (Out) *Out = {};
    const auto* Pawn = InteractionPawn(Intent, EGHHomeRight::Manage);
    if (!Pawn || !IsValid(Chest) || !GH::Planet::CanBuild(*GetWorld())) return Option;
    Option.Consider(*Pawn, Chest, {EGHParam::ChestReach}, [&]
    {
        if (Storage != Chest || Chest->GetOwner() != GetOwner() ||
            InteractionPawn(Intent, EGHHomeRight::Manage) != Pawn) return EGHResult::Stale;
        return Chest->IsAreaActive() ? EGHResult::Success : EGHResult::NotReady;
    });
    if (!Out || !Option.Available()) return Option;
    // 预留借用当前工单，不能跨越上面的碰撞加载。
    const auto Pending = PendingGrants();
    if (Storage != Chest || Intent.Resolve(GetOwner()) != Pawn) return Option;
    const auto Totals = Snapshot.Layout.Materials();
    if (!Totals || Snapshot.Chest.Num() != MaterialCount()) return Option;
    Out->Target = Chest;
    Out->Actor = Intent;
    Out->Revision = Snapshot.Revision;
    Out->Held = *Totals;
    const bool bCheck = Pending.NeedsCheckAfterWrite(Snapshot);
    const bool bTransfer = Snapshot.CanTransfer();
    const bool bFree = Snapshot.Layout.FreeSlot() != INDEX_NONE;
    for (uint8 Item = 0; Item < Snapshot.Chest.Num(); ++Item)
    {
        const int32 Held = (*Totals)[Item], Stored = Snapshot.Chest[Item];
        Out->Stored[Item] = Stored;
        if (!Held && !Stored) continue;
        if (!bTransfer)
        {
            Out->Blocked[false][Item] = Out->Blocked[true][Item] = EGHResult::InventoryLimit;
            continue;
        }
        const int32 Batch = TransferLimit(GetWorld(), Item), Limit = Snapshot.Limit(Item);
        const auto Amount = [&](bool bStore)
        {
            if ((bStore ? Stored : Held) >= Limit)
            {
                Out->Blocked[bStore][Item] = EGHResult::NoRoom;
                return 0;
            }
            const int32 Moved = Preview(bStore ? Held : Stored, bStore ? Stored : Held, Limit, Batch);
            if (!bCheck || !Moved) return Moved;
            auto Next = Snapshot;
            auto Result = ApplyTransfer(Next, *Totals, Item, bStore, Moved, Snapshot.Revision);
            if (Result == EChange::Success) Result = Pending.Check(Next);
            Out->Blocked[bStore][Item] = InventoryResult(Result);
            return Result == EChange::Success ? Moved : 0;
        };
        if (Held) Out->Deposit[Item] = Amount(true);
        if (Stored && (Held || bFree)) Out->Withdraw[Item] = Amount(false);
        else if (Stored) Out->Blocked[false][Item] = EGHResult::NoRoom;
    }
    return Option;
}

int32 UGHInventoryComponent::ChestCost() const
{
    return int32(GH::Debug::Read(GetWorld(),EGHParam::ChestCost));
}

EGHResult UGHInventoryComponent::BuildChest(const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    using namespace GH::Inventory;
    using R = EGHResult;
    auto* Pawn = InteractionPawn(Intent, EGHHomeRight::Manage);
    if (!Pawn || !GH::Planet::CanBuild(*GetWorld())) return R::Blocked;
    if (ExpectedRevision != Snapshot.Revision || ExpectedWoodCost != ChestCost()) return R::Stale;
    if (HasChest()) return R::Already;
    FGHInventoryPlacement Plan(*this, FGHActorAuthority(*Pawn));
    FAmounts Cost{};
    Cost[Wood] = -ExpectedWoodCost;
    if (auto Result = Plan.Next.PlanMaterials(Cost); Result != EChange::Success) return InventoryResult(Result);
    const auto Site = AGHStorageChest::FindSite(*Pawn);
    if (!Site) return R::Blocked;
    return Plan.Commit<AGHStorageChest>(*Pawn, *Site, EGHHomeRight::Manage,
        [&]{ return !HasChest() && ChestCost() == ExpectedWoodCost; },
        [&](AGHStorageChest& Chest)
        {
            Storage = &Chest;
            Chest.SetOwner(GetOwner());
            GH::Home::FixtureChanged(*GetWorld());
        });
}

void UGHInventoryComponent::ServerBuildChest_Implementation(const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    const auto Result = BuildChest(Intent, ExpectedRevision, ExpectedWoodCost);
    UE_LOG(LogTemp,Display,TEXT("GalaxyHaven chest built=%d accessible=%d wood=%d"),
        Result == EGHResult::Success,ChestOption().Available(),Snapshot.Quantity(GH::Inventory::Wood));
    ClientChestResult(Intent, Result);
}

void UGHInventoryComponent::ClientChestResult_Implementation(const FGHActorIntent& Intent, EGHResult Result)
{
    if (Intent.Resolve(GetOwner())) ChestResult.Broadcast(Result);
}

void UGHInventoryComponent::ResetClientRequests()
{
    PendingTransfer.Reset();
    ConfirmedRevision = 0;
    MoveFailure = {};
    DropFailures.Reset();
}

void UGHInventoryComponent::RequestTransfer(uint8 Item, bool bToChest, const FGHChestPreview& View)
{
    const auto* Player = Cast<APlayerController>(GetOwner());
    const int32 Amount = View.Amount(Item, bToChest);
    if (!Player || !Player->IsLocalController() || IsPending() || Amount <= 0 ||
        View.Revision != Snapshot.Revision || !View.Actor.Resolve(Player) || !View.Target.IsValid() ||
        ChestOption().Selected<AGHStorageChest>() != View.Target.Get()) return;
    ServerTransfer(View.Actor, PendingTransfer.Begin(View.Actor), View.Target.Get(), Item, bToChest, Amount, View.Revision);
}

void UGHInventoryComponent::ServerTransfer_Implementation(const FGHActorIntent& Intent, uint32 RequestId,
    AGHStorageChest* Target, uint8 Item, bool bToChest, int32 Amount, int32 ExpectedRevision)
{
    using namespace GH::Inventory;
    const auto Reply = [&](EGHResult Result)
    {
        ClientTransferResult(Intent, RequestId, Item, Result == EGHResult::Success ? Amount : 0, Snapshot.Revision, Result);
    };
    auto* Pawn = Intent.Resolve(GetOwner());
    if (!Pawn || !IsValid(Target) || Target != Storage) return Reply(EGHResult::Stale);
    const FGHActorAuthority Author(*Pawn);
    const auto Option = ChestOption();
    if (!Option.Available()) return Reply(Option.Status());
    const auto Totals = Snapshot.Layout.Materials();
    if (!Totals || !GetOwner()->HasAuthority() || Item >= MaterialCount() || !Snapshot.CanTransfer() ||
        Snapshot.Revision != ExpectedRevision || !CommitTransfer.IsBound() || Amount <= 0) return Reply(EGHResult::Stale);

    // 先按原库存复核按钮数量，再在到期批次结算后的候选库存上精确转移。
    const int32 Held = (*Totals)[Item], Stored = Snapshot.Chest[Item];
    if (Amount != Preview(bToChest ? Held : Stored, bToChest ? Stored : Held,
        Snapshot.Limit(Item), TransferLimit(GetWorld(), Item))) return Reply(EGHResult::Stale);
    const auto Result = CommitTransfer.Execute(*this, Author, [&](FGHInventorySnapshot& Next)
    {
        if (!Author.Player()) return EGHResult::Stale;
        return InventoryResult(ApplyTransfer(Next, *Totals, Item, bToChest, Amount, ExpectedRevision));
    }, [&]{ return ChestOption().Selected<AGHStorageChest>() == Target; });
    // 存取已写入内存后若落盘失败，仍回失败结果，避免客户端停在等待中。
    if (Result == EGHResult::Success && !GH::Players::CommitCharacter(Author))
        return Reply(EGHResult::Invalid);
    if (Author.Player()) Reply(Result);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(const FGHActorIntent& Intent, uint32 RequestId, uint8 Item, int32 Moved, int32 ServerRevision, EGHResult Result)
{
    if (!PendingTransfer.Accept(Intent, RequestId, GetOwner())) return;
    ConfirmedRevision = ServerRevision;
    TransferResult.Broadcast(Item, Moved, Result);
}

bool UGHInventoryComponent::ApplyMaterials(const GH::Inventory::FAmounts& Amounts, int32 ExpectedRevision, FText& Error,
    GH::Inventory::EGrant Grant, TFunctionRef<bool()> Authorized)
{
    using namespace GH::Inventory;
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || Snapshot.Revision != ExpectedRevision ||
        Snapshot.Revision == MAX_int32)
    {
        Error = NSLOCTEXT("GHInventory", "Changed", "库存已变化，请重新瞄准施工");
        return false;
    }
    if (Amounts == FAmounts{}) return Authorized();
    auto Next = Snapshot;
    const auto Plan = Next.PlanMaterials(Amounts, Grant);
    const auto Result = Plan == EChange::Success ?
        CommitSnapshot(MoveTemp(Next), ExpectedRevision, Snapshot.Layout.Version, []{}, Grant, nullptr, Authorized) : InventoryResult(Plan);
    if (Result == EGHResult::Success) return true;
    if (Result == EGHResult::Missing)
        Error = NSLOCTEXT("GHInventory", "Short", "材料不足，请先采集或从箱子取出");
    else if (Result == EGHResult::InventoryLimit)
        Error = INVTEXT("本局可用库存操作次数不足");
    else if (Result == EGHResult::DeliveryBlocked)
        Error = INVTEXT("请先移出材料，为工单成品或退料留出空间");
    else if (Result == EGHResult::Blocked || Result == EGHResult::JournalLimit || Result == EGHResult::NotReady)
        Error = INVTEXT("无法记录本次采集，资源未消耗");
    else if (Plan == EChange::NoCapacity)
        Error = NSLOCTEXT("GHInventory", "Full", "背包容量不足，可在自己建造的箱子旁按 E 存放");
    else if (Plan == EChange::NoSlot)
        Error = INVTEXT("背包没有空格，请手动合并材料或腾出格子");
    else
        Error = NSLOCTEXT("GHInventory", "Changed", "库存已变化，请重新瞄准施工");
    return false;
}
