#include "Planet/GHEquipment.h"
#include "Planet/GHPlanetCharacter.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "GameFramework/Controller.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/CommandLine.h"
#include "Net/UnrealNetwork.h"
#include <gametools/equipment/loadout.hpp>

namespace GH::Equipment
{
    using namespace GH::Pack;

    static int32 PackBonus(const FGHBagSlot& Cell)
    {
        const auto* Item = Cell.Count == 1 ? FindItem(Cell.Item()) : nullptr;
        return Item ? Item->ExtraSlots : 0;
    }

    int32 BonusSlots(TConstArrayView<FGHBagSlot> Slots)
    {
        return Slots.IsValidIndex(BackSlot) ? PackBonus(Slots[BackSlot]) : 0;
    }

    TOptional<int32> CapacityAfterChange(TConstArrayView<FGHBagSlot> Slots, int32 From, int32 To)
    {
        using namespace gametools::equipment;
        const bool bEquip = IsWearSlot(To);
        if (!ItemCatalogVersion() || Slots.Num() != Total || !Slots.IsValidIndex(From) || !Slots.IsValidIndex(To) ||
            Slots[From].Count != 1 || bEquip == IsWearSlot(From)) return {};
        if (bEquip ? WearSlot(Slots[From].Item()) != To : Slots[To].Count != 0) return {};
        Item Equipped[Wearables];
        size_t Count = 0;
        for (int32 I = 0; I < Wearables; ++I)
        {
            const auto& Cell = Slots[Cells + I];
            if (!Cell.Count) continue;
            if (Cell.Count != 1 || WearSlot(Cell.Item()) != Cells + I) return {};
            Equipped[Count++] = {Cell.InstanceId, uint64(1) << I};
        }
        const Request Change{bEquip ? gametools::equipment::Action::Equip : gametools::equipment::Action::Unequip,
            {Slots[From].InstanceId, bEquip ? uint64(1) << (To - Cells) : 0}};
        std::uint64_t Removed[1]{};
        const auto Plan = plan_change({Equipped, Count}, (1u << Wearables) - 1, Change, Removed);
        const int32 WornSlot = bEquip ? To : From;
        const auto& Previous = Slots[WornSlot];
        if (Plan.status != Status::Success || Plan.count != size_t(Previous.Count) ||
            Removed[0] != Previous.InstanceId) return {};
        if (WornSlot != BackSlot) return Cells + BonusSlots(Slots);
        return Cells + (bEquip ? PackBonus(Slots[From]) : 0);
    }
}

namespace
{
    float UseDuration(EGHHeldItem Item)
    {
        switch (Item)
        {
        case EGHHeldItem::Shovel: return .84f;
        case EGHHeldItem::Drill: return .94f;
        case EGHHeldItem::BlockGun: return .38f;
        default: return 0.f;
        }
    }
}

UGHEquipmentComponent::UGHEquipmentComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHEquipmentComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHEquipmentComponent, State, COND_SimulatedOnly);
    DOREPLIFETIME(UGHEquipmentComponent, WearMask);
    DOREPLIFETIME_CONDITION(UGHEquipmentComponent, bCarrying, COND_SimulatedOnly);
}

void UGHEquipmentComponent::SetWorn(uint8 Mask, bool bExpanded)
{
    // 低 8 位沿用穿戴部位，第 9 位控制扩容背包共用的侧袋外观。
    const uint16 Next = Mask | (bExpanded ? 0x100 : 0);
    if (GetOwner()->HasAuthority() && WearMask != Next)
    {
        WearMask = Next;
        GetOwner()->ForceNetUpdate();
    }
}

void UGHEquipmentComponent::OnRep_Worn()
{
    Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
}

bool UGHEquipmentComponent::CanEquip(EGHHeldItem Item) const
{
    if (Item == EGHHeldItem::Empty) return true;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.Mount().IsMounted()) return Pawn.Actions().Allows(EGHMotion::Equip);
    return Item == EGHHeldItem::Bow && Pawn.Mount().CanHoldBow() && Pawn.Health() > 0 &&
        Pawn.GetTraversal() == EGHTraversal::None && Pawn.Actions().Current() == EGHMotion::Idle;
}

