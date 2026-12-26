#include "Inventory/GHInventoryComponent.h"
#include "Combat/GHRangedWeapons.h"
#include "Inventory/GHBagReconcile.h"
#include "Inventory/GHStock.h"
#include "Inventory/WoodTransfer.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include <gametools/inventory/batch.hpp>
#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHItemRows.h"
#endif

namespace GH::Inventory
{
    static int32 TransferLimit(const UWorld* World, uint8 Item)
    {
        return int32(Debug::Read(World,Item == Wood ? EGHParam::WoodTransfer : EGHParam::MaterialTransfer));
    }

    static gametools::inventory::BatchStatus CheckAmounts(const FGHInventorySnapshot& Stock, const FAmounts& Deltas,
                                                         TArray<int32>& Result)
    {
        FAmounts Limits;
        for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Stock.Limit(I);
        Result = Stock.Bag;
        return gametools::inventory::apply_batch({Result.GetData(),size_t(Result.Num())}, Deltas, Limits);
    }
}

bool FGHInventorySnapshot::PlanMaterials(const GH::Inventory::FAmounts& Deltas, bool bCraftSurveyPack)
{
    using namespace GH::Pack;
    if (Revision <= 0 || Revision == MAX_int32 || (!bCraftSurveyPack && Deltas == GH::Inventory::FAmounts{}))
        return false;
    if (bCraftSurveyPack && Layout.Has(EEntry::SurveyPack)) return false;
    TArray<int32> NewBag;
    if (GH::Inventory::CheckAmounts(*this,Deltas,NewBag) != gametools::inventory::BatchStatus::Success) return false;
    if (!ReconcileMaterials(Layout,NewBag,bCraftSurveyPack)) return false;
    Bag = MoveTemp(NewBag);
    ++Revision;
    return true;
}

bool FGHInventorySnapshot::PlanSurveyPack(bool bEquip)
{
    using namespace GH::Pack;
    if (Revision <= 0 || Revision == MAX_int32 || bEquip == Layout.SurveyEquipped()) return false;
    const int32 From = Layout.Slots.IndexOfByPredicate([](const FGHBagSlot& Slot){
        return Slot.Item() == EEntry::SurveyPack && Slot.Count == 1;
    });
    const int32 To = bEquip ? WearSlot(EEntry::Pack) : Layout.FreeSlot();
    if (!Layout.Move(From,To,1,Layout.Version)) return false;
    ++Revision;
    return true;
}

bool UGHInventoryComponent::CommitSnapshot(FGHInventorySnapshot&& Next, int32 ExpectedRevision, int32 ExpectedLayoutVersion)
{
    if (!GetOwner()->HasAuthority() || ExpectedRevision <= 0 || ExpectedRevision == MAX_int32 ||
        ExpectedLayoutVersion <= 0 || ExpectedLayoutVersion == MAX_int32 ||
        Snapshot.Revision != ExpectedRevision || Snapshot.Layout.Version != ExpectedLayoutVersion ||
        Next.Revision != ExpectedRevision + 1) return false;
    if (Next.Layout.Version == ExpectedLayoutVersion)
    {
        if (Next.Bag != Snapshot.Bag || Next.Chest != Snapshot.Chest ||
            Next.Layout.NextInstance != Snapshot.Layout.NextInstance || Next.Layout.Slots != Snapshot.Layout.Slots ||
            (Next.Stock == Snapshot.Stock && Next.Fractions == Snapshot.Fractions)) return false;
    }
    else if (Next.Layout.Version != ExpectedLayoutVersion + 1) return false;
    Snapshot = MoveTemp(Next);
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        Pawn->Hands().SetWorn(Snapshot.Layout.Worn(),Snapshot.Layout.SurveyEquipped());
    GetOwner()->ForceNetUpdate();
    return true;
}

UGHInventoryComponent::UGHInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHInventoryComponent::RefreshLimits(EGHParam Id)
{
    if (Id != EGHParam::WoodLimit && Id != EGHParam::MaterialLimit) return;
    const int32 Wood = int32(GH::Debug::Read(GetWorld(),EGHParam::WoodLimit));
    const int32 Other = int32(GH::Debug::Read(GetWorld(),EGHParam::MaterialLimit));
    if (Wood == Snapshot.WoodLimit && Other == Snapshot.MaterialLimit) return;
    Snapshot.WoodLimit = Wood;
    Snapshot.MaterialLimit = Other;
    if (Snapshot.Revision > 0)
    {
        ++Snapshot.Revision;
        GetOwner()->ForceNetUpdate();
    }
}

