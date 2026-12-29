#pragma once

#include "Components/ActorComponent.h"
#include "Inventory/GHBagSlots.h"
#include "Planet/GHHomeTerrain.h"
#include "GHEquipment.generated.h"

// 角色随身携带的常用装备。建造是单独的临时模式，进入时收起手持物。
UENUM()
enum class EGHHeldItem : uint8 { Empty, Shovel, Drill, BlockGun, Sword, Bow, Firearm };

namespace GH::Planet
{
    inline bool IsRanged(EGHHeldItem Item)
    {
        return Item == EGHHeldItem::Bow || Item == EGHHeldItem::Firearm;
    }

    inline bool CanMelee(EGHHeldItem Item)
    {
        return Item == EGHHeldItem::Empty || Item == EGHHeldItem::Sword;
    }
}

namespace GH::Equipment
{
    int32 BonusSlots(TConstArrayView<FGHBagSlot> Slots);
    // 穿戴规则决定新容量，格位移交与缩容由库存一次完成。
    TOptional<int32> CapacityAfterChange(TConstArrayView<FGHBagSlot> Slots, int32 From, int32 To);
}

class AGHPlanetCharacter;
class UGHInventoryComponent;

UENUM()
enum class EGHWorkGesture : uint8 { None, Pickup, Place, Harvest, Mine, Operate };

// 只同步一次性公共表现。角色生命代次拦截旧化身的迟到包，物品、数量和配方留在个人回执。
USTRUCT()
struct FGHWorkCue
{
    GENERATED_BODY()
    UPROPERTY() EGHWorkGesture Gesture = EGHWorkGesture::None;
    UPROPERTY() int32 Life = 0;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() double Started = 0.;
    UPROPERTY() FVector_NetQuantize Target = FVector::ZeroVector;

    bool IsNew(int32 CurrentLife, int32 LastId) const
    {
        return Gesture != EGHWorkGesture::None && Life == CurrentLife && Id > LastId;
    }
};

// 手持物和工具挥动一起复制。远程武器的姿态由射击组件同步。
USTRUCT()
struct FGHHandState
{
    GENERATED_BODY()

    // 同类变体共享动作，换装只同步实际物品编号。
    UPROPERTY()
    uint8 Entry = uint8(GH::Pack::EEntry::Empty);
    UPROPERTY()
    FVector_NetQuantize Target = FVector::ZeroVector;
    UPROPERTY()
    float Started = -1.f;
    // 最新一次换装、用工具或打断时，已经失效的手势序号上界。
    UPROPERTY()
    int32 GestureBarrier = 0;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHEquipmentComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHEquipmentComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    EGHHeldItem HeldItem() const { return CachedHand; }
    uint8 HeldEntry() const { return State.Entry; }
    void EquipEntry(GH::Pack::EEntry Entry);
    bool CanEquip(EGHHeldItem Item) const;

    uint8 Worn() const { return uint8(WearMask); }
    bool HasArmor() const
    {
        using GH::Pack::EEntry;
        return (Worn() & (1u << (int32(EEntry::Armor) - int32(EEntry::Helmet)))) != 0;
    }
    uint16 Appearance() const { return WearMask; }
    void SetWorn(uint8 Mask, bool bExpanded);

    // 只驱动表现。耐久、材料和地形仍由原来的服务端请求结算。
    void StartUse(FVector Target);
    void StopUse();
    void InterruptGesture();
    bool GetUse(float& Phase, FVector& Target) const;
    DECLARE_DELEGATE_OneParam(FChanged, AGHPlanetCharacter&);
    FChanged Changed;
    DECLARE_DELEGATE_OneParam(FEquipped, const UGHInventoryComponent&);
    FEquipped Equipped;
    FSimpleDelegate UseStopped;

    // 仅同步外观。搬运表示建造预览，不占用物品，不参与服务端判定。
    void PreviewCarry(bool bEnable);
    bool IsCarrying() const { return bCarrying; }
    void ShowGesture(EGHWorkGesture Gesture, FVector Target = FVector::ZeroVector);
    EGHWorkGesture GetGesture(float& Age) const;
    int32 GestureId() const { return ActiveCue.Id; }
    FVector GestureTarget() const { return ActiveCue.Target; }
    float GestureDuration() const { return GestureLength; }

private:
    friend class FGHDebugCombatTest;
    friend class FGHMeleeContactTest;
    friend class FGHTrainingTest;
    friend class FGHArcheryTest;
    bool SetHeldEntry(GH::Pack::EEntry Entry);
    uint16 EquipRequest = 0;
    UFUNCTION(Server, Reliable)
    void ServerEquip(uint8 Entry, int32 CatalogVersion, uint16 Request);
    UFUNCTION(Client, Reliable)
    void ClientRestoreHands(uint8 Entry, uint16 Request);

    UPROPERTY(Replicated)
    bool bCarrying = false;
    UFUNCTION(Server, Reliable)
    void ServerCarry(bool bEnable);
    UFUNCTION(NetMulticast, Unreliable)
    void ReceiveGesture(FGHWorkCue Cue);
    int32 GestureSerial = 0;
    FGHWorkCue ActiveCue;
    float GestureLength = 0.f;
    double GestureStart = 0;

    UPROPERTY(ReplicatedUsing=OnRep_Worn)
    uint16 WearMask = 255;
    UFUNCTION()
    void OnRep_Worn();

    UPROPERTY(ReplicatedUsing=OnRep_State)
    FGHHandState State;
    // 只在本地换装或收到新编号时查目录，动画每帧直接读取。
    EGHHeldItem CachedHand = EGHHeldItem::Empty;
    UFUNCTION()
    void OnRep_State(const FGHHandState& Previous);
    double LocalStart = -1.;
};

namespace GH::Planet
{
    inline TOptional<ETool> TerrainTool(EGHHeldItem Item)
    {
        switch (Item)
        {
        case EGHHeldItem::Shovel: return ETool::Fill;
        case EGHHeldItem::Drill: return ETool::Dig;
        default: return {};
        }
    }
}
