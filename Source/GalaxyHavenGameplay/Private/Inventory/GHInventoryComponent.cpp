#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHInventoryPlacement.h"
#include "Combat/GHRangedWeapons.h"
#include "Inventory/WoodTransfer.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include <gametools/inventory/batch.hpp>
#include <gametools/inventory/slots.hpp>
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

bool FGHInventorySnapshot::CanDeliver(TConstArrayView<int32> Amounts) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    const int32 Left = ChangesLeft();
    if (Left >= Cells + MaxBonusCells) return true;
    if (Left < 0 || Amounts.Num() != MaterialCount() || Layout.Slots.Num() != Total) return false;
    if (CanDeliverByClearing(Amounts)) return true;

    // 整理可一次合并多堆，只占一个格位版本。先保留原有逐堆方案，再试算整理后的剩余步骤。
    auto Sorted = *this;
    return Sorted.Layout.Sort(Layout.Version) == EChange::Success && Sorted.CanDeliverByClearing(Amounts);
}

bool FGHInventorySnapshot::CanDeliverByClearing(TConstArrayView<int32> Amounts) const
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    using namespace gametools::inventory;
    const int32 Left = ChangesLeft();
    if (!Left || !Layout.NextInstance || Layout.NextInstance > MAX_uint64 - ResourceCount)
    {
        // 不能再腾格时，直接沿用领取规划，同时复核新堆的实例编号。
        FAmounts Delta{};
        for (int32 I = 0; I < Amounts.Num(); ++I) Delta[I] = Amounts[I];
        FGHBagLayout Candidate;
        return PrepareMaterials(Layout.Materials(), Delta, EGrant::Delivery, Candidate) == EChange::Success;
    }

    // 只考察能清理的普通格和空格。穿戴格、锁定的扩展格和固定建造工具不能用于交付。
    Slot Bag[Cells + MaxBonusCells];
    size_t Size = 0;
    const int32 Capacity = Layout.Capacity();
    for (int32 I = 0; I < Capacity; ++I)
    {
        const auto& Cell = Layout.Slots[BagSlot(I)];
        if (!Cell.Count || CanDrop(Cell.Item()))
            Bag[Size++] = {Cell.Type, Cell.Count, Cell.InstanceId, MaterialIndex(Cell.Item()) != ResourceCount};
    }
    Incoming Gains[ResourceCount];
    size_t Count = 0;
    const auto Entries = MaterialEntries();
    for (int32 I = 0; I < Amounts.Num(); ++I)
        if (Amounts[I]) Gains[Count++] = {uint8(Entries[I]), Amounts[I], Limit(I)};
    const auto Needed = minimum_clears({Bag, Size}, {Gains, Count});
    return Count && Needed && *Needed <= size_t(Left);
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

GH::Inventory::EChange UGHInventoryComponent::ChangeInventory(TFunctionRef<GH::Inventory::EChange()> Change)
{
    using namespace GH::Inventory;
    if (!Snapshot.NeedsDeliveryCheck() || !DeliveryCheck.IsBound()) return Change();

    // 只在此处变更库存本身，地上物、设备状态和网络通知须在成功之后发布。
    auto Before = Snapshot;
    const auto Result = Change();
    if (Result != EChange::Success) return Result;
    const auto Status = CheckDelivery(Snapshot);
    if (Status != EChange::Success) Snapshot = MoveTemp(Before);
    return Status;
}

GH::Inventory::EChange UGHInventoryComponent::CheckDelivery(const FGHInventorySnapshot& Next) const
{
    using GH::Inventory::EChange;
    if (Next.NeedsDeliveryCheck() && DeliveryCheck.IsBound() && !DeliveryCheck.Execute(Next))
        return EChange::DeliveryBlocked;
    return EChange::Success;
}