void UGHInventoryComponent::BeginPlay()
{
    using namespace GH::Inventory;
    Super::BeginPlay();
    if (GetOwner()->HasAuthority() && Snapshot.Revision == 0)
    {
        if (const auto* Bow = GH::Pack::FindRanged(GH::Pack::EEntry::Bow))
            Arrows = int32(GH::Debug::Read(GetWorld(),Bow->Capacity));
        Ammo = 999; // 暂时给每个新背包一份充足的通用备弹，切枪和重生不补发。
        Snapshot.Bag.Init(0, ResourceCount);
        Snapshot.Chest.Init(0, ResourceCount);
        Snapshot.Stock.Init(0, GH::Stock::SlotCount);
        Snapshot.Fractions.Init(0, ResourceCount);
        RefreshLimits(EGHParam::WoodLimit);
        if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>())
            Store->Changed.AddUObject(this,&UGHInventoryComponent::RefreshLimits);
        Snapshot.Bag[Wood] = FMath::Min(InitialBag,Snapshot.WoodLimit);
#if WITH_DEV_AUTOMATION_TESTS
        const bool bAllItems = GetOwner()->GetNetMode() == NM_DedicatedServer &&
            FParse::Param(FCommandLine::Get(),TEXT("GHAllItems"));
        if (bAllItems)
        {
            Snapshot.Stock.Init(GH::Stock::Capacity, GH::Stock::SlotCount);
            // 测试开局保留采集和购买的空间，后续仍按正常上限结算。
            for (uint8 Item = 0; Item < ResourceCount; ++Item)
                Snapshot.Bag[Item] = FMath::Max(1, Snapshot.Limit(Item) / 2);
        }
        else if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHFullBag")))
        {
            Snapshot.Stock.Init(1024, GH::Stock::SlotCount);
            Snapshot.bFreeTerrain = true;
            for (int32 Item = 0; Item < ResourceCount; ++Item)
                Snapshot.Bag[Item] = Item == Wood ? Snapshot.WoodLimit : Snapshot.MaterialLimit;
            UE_LOG(LogTemp,Display,TEXT("GalaxyHaven full bag player=%s items=%d wood=%d stone=%d"),
                *GetOwner()->GetName(),Snapshot.Bag.Num(),Snapshot.Bag[Wood],Snapshot.Bag[Stone]);
        }
        else if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHJourneyTest")))
            Snapshot.Bag[Soil] = FMath::Min(40,Snapshot.MaterialLimit);
        if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHPlatformStock")))
        {
            // 生产联机夹具。七根并排铺台面，额外一根石材仅供现场换料报价。
            Snapshot.Stock[GH::Stock::Index(1,EGHShape::Rod2)] = 7;
            Snapshot.Stock[GH::Stock::Index(2,EGHShape::Rod2)] = 1;
        }
#endif
        Snapshot.Layout.Initialize(Snapshot.Bag);
#if WITH_DEV_AUTOMATION_TESTS
        if (bAllItems)
        {
            // 保留初始穿戴和快捷栏，只补目录中尚未获得的装备。旧镐已合入钻机。
            using namespace GH::Pack;
            auto& Layout = Snapshot.Layout;
            for (const auto& Pair : ItemCatalog().Items)
            {
                const EEntry Entry = Pair.Key;
                if (Entry == EEntry::Dig ||
                    GH::Pack::MaterialIndex(Entry) != ResourceCount || Layout.Has(Entry)) continue;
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
}

void UGHInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Arrows, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Ammo, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Snapshot, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Storage, COND_OwnerOnly);
}

void UGHInventoryComponent::SetArrows(int32 Count)
{
    Arrows = Count;
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
    {
        Pawn->Hands().Bow.bHasArrow = Count > 0;
        Pawn->ForceNetUpdate();
    }
    GetOwner()->ForceNetUpdate();
}

