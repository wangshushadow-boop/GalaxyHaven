#include "Planet/GHEquipment.h"
#include "Planet/GHPlanetCharacter.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/CommandLine.h"
#include "Net/UnrealNetwork.h"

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
    if ((GH::Planet::IsRanged(Item) && !Pawn.Ranged()) ||
        (GH::Planet::TerrainTool(Item).IsSet() && !Pawn.TerrainTool()) ||
        (Item == EGHHeldItem::BlockGun && !Pawn.Construction())) return false;
    if (!Pawn.IsMounted()) return Pawn.Actions().Allows(EGHMotion::Equip);
    return Item == EGHHeldItem::Bow && Pawn.Mount()->CanHoldBow() && Pawn.Health() > 0 &&
        Pawn.GetTraversal() == EGHTraversal::None && Pawn.Actions().Current() == EGHMotion::Idle;
}

bool UGHEquipmentComponent::CanChangeWearables() const
{
    // 换手持物可以主动收弓，穿脱装备不能中断或绕过蓄弓。
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    return Pawn.HasAuthority() && !Pawn.IsDrawingBow() && Pawn.Actions().Allows(EGHMotion::Equip);
}

void UGHEquipmentComponent::EquipEntry(GH::Pack::EEntry Entry)
{
    using namespace GH::Pack;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.CanSendInput()) return;
    const int32 Version = ItemCatalogVersion();
    if (Entry != EEntry::Empty)
    {
        const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!Version || !Game || Game->Catalogs().ItemVersion() != Version) return;
    }
    const FGHActionEpoch Epoch(Pawn);
    if (!CanEquip(HandItem(Entry)) || !SetHeldEntry(Entry) || !Epoch.Matches(Pawn)) return;
    Pawn.ShowToolFeedback(true, FText::GetEmpty(), 0.);
    // 零号保留给手持同步，换装序号回绕也不能占用。
    if (!++EquipRequest) ++EquipRequest;
    ServerEquip(Epoch, uint8(Entry), Version, EquipRequest);
}

void UGHEquipmentComponent::ServerEquip_Implementation(const FGHActionEpoch& Epoch, uint8 Entry, int32 CatalogVersion, uint16 Request)
{
    using namespace GH::Pack;
    const int32 Version = ItemCatalogVersion();
    if (!Request || !Epoch.Matches(*CastChecked<AGHPlanetCharacter>(GetOwner()))) return;
    const bool bMatch = Entry == uint8(EEntry::Empty) || (Version && Version == CatalogVersion);
    const EEntry Item = EEntry(Entry);
    const bool bAccepted = bMatch && CanEquip(HandItem(Item)) &&
        (Entry == HeldEntry() || SetHeldEntry(Item));
    if (!bAccepted) ClientRestoreHands(Epoch, HeldEntry(), Request);
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        UE_LOG(LogTemp, Display, TEXT("Equipment authority entry=%u version=%d accepted=%d"),
            uint32(Entry), Version, int32(bAccepted));
#endif
}

void UGHEquipmentComponent::ClientRestoreHands_Implementation(const FGHActionEpoch& Epoch, uint8 Entry, uint16 Request)
{
    // 上一次被拒的纠正不能覆盖随后已经预测的换装。
    if (Request == EquipRequest && Epoch.Matches(*CastChecked<AGHPlanetCharacter>(GetOwner())))
        SetHeldEntry(GH::Pack::EEntry(Entry));
}

bool UGHEquipmentComponent::SetHeldEntry(GH::Pack::EEntry Entry)
{
    using namespace GH::Pack;
    if (Entry == EEntry::Empty) return ApplyHeldEntry(Entry, nullptr);
    const auto* Bag = UGHInventoryComponent::ForPlayer(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    return Bag && Bag->GetSnapshot().Layout.Has(Entry) && ApplyHeldEntry(Entry, Bag);
}

bool UGHEquipmentComponent::EquipLoadout(GH::Pack::EEntry Entry, TConstArrayView<uint8> Wear)
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto Item = GH::Pack::HandItem(Entry);
    if (!Pawn.IsCombatAI() || !GH::Planet::CanMelee(Item) || !CanEquip(Item) || !CanChangeWearables()) return false;
    TOptional<FGHBagLayout> Layout;
    if (!Wear.IsEmpty())
    {
        Layout = FGHInventorySnapshot::PlanLoadout(Wear);
        if (!Layout) return false;
    }
    if (uint8(Entry) != HeldEntry() && !ApplyHeldEntry(Entry, nullptr)) return false;
    SetWorn(Layout ? Layout->Worn() : 0, Layout && Layout->BonusSlots() > 0);
    return true;
}