void UGHEquipmentComponent::EquipEntry(GH::Pack::EEntry Entry)
{
    using namespace GH::Pack;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsLocallyControlled()) return;
    const int32 Version = ItemCatalogVersion();
    if (Entry != EEntry::Empty)
    {
        const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!Version || !Game || Game->Catalogs().ItemVersion() != Version) return;
    }
    if (!CanEquip(HandItem(Entry)) || !SetHeldEntry(Entry)) return;
    Pawn.ShowToolFeedback(true, FText::GetEmpty(), 0.);
    // 换装与使用请求保持在同一角色的可靠通道上。
    if (!Pawn.HasAuthority()) ServerEquip(uint8(Entry), Version, ++EquipRequest);
}

void UGHEquipmentComponent::ServerEquip_Implementation(uint8 Entry, int32 CatalogVersion, uint16 Request)
{
    using namespace GH::Pack;
    const int32 Version = ItemCatalogVersion();
    const bool bMatch = Entry == uint8(EEntry::Empty) || (Version && Version == CatalogVersion);
    const EEntry Item = EEntry(Entry);
    const bool bAccepted = bMatch && CanEquip(HandItem(Item)) &&
        (Entry == HeldEntry() || SetHeldEntry(Item));
    if (!bAccepted) ClientRestoreHands(HeldEntry(), Request);
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        UE_LOG(LogTemp, Display, TEXT("Equipment authority entry=%u version=%d accepted=%d"),
            uint32(Entry), Version, int32(bAccepted));
#endif
}

void UGHEquipmentComponent::ClientRestoreHands_Implementation(uint8 Entry, uint16 Request)
{
    // 上一次被拒的纠正不能覆盖随后已经预测的换装。
    if (Request == EquipRequest) SetHeldEntry(GH::Pack::EEntry(Entry));
}

bool UGHEquipmentComponent::SetHeldEntry(GH::Pack::EEntry Entry)
{
    using namespace GH::Pack;
    if (uint8(Entry) == State.Entry) return false;
    const auto Item = HandItem(Entry);
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const UGHInventoryComponent* Bag = nullptr;
    if (Entry != EEntry::Empty)
    {
        if (Item == EGHHeldItem::Empty) return false;
        auto* Controller = Pawn.GetController();
        Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Bag || !Bag->GetSnapshot().Layout.Has(Entry)) return false;
    }
    // 角色换装和控制器的按压分属两个通道，不能依赖取消请求先到。
    Pawn.Actions().OnHeldChange();
    StopUse();
    State.Entry = uint8(Entry);
    CachedHand = Item;
    if (Pawn.HasAuthority())
    {
        if (Bag) Equipped.ExecuteIfBound(*Bag);
        Pawn.ForceNetUpdate();
    }
    else Changed.ExecuteIfBound(Pawn);
    return true;
}

void UGHEquipmentComponent::StartUse(FVector Target)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (HeldItem() == EGHHeldItem::Empty || !Pawn->Actions().Allows(EGHMotion::Tool) || Target.ContainsNaN()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const double Duration = UseDuration(HeldItem());
    if (Duration <= 0.) return;
    const double Phase = LocalStart < 0. ? 1. : (Now-LocalStart)/Duration;
    // 连点时先完成当前挥动，避免一直卡在起手。连射可从举枪姿势直接接后坐。
    const bool bGun = HeldItem() == EGHHeldItem::BlockGun;
    if (Phase < (bGun ? .49 : .90)) return;
    InterruptGesture();
    State.Target = Target;
    LocalStart = bGun && Phase < .75 ? Now-.21*Duration : Now;
    State.Started = float(LocalStart);
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::PreviewCarry(bool bEnable)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->IsLocallyControlled() || bCarrying == bEnable) return;
    bCarrying = bEnable;
    if (!Pawn->HasAuthority()) ServerCarry(bEnable);
}

void UGHEquipmentComponent::ServerCarry_Implementation(bool bEnable)
{
    bCarrying = bEnable && CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Allows(EGHMotion::Tool);
}