EGHResult UGHInventoryComponent::CommitSnapshot(FGHInventorySnapshot&& Next, int32 ExpectedRevision, int32 ExpectedLayoutVersion,
    TFunctionRef<void()> CommitRelated, GH::Inventory::EGrant Grant)
{
    using namespace GH::Inventory;
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || ExpectedRevision == MAX_int32 ||
        ExpectedLayoutVersion <= 0 || ExpectedLayoutVersion == MAX_int32 ||
        Snapshot.Revision != ExpectedRevision || Snapshot.Layout.Version != ExpectedLayoutVersion ||
        Next.Revision != ExpectedRevision + 1 || Next.Layout.Version != ExpectedLayoutVersion + 1) return EGHResult::Stale;
    if (Grant != EGrant::Delivery)
    {
        if (Next.ChangesLeft() < 0) return InventoryResult(EChange::Exhausted);
        const auto Status = CheckDelivery(Next);
        if (Status != EChange::Success) return InventoryResult(Status);
    }
    Snapshot = MoveTemp(Next);
    CommitRelated();
    PublishLayout();
    return EGHResult::Success;
}

AGHPlanetCharacter* UGHInventoryComponent::OwnerCharacter() const
{
    auto* Pawn = Snapshot.Revision ? CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>() : nullptr;
    return IsValid(Pawn) && Pawn->GetController() == GetOwner() ? Pawn : nullptr;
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
    if (Snapshot.Revision && Result == GH::Inventory::EChange::Success) GetOwner()->ForceNetUpdate();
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
    Ammo = Saved.Ammo;
    Storage = Saved.Storage.Get();
    Saved = {};
    if (Storage) Storage->SetOwner(GetOwner());
    RefreshLimits(EGHParam::WoodLimit);
    if (!Snapshot.Revision)
    {
        if (const auto* Bow = GH::Pack::FindRanged(GH::Pack::EEntry::Bow))
            Ammo.Arrows = int32(GH::Debug::Read(GetWorld(),Bow->Capacity));
        Ammo.Reserve = 999;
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
    DeliveryCheck.Unbind();
    WearChanged.Unbind();
    ArrowAvailabilityChanged.Unbind();
    if (HasChest() && Storage->GetOwner() == GetOwner()) Storage->SetOwner(nullptr);
    Out = {MoveTemp(Snapshot), Ammo, Storage.Get()};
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
    if (!GetOwner()->HasAuthority() || !Snapshot.Revision || Index < 0 || Index >= int32(UE_ARRAY_COUNT(Ammo.Spent)) ||
        Spent < 0 || Spent > MAX_uint8 || Loaded < 0 || Loaded > Ammo.Reserve) return false;
    Ammo.Spent[Index] = uint8(Spent);
    Ammo.Reserve -= Loaded;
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

int32 UGHInventoryComponent::MakeArrows(int32 ExpectedRevision, int32 WoodCost, int32 Bundle, int32 Capacity)
{
    using namespace gametools::inventory;
    if (!GetOwner()->HasAuthority() || ExpectedRevision != Snapshot.Revision || WoodCost <= 0) return 0;
    const auto Plan = plan_transfer(Bundle, Ammo.Arrows, Capacity, Bundle, TransferPolicy::AllowPartial);
    if (Plan.status != TransferStatus::Success) return 0;
    GH::Inventory::FAmounts Cost{};
    Cost[GH::Inventory::Wood] = -WoodCost;
    if (ChangeInventory([&] { return Snapshot.PlanMaterials(Cost); }) != GH::Inventory::EChange::Success) return 0;
    const bool bEmpty = Ammo.Arrows == 0;
    Ammo.Arrows += Plan.quantity;
    if (bEmpty) ArrowAvailabilityChanged.ExecuteIfBound(true);
    GetOwner()->ForceNetUpdate();
    return Plan.quantity;
}

void UGHInventoryComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetWorld())
        if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>()) Store->Changed.RemoveAll(this);
    Super::EndPlay(Reason);
}

void UGHInventoryComponent::ServerMove_Implementation(int32 From, int32 To, int32 Amount, int32 LayoutVersion)
{
    if (GH::Pack::IsWearSlot(From) || GH::Pack::IsWearSlot(To))
    {
        const auto* Pawn = OwnerCharacter();
        if (!Pawn || !Pawn->Hands().CanChangeWearables())
            return ClientMoveRejected(EGHResult::Blocked);
    }
    const auto Result = GH::Inventory::InventoryResult(ChangeInventory([&]
    {
        return Snapshot.MoveSlot(From, To, Amount, LayoutVersion);
    }));
    if (Result == EGHResult::Success) PublishLayout();
    else ClientMoveRejected(Result);
}