void UGHEquipmentComponent::ReleaseEquipment()
{
    EquipRequest = 0;
    // 接管者不再接收模拟代理的手持复制。直接清除旁观姿态，不能触发旧按压或拉弓的取消 RPC。
    if (!GetOwner()->HasAuthority())
    {
        const auto Previous = Pose();
        Prediction.Emplace();
        InterruptGesture();
        return OnRep_State(Previous);
    }
    ApplyHeldEntry(GH::Pack::EEntry::Empty, nullptr);
    State.bCarrying = false;
    SyncCarry();
    // AI 接管从空装开始。玩家和无控制器的场景角色保留基础装束。
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const bool bAI = Pawn.GetController() && !Pawn.IsPlayerControlled();
    SetWorn(bAI ? 0 : GetDefault<UGHEquipmentComponent>()->Worn(), false);
}

void UGHEquipmentComponent::LoseControl()
{
    if (!Prediction) return;
    const auto Previous = *Prediction;
    Prediction.Reset();
    OnRep_State(Previous);
}

void UGHEquipmentComponent::ResetUse()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    Pose().bCarrying = false;
    StopUse();
    SyncCarry();
    if (Pawn.HasAuthority()) return;
    // 换绑或复活时，按新代次对齐专服手持物。后续预测优先于这次纠正。
    EquipRequest = 0;
    if (Pawn.CanSendInput()) ServerSyncHands(FGHActionEpoch(Pawn));
}

void UGHEquipmentComponent::ServerSyncHands_Implementation(const FGHActionEpoch& Epoch)
{
    if (Epoch.Matches(*CastChecked<AGHPlanetCharacter>(GetOwner())))
        ClientRestoreHands(Epoch, HeldEntry(), 0);
}

bool UGHEquipmentComponent::ApplyHeldEntry(GH::Pack::EEntry Entry, const UGHInventoryComponent* Bag)
{
    if (uint8(Entry) == HeldEntry()) return false;
    const auto Item = GH::Pack::HandItem(Entry);
    if (Entry != GH::Pack::EEntry::Empty && Item == EGHHeldItem::Empty) return false;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    // 角色换装和控制器的按压分属两个通道，不能依赖取消请求先到。
    Pawn.Actions().OnHeldChange();
    StopUse();
    Pose().Entry = uint8(Entry);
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
    Pose().Target = Target;
    LocalStart = bGun && Phase < .75 ? Now-.21*Duration : Now;
    Pose().Started = float(LocalStart);
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
}

bool UGHEquipmentComponent::IsCarrying() const
{
    if (Prediction) return Prediction->bCarrying;
    if (const auto* Owner = GetOwner(); Owner && Owner->HasAuthority())
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Owner);
        return Pawn && Pawn->Construction() && Pawn->Construction()->InBuildSession() &&
            Pawn->Actions().Allows(EGHMotion::Tool);
    }
    return State.bCarrying;
}

void UGHEquipmentComponent::SyncCarry()
{
    if (!GetOwner()->HasAuthority()) return;
    const bool bNext = IsCarrying();
    if (State.bCarrying == bNext) return;
    State.bCarrying = bNext;
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::PreviewCarry(bool bEnable)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->CanSendInput() || IsCarrying() == bEnable) return;
    Pose().bCarrying = bEnable;
    ServerCarry(FGHActionEpoch(*Pawn));
}

void UGHEquipmentComponent::ServerCarry_Implementation(const FGHActionEpoch& Epoch)
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Pawn)) return;
    SyncCarry();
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
    Pose().Started = -1.f;
}

void UGHEquipmentComponent::OnRep_State(const FGHHandState& Previous)
{
    const auto& Active = Pose();
    if (Active.Entry != Previous.Entry)
    {
        CachedHand = GH::Pack::HandItem(GH::Pack::EEntry(Active.Entry));
        if (Changed.IsBound()) Changed.Execute(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    }
    // RPC 与属性可乱序。旧状态不得清掉之后才开始的手势，迟到的旧手势也不能复活。
    GestureSerial = FMath::Max(GestureSerial,Active.GestureBarrier);
    if (ActiveCue.Id <= Active.GestureBarrier) ActiveCue.Gesture = EGHWorkGesture::None;
    if (Active.Started == Previous.Started && Active.Entry == Previous.Entry) return;
    // 只在收到动作时校时。随后使用客户端单调时间，避免时钟修正导致骨骼倒放。
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds() - double(Active.Started)) : 0.;
    LocalStart = Active.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}

bool UGHEquipmentComponent::GetUse(float& Phase, FVector& Target) const
{
    if (LocalStart < 0.) return false;
    const double Elapsed = GetWorld()->GetTimeSeconds() - LocalStart;
    const float Duration = UseDuration(HeldItem());
    if (Elapsed < 0. || Elapsed >= Duration) return false;
    Phase = float(Elapsed / Duration);
    Target = Pose().Target;
    return true;
}