void UGHEquipmentComponent::ShowGesture(EGHWorkGesture Gesture, FVector Target)
{
    if (GetNetMode() != NM_DedicatedServer || GestureSerial == MAX_int32) return;
    FGHWorkCue Cue;
    Cue.Gesture = Gesture;
    Cue.Life = CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Life();
    Cue.Id = ++GestureSerial;
    Cue.Started = GetWorld()->GetTimeSeconds();
    Cue.Target = Target;
    ReceiveGesture(Cue);
}

void UGHEquipmentComponent::ReceiveGesture_Implementation(FGHWorkCue Cue)
{
    if (GetNetMode() != NM_Client) return;
    const auto& Actions = CastChecked<AGHPlanetCharacter>(GetOwner())->Actions();
    if (!Cue.IsNew(Actions.Life(), GestureSerial)) return;
    // 即便手势被遮住、节流或已经结束，旧序号也不能再覆盖它。
    GestureSerial = Cue.Id;
    const auto* Game = GetWorld()->GetGameState();
    if (!Game || !Actions.Allows(EGHMotion::Interact)) return;
    if (Cue.Life == ActiveCue.Life && Cue.Gesture == ActiveCue.Gesture && Cue.Started - ActiveCue.Started < .40)
        return;

    const auto Id = Cue.Gesture == EGHWorkGesture::Operate ? EGHParam::AnimOperateMs :
        Cue.Gesture == EGHWorkGesture::Place ? EGHParam::AnimPlaceMs : EGHParam::AnimPickupMs;
    const float Duration = float(GH::Debug::Read(GetWorld(), Id) / 1000.);
    const double Age = FMath::Max(0., Game->GetServerWorldTimeSeconds() - Cue.Started);
    if (Age >= Duration) return;
    ActiveCue = Cue;
    GestureLength = Duration;
    GestureStart = GetWorld()->GetTimeSeconds() - Age;
}

EGHWorkGesture UGHEquipmentComponent::GetGesture(float& Age) const
{
    Age = float(GetWorld()->GetTimeSeconds() - GestureStart);
    if (Age < 0.f || Age >= GestureLength ||
        ActiveCue.Life != CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Life())
        return EGHWorkGesture::None;
    return ActiveCue.Gesture;
}

void UGHEquipmentComponent::InterruptGesture()
{
    ActiveCue.Gesture = EGHWorkGesture::None;
    if (GetOwner()->HasAuthority()) State.GestureBarrier = GestureSerial;
}

void UGHEquipmentComponent::StopUse()
{
    UseStopped.ExecuteIfBound();
    InterruptGesture();
    LocalStart = -1.;
    State.Started = -1.f;
}

void UGHEquipmentComponent::OnRep_State(const FGHHandState& Previous)
{
    if (State.Entry != Previous.Entry)
    {
        CachedHand = GH::Pack::HandItem(GH::Pack::EEntry(State.Entry));
        if (Changed.IsBound()) Changed.Execute(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    }
    // RPC 与属性可乱序。旧状态不得清掉之后才开始的手势，迟到的旧手势也不能复活。
    GestureSerial = FMath::Max(GestureSerial,State.GestureBarrier);
    if (ActiveCue.Id <= State.GestureBarrier) ActiveCue.Gesture = EGHWorkGesture::None;
    if (State.Started == Previous.Started && State.Entry == Previous.Entry) return;
    // 只在收到动作时校时。随后使用客户端单调时间，避免时钟修正导致骨骼倒放。
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds() - double(State.Started)) : 0.;
    LocalStart = State.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}

bool UGHEquipmentComponent::GetUse(float& Phase, FVector& Target) const
{
    if (LocalStart < 0.) return false;
    const double Elapsed = GetWorld()->GetTimeSeconds() - LocalStart;
    const float Duration = UseDuration(HeldItem());
    if (Elapsed < 0. || Elapsed >= Duration) return false;
    Phase = float(Elapsed / Duration);
    Target = State.Target;
    return true;
}