void UGHInventoryComponent::ClientMoveRejected_Implementation(EGHResult Reason)
{
    MoveFailure = Reason;
}

void UGHInventoryComponent::ServerSort_Implementation(int32 LayoutVersion)
{
    using namespace GH::Inventory;
    if (!Snapshot.Revision) return;
    const auto Result = InventoryResult(ChangeInventory([&] { return Snapshot.Layout.Sort(LayoutVersion); }));
    if (Result == EGHResult::Success) GetOwner()->ForceNetUpdate();
    else ClientMoveRejected(Result);
}

GH::Interaction::FOption UGHInventoryComponent::ChestOption(FGHChestPreview* Out) const
{
    using namespace GH::Inventory;
    GH::Interaction::FOption Option(GH::Interaction::EVerb::OpenChest);
    if (const auto* Pawn = OwnerCharacter())
        Option.Consider(*Pawn, Storage.Get(), {EGHParam::ChestReach}, [&]
        {
            if (Storage->GetOwner() != GetOwner()) return EGHResult::Stale;
            return Storage->IsAreaActive() ? EGHResult::Success : EGHResult::NotReady;
        });
    if (!Out) return Option;
    *Out = {};
    if (!Option.Available()) return Option;
    const auto Totals = Snapshot.Layout.Materials();
    if (!Totals || Snapshot.Chest.Num() != MaterialCount()) return Option;
    Out->Held = *Totals;
    const bool bTransfer = Snapshot.CanTransfer();
    const bool bFree = Snapshot.Layout.FreeSlot() != INDEX_NONE;
    for (uint8 Item = 0; Item < Snapshot.Chest.Num(); ++Item)
    {
        const int32 Held = (*Totals)[Item], Stored = Snapshot.Chest[Item];
        Out->Stored[Item] = Stored;
        if (!bTransfer || (!Held && !Stored)) continue;
        const int32 Batch = TransferLimit(GetWorld(), Item), Limit = Snapshot.Limit(Item);
        if (Held) Out->Deposit[Item] = Preview(Held, Stored, Batch, Limit, Batch);
        if (Stored && (Held || bFree)) Out->Withdraw[Item] = Preview(Stored, Held, Batch, Limit, Batch);
    }
    return Option;
}

int32 UGHInventoryComponent::ChestCost() const
{
    return int32(GH::Debug::Read(GetWorld(),EGHParam::ChestCost));
}

EGHResult UGHInventoryComponent::BuildChest(int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    using namespace GH::Inventory;
    using R = EGHResult;
    auto* Pawn = OwnerCharacter();
    if (!Pawn || ExpectedRevision != Snapshot.Revision || ExpectedWoodCost != ChestCost()) return R::Stale;
    if (HasChest()) return R::Already;
    FGHInventoryPlacement Plan(*this);
    FAmounts Cost{};
    Cost[Wood] = -ExpectedWoodCost;
    if (auto Result = Plan.Next.PlanMaterials(Cost); Result != EChange::Success) return InventoryResult(Result);
    const auto Site = AGHStorageChest::FindSite(*Pawn);
    if (!Site) return R::Blocked;
    return Plan.Commit<AGHStorageChest>(*Pawn, *Site, [&]{ return !HasChest() && ChestCost() == ExpectedWoodCost; },
        [&](AGHStorageChest& Chest)
        {
            Storage = &Chest;
            Chest.SetOwner(GetOwner());
        });
}

void UGHInventoryComponent::ServerBuildChest_Implementation(int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    const auto Result = BuildChest(ExpectedRevision, ExpectedWoodCost);
    UE_LOG(LogTemp,Display,TEXT("GalaxyHaven chest built=%d accessible=%d wood=%d"),
        Result == EGHResult::Success,ChestOption().Available(),Snapshot.Quantity(GH::Inventory::Wood));
    ClientChestResult(Result);
}

void UGHInventoryComponent::ClientChestResult_Implementation(EGHResult Result)
{
    if (Result == EGHResult::Success) TransferFeedback = INVTEXT("箱子已建好，靠近后按 E 打开");
    else if (Result == EGHResult::Blocked) TransferFeedback = INVTEXT("建造失败，请检查附近是否有平整空地");
    else TransferFeedback = GH::Interaction::Failure(GH::Interaction::EVerb::OpenChest, Result);
}