int32 UGHInventoryComponent::TakeAmmo(int32 Requested)
{
    if (!GetOwner()->HasAuthority() || Requested <= 0 || Ammo <= 0) return 0;
    const int32 Taken = FMath::Min(Requested,Ammo);
    Ammo -= Taken;
    GetOwner()->ForceNetUpdate();
    return Taken;
}

bool UGHInventoryComponent::SpendArrow()
{
    if (!GetOwner()->HasAuthority() || Arrows <= 0) return false;
    SetArrows(Arrows-1);
    return true;
}

void UGHInventoryComponent::ServerMakeArrows_Implementation(int32 ExpectedRevision)
{
    const auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    const auto* Bow = GH::Pack::FindRanged(GH::Pack::EEntry::Bow);
    if (!Bow || !Pawn || Pawn->HeldItem() != EGHHeldItem::Bow) return;
    const int32 Limit = int32(GH::Debug::Read(GetWorld(),Bow->Capacity));
    if (!Pawn->Actions().Allows(EGHMotion::Interact))
        return ClientRefill(INVTEXT("请在步行且未拉弓时制箭"));
    if (ExpectedRevision != Snapshot.Revision) return ClientRefill(INVTEXT("背包已变化，请重新制箭"));
    if (Arrows >= Limit) return ClientRefill(INVTEXT("箭袋已满"));
    GH::Inventory::FAmounts Cost{};
    Cost[GH::Inventory::Wood] = -int32(GH::Debug::Read(GetWorld(),Bow->Wood));
    FText Error;
    if (!ApplyMaterials(Cost,ExpectedRevision,Error)) return ClientRefill(INVTEXT("制箭失败，请检查木材和背包"));
    const int32 Added = FMath::Min(Limit-Arrows,int32(GH::Debug::Read(GetWorld(),Bow->Bundle)));
    SetArrows(Arrows+Added);
    ClientRefill(FText::Format(INVTEXT("已补充 {0} 支箭"),FText::AsNumber(Added)));
}

void UGHInventoryComponent::ClientRefill_Implementation(const FText& Message)
{
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        if (Pawn->HeldItem() == EGHHeldItem::Bow) Pawn->Hands().NotifyBow(Message);
}

void UGHInventoryComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetWorld())
        if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>()) Store->Changed.RemoveAll(this);
    if (GetOwner()->HasAuthority() && HasChest()) Storage->Destroy();
    Super::EndPlay(Reason);
}

void UGHInventoryComponent::ServerMove_Implementation(int32 From, int32 To, int32 Amount, int32 LayoutVersion)
{
    if (GH::Pack::IsWearSlot(From) || GH::Pack::IsWearSlot(To))
    {
        auto* OwnerPawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
        if (!OwnerPawn || !OwnerPawn->Actions().Allows(EGHMotion::Equip)) return;
    }
    if (!Snapshot.Layout.Move(From,To,Amount,LayoutVersion)) return;
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        Pawn->Hands().SetWorn(Snapshot.Layout.Worn(),Snapshot.Layout.SurveyEquipped());
    GetOwner()->ForceNetUpdate();
}

void UGHInventoryComponent::ServerSort_Implementation(int32 LayoutVersion)
{
    if (Snapshot.Layout.Sort(LayoutVersion)) GetOwner()->ForceNetUpdate();
}

bool UGHInventoryComponent::CanAccessChest() const
{
    if (!HasChest()) return false;
    const auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    return Pawn && Pawn->Actions().Allows(EGHMotion::Interact) && Storage->InReach(*Pawn);
}

int32 UGHInventoryComponent::ChestCost() const
{
    return int32(GH::Debug::Read(GetWorld(),EGHParam::ChestCost));
}

