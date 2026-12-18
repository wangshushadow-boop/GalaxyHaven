#include "Inventory/GHInventoryComponent.h"
#include "Inventory/WoodTransfer.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include <gametools/inventory/batch.hpp>

UGHInventoryComponent::UGHInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHInventoryComponent::BeginPlay()
{
    using namespace GH::Inventory;
    Super::BeginPlay();
    if (GetOwner()->HasAuthority() && Snapshot.Revision == 0)
    {
        Snapshot.Bag.Init(0, ResourceCount);
        Snapshot.Chest.Init(0, ResourceCount);
        Snapshot.Bag[Wood] = InitialBag;
#if WITH_DEV_AUTOMATION_TESTS
        // 测试服只在玩家首次获得库存时填满背包，后续建造仍按实际用量扣料。
        if (GetOwner()->GetNetMode() == NM_DedicatedServer && FParse::Param(FCommandLine::Get(),TEXT("GHFullBag")))
        {
            Snapshot.bFreeTerrain = true;
            for (int32 Item = 0; Item < ResourceCount; ++Item)
                Snapshot.Bag[Item] = Resources[Item].Capacity;
            UE_LOG(LogTemp,Display,TEXT("GalaxyHaven full bag player=%s items=%d wood=%d stone=%d"),
                *GetOwner()->GetName(),Snapshot.Bag.Num(),Snapshot.Bag[Wood],Snapshot.Bag[Stone]);
        }
        else if (FParse::Param(FCommandLine::Get(),TEXT("GHBlockTestStone"))) Snapshot.Bag[Stone] = 2;
#endif
        Snapshot.Layout.Initialize(Snapshot.Bag);
        Snapshot.Revision = 1;
    }
}

void UGHInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Snapshot, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHInventoryComponent, Storage, COND_OwnerOnly);
}

void UGHInventoryComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()->HasAuthority() && HasChest()) Storage->Destroy();
    Super::EndPlay(Reason);
}

void UGHInventoryComponent::ServerMove_Implementation(int32 From, int32 To, int32 Amount, int32 LayoutVersion)
{
    if (!Snapshot.Layout.Move(From,To,Amount,LayoutVersion)) return;
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        Pawn->Hands().SetWorn(Snapshot.Layout.Worn());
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
    return Pawn && Storage->InReach(*Pawn);
}

void UGHInventoryComponent::ServerBuildChest_Implementation(int32 ExpectedRevision)
{
    using namespace GH::Inventory;
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!HasChest() && Pawn && Snapshot.Revision == ExpectedRevision && Snapshot.Quantity(Wood) >= 2)
    {
        Storage = AGHStorageChest::Build(*Pawn);
        if (HasChest())
        {
            FAmounts Cost{};
            Cost[Wood] = -2;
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
    TransferFeedback = bBuilt ? INVTEXT("箱子已建好，靠近后按 E 打开") : INVTEXT("需要 2 份木材和附近的平整空地");
}

int32 UGHInventoryComponent::PreviewTransfer(uint8 Item, bool bToChest) const
{
    using namespace GH::Inventory;
    if (Item >= ResourceCount || !Snapshot.Revision || !CanAccessChest()) return 0;
    const auto& Def = Resources[Item];
    return Preview(Snapshot.Quantity(Item, bToChest), Snapshot.Quantity(Item, !bToChest),
        Def.TransferLimit, Snapshot.Limit(Item), Def.TransferLimit);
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
        auto& Source = bToChest ? Snapshot.Bag : Snapshot.Chest;
        auto& Target = bToChest ? Snapshot.Chest : Snapshot.Bag;
        const auto& Def = Resources[Item];
        Moved = TryMove(Source[Item], Target[Item], Snapshot.Revision, ExpectedRevision,
            Def.TransferLimit, Snapshot.Limit(Item), Def.TransferLimit);
        if (Moved)
        {
            Snapshot.Layout.Reconcile(Snapshot.Bag);
            GetOwner()->ForceNetUpdate();
        }
    }
    ClientTransferResult(Item, Moved, Snapshot.Revision);
}

void UGHInventoryComponent::ClientTransferResult_Implementation(uint8 Item, int32 Moved, int32 ServerRevision)
{
    using namespace GH::Inventory;
    TransferFeedback = Moved && Item < ResourceCount ?
        FText::FromString(FString::Printf(TEXT("已转移 %d 份%s"), Moved, Resources[Item].Name)) :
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
    FAmounts Limits;
    for (int32 I = 0; I < ResourceCount; ++I) Limits[I] = Snapshot.Limit(I);
    using namespace gametools::inventory;
    const auto Result = apply_batch({Snapshot.Bag.GetData(), size_t(Snapshot.Bag.Num())}, Amounts, Limits);
    if (Result != BatchStatus::Success)
    {
        Error = Result == BatchStatus::InsufficientSource ?
            NSLOCTEXT("GHInventory", "Short", "泥土和石材不足，请先挖掘或从箱子取出") :
            NSLOCTEXT("GHInventory", "Full", "背包容量不足，可在自己建造的箱子旁按 E 存放");
        return false;
    }
    Snapshot.Layout.Reconcile(Snapshot.Bag);
    ++Snapshot.Revision;
    GetOwner()->ForceNetUpdate();
    return true;
}