void UGHInventoryComponent::RequestTransfer(uint8 Item, bool bToChest)
{
    const auto* Player = Cast<APlayerController>(GetOwner());
    if (!Player || !Player->IsLocalController() || IsPending()) return;
    FGHChestPreview Current;
    if (!ChestOption(&Current).Available() || !Current.Amount(Item, bToChest)) return;
    bPending = true;
    ServerTransfer(Item, bToChest, Snapshot.Revision);
}

void UGHInventoryComponent::ServerTransfer_Implementation(uint8 Item, bool bToChest, int32 ExpectedRevision)
{
    using namespace GH::Inventory;
    if (!Snapshot.Revision) return;
    int32 Moved = 0;
    auto Result = ChestOption().Status();
    if (auto Totals = Snapshot.Layout.Materials(); Result == EGHResult::Success && Totals &&
        GetOwner()->HasAuthority() && Item < MaterialCount() && Snapshot.CanTransfer())
    {
        int32& Held = (*Totals)[Item];
        int32 Stored = Snapshot.Chest[Item];
        int32 Revision = Snapshot.Revision;
        const int32 Limit = TransferLimit(GetWorld(),Item);
        Moved = TryMove(bToChest ? Held : Stored, bToChest ? Stored : Held,
            Revision, ExpectedRevision, Limit, Snapshot.Limit(Item), Limit);
        if (Moved)
        {
            Result = InventoryResult(ChangeInventory([&]
            {
                const auto Changed = Snapshot.Layout.Reconcile(*Totals);
                if (Changed != EChange::Success) return Changed;
                Snapshot.Chest[Item] = Stored;
                Snapshot.Revision = Revision;
                return EChange::Success;
            }));
            if (Result == EGHResult::Success) GetOwner()->ForceNetUpdate();
            else Moved = 0;
        }
    }
    if (!Moved && Result == EGHResult::Success) Result = EGHResult::Stale;
    ClientTransferResult(Item, Moved, Snapshot.Revision, Result);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(uint8 Item, int32 Moved, int32 ServerRevision, EGHResult Result)
{
    using namespace GH::Inventory;
    TransferFeedback = Moved && Item < MaterialCount() ?
        FText::FromString(FString::Printf(TEXT("已转移 %d 份%s"), Moved, GH::Inventory::MaterialName(Item))) :
        GH::Interaction::Failure(GH::Interaction::EVerb::OpenChest, Result);
    ConfirmedRevision = ServerRevision;
    bPending = false;
}

bool UGHInventoryComponent::ApplyMaterials(const GH::Inventory::FAmounts& Amounts, int32 ExpectedRevision, FText& Error)
{
    using namespace GH::Inventory;
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || Snapshot.Revision != ExpectedRevision ||
        Snapshot.Revision == MAX_int32)
    {
        Error = NSLOCTEXT("GHInventory", "Changed", "库存已变化，请重新瞄准施工");
        return false;
    }
    if (Amounts == FAmounts{}) return true;
    const auto Result = ChangeInventory([&] { return Snapshot.PlanMaterials(Amounts); });
    if (Result == EChange::Success)
    {
        GetOwner()->ForceNetUpdate();
        return true;
    }
    if (Result == EChange::Insufficient)
        Error = NSLOCTEXT("GHInventory", "Short", "材料不足，请先采集或从箱子取出");
    else if (Result == EChange::Exhausted)
        Error = INVTEXT("本局库存操作次数已达上限");
    else if (Result == EChange::DeliveryBlocked)
        Error = INVTEXT("请先移出材料，为工单成品或退料留出空间");
    else if (Result == EChange::NoCapacity)
        Error = NSLOCTEXT("GHInventory", "Full", "背包容量不足，可在自己建造的箱子旁按 E 存放");
    else if (Result == EChange::NoSlot)
        Error = INVTEXT("背包没有空格，请手动合并材料或腾出格子");
    else
        Error = NSLOCTEXT("GHInventory", "Changed", "库存已变化，请重新瞄准施工");
    return false;
}