void UGHInventoryComponent::ServerBuildChest_Implementation(int32 ExpectedRevision, int32 ExpectedWoodCost)
{
    using namespace GH::Inventory;
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    // 调参可能只改变费用而不改变库存版本。仅按专服复核过的本次报价建造。
    const int32 WoodCost = ChestCost();
    if (!HasChest() && Pawn && Snapshot.Revision == ExpectedRevision &&
        WoodCost == ExpectedWoodCost && Snapshot.Quantity(Wood) >= WoodCost)
    {
        Storage = AGHStorageChest::Build(*Pawn);
        if (HasChest())
        {
            FAmounts Cost{};
            Cost[Wood] = -WoodCost;
            FText Error;
            if (!ApplyMaterials(Cost,ExpectedRevision,Error))
            {
                Storage->Destroy();
                Storage = nullptr;
            }
        }
    }
    UE_LOG(LogTemp,Display,TEXT("GalaxyHaven chest built=%d accessible=%d wood=%d"),
        HasChest(),CanAccessChest(),Snapshot.Quantity(Wood));
    ClientChestResult(HasChest());
}

void UGHInventoryComponent::ClientChestResult_Implementation(bool bBuilt)
{
    TransferFeedback = bBuilt ? INVTEXT("箱子已建好，靠近后按 E 打开") :
        INVTEXT("建造失败，请核对最新费用和附近的平整空地");
}

int32 UGHInventoryComponent::PreviewTransfer(uint8 Item, bool bToChest) const
{
    using namespace GH::Inventory;
    if (Item >= ResourceCount || !Snapshot.Revision || !CanAccessChest()) return 0;
    if (!bToChest && !Snapshot.CanReceiveMaterial(Item)) return 0;
    const int32 Limit = TransferLimit(GetWorld(),Item);
    return Preview(Snapshot.Quantity(Item, bToChest), Snapshot.Quantity(Item, !bToChest),
        Limit, Snapshot.Limit(Item), Limit);
}

void UGHInventoryComponent::RequestTransfer(uint8 Item, bool bToChest)
{
    const auto* Player = Cast<APlayerController>(GetOwner());
    if (!Player || !Player->IsLocalController() || IsPending() || !PreviewTransfer(Item, bToChest)) return;
    bPending = true;
    ServerTransfer(Item, bToChest, Snapshot.Revision);
}

void UGHInventoryComponent::ServerTransfer_Implementation(uint8 Item, bool bToChest, int32 ExpectedRevision)
{
    using namespace GH::Inventory;
    int32 Moved = 0;
    if (Item < ResourceCount && Snapshot.Revision > 0 && CanAccessChest())
    {
        auto Next = Snapshot;
        auto& Source = bToChest ? Next.Bag : Next.Chest;
        auto& Target = bToChest ? Next.Chest : Next.Bag;
        const int32 Limit = TransferLimit(GetWorld(),Item);
        Moved = TryMove(Source[Item], Target[Item], Next.Revision, ExpectedRevision,
            Limit, Snapshot.Limit(Item), Limit);
        if (Moved && (!Next.Layout.Reconcile(Next.Bag) ||
            !CommitSnapshot(MoveTemp(Next),ExpectedRevision,Snapshot.Layout.Version))) Moved = 0;
    }
    ClientTransferResult(Item, Moved, Snapshot.Revision);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(uint8 Item, int32 Moved, int32 ServerRevision)
{
    using namespace GH::Inventory;
    TransferFeedback = Moved && Item < ResourceCount ?
        FText::FromString(FString::Printf(TEXT("已转移 %d 份%s"), Moved, GH::Inventory::MaterialName(Item))) :
        NSLOCTEXT("GHInventory", "Stale", "库存已变化，请重试");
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
    using namespace gametools::inventory;
    if (Amounts == FAmounts{}) return true;
    TArray<int32> NewBag;
    const auto Result = CheckAmounts(Snapshot,Amounts,NewBag);
    if (Result != BatchStatus::Success)
    {
        Error = Result == BatchStatus::InsufficientSource ?
            NSLOCTEXT("GHInventory", "Short", "材料不足，请先采集或从箱子取出") :
            NSLOCTEXT("GHInventory", "Full", "背包容量不足，可在自己建造的箱子旁按 E 存放");
        return false;
    }
    if (!Snapshot.Layout.Reconcile(NewBag))
    {
        Error = INVTEXT("背包没有空格，请手动合并材料或腾出格子");
        return false;
    }
    Snapshot.Bag = MoveTemp(NewBag);
    ++Snapshot.Revision;
    GetOwner()->ForceNetUpdate();
    return true;
}
