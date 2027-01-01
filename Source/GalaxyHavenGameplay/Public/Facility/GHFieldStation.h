#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Planet/GHRegionPresence.h"
#include "Interaction/GHInteraction.h"
#include "Resource/GHHarvest.h"
#include "GHFieldStation.generated.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGameStateBase;
class UGHPlayerSession;
struct FGHJournal;
namespace GH::Building { struct FPiece; }

UENUM()
enum class EGHStationSite : uint8 { Private, Service, Port, Training };

// 同一地表的公共营地与个人设施。库存、工单明细和掉落不在公共 Actor 上。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHFieldStation : public AActor
{
    GENERATED_BODY()
public:
    AGHFieldStation();
    static bool Prepare(UWorld& World);
    static bool Ready(UWorld& World);
    static AGHFieldStation* StationAt(const UWorld& World, EGHStationSite Site);
    static bool AtPort(const APawn& Player);
    static bool AtTraining(const APawn& Player);
    static AGHFieldStation* Nearby(const APawn& Player);
    EGHStationSite Site() const { return SiteId; }
    static double PublicReachCm(EGHStationSite Site) { return Site == EGHStationSite::Port ? 250. : 500.; }
    double ReachCm() const;
    bool InRange(const APawn& Player) const;
    DECLARE_DELEGATE_TwoParams(FOnDisplay, AGHFieldStation&, bool /*只更新运转*/);
    FOnDisplay Display;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY(Replicated) int32 Revision = 1;
    UPROPERTY(ReplicatedUsing=RefreshWorkArea) int32 FloorId = 0;
    UPROPERTY(Replicated) int32 FacilityId = 0;
    static constexpr double WorkHeight = 65.;
    static FVector WorkExtent() { return FVector(70,55,60); }
    // 安装面可能晚于激活复制。订阅两种外观和作业区的并集，换型无须重新触发区域事件。
    static FBox LocalRegionBounds()
    {
        const FBox Model(FVector(-76,-49,-19), FVector(76,49,173));
        return Model + FBox::BuildAABB(FVector(0,0,WorkHeight), WorkExtent());
    }
    // 选址只产生候选台面。施工和服役都需要校验整个足迹的实际接地覆盖。
    static TOptional<FTransform> MillPose(const GH::Building::FPiece& Base);
    static bool MillSupport(const FTransform& Pose, TConstArrayView<GH::Building::FPiece> Parts, TArray<int32>& Supports);
    // 私人工位的持久编号由专服分配，重启后用其绑定当前操作者，绝不保存连接指针。
    int32 WorkplaceId = 0;
    bool SerializeMill(FArchive& Archive);
    const FTransform& MountPose() const { return MillMount; }
    void SetMillFloor(UGHPlayerSession& Session, int32 Id, int32 DefinitionId, TArray<int32> Supports);
    bool IsAreaActive() const { return Presence->IsPresent(); }
    EGHResult SummonBeast(AGHPlanetCharacter& Player, int32 MonsterId);
    UPROPERTY(Replicated) TObjectPtr<AGHTrainingBeast> Beast;
    bool IsOperating() const { return OperatingSince >= 0.; }
    double OperationStart() const { return OperatingSince; }
    bool InReach(const APawn& Player) const;
    bool SupportsRecipe(int32 RequiredFacility) const { return !RequiredFacility || RequiredFacility == FacilityId; }
    bool Serves(const UGHPlayerSession& Session) const;
    void BindOperator(UGHPlayerSession& Session, bool bProtected);
    void ReleaseOperator(UGHPlayerSession& Session);
    void SetOperating(UGHPlayerSession& Session, int32 Id, bool bRunning);
    bool HasSupport() const;
    int32 Remaining(EGHAction Action) const
    {
        const int32 Slot = GH::Resource::CampSlot(Action);
        return Supply.IsValidIndex(Slot) ? Supply[Slot] : 0;
    }
    void Take(int32 Slot, int32 Amount);
    static bool InUse(UWorld& World, int32 Id);
    TConstArrayView<int32> ProtectedSupports() const
    {
        if (bMillInUse) return MillMembers;
        return {};
    }
    uint64 SessionSeed = 0;
private:
    UPROPERTY(Replicated) EGHStationSite SiteId = EGHStationSite::Private;
    void RegisterStation(AGameStateBase* State);
    int32 LastBeastEncounter = 0;
    UFUNCTION() void OnBeastDestroyed(AActor* DestroyedBeast);
    TWeakObjectPtr<UGHPlayerSession> Operator;
    // 加工和待领取期间都保护实际覆盖安装面的所有构件。
    UPROPERTY(Replicated) TArray<int32> MillMembers;
    // 接触复核使用精确安装面，避免 Actor 出生位置的网络量化导致误判。
    UPROPERTY(Replicated) FTransform MillMount = FTransform::Identity;
    int32 CheckedRevision = 0;
    UPROPERTY(Replicated) bool bMillInUse = false;
    void SetInUse(bool bInUse);
    // 专服为每个会话只保存正在本机加工的工单号。客户端只收到运转起点，负数表示停机。
    TMap<TWeakObjectPtr<UGHPlayerSession>, int32> ActiveOrders;
    UPROPERTY(ReplicatedUsing=RefreshOperation) double OperatingSince = -1.;
    UFUNCTION() void RefreshOperation();
    UPROPERTY(ReplicatedUsing=RefreshDisplay) TArray<int32> Supply;
    struct FHarvestTime { int64 Last = 0, DelayMs = 0; };
    FHarvestTime Times[UE_ARRAY_COUNT(GH::Resource::CampSources)];
    UFUNCTION() void RefreshDisplay();
    UFUNCTION() void RefreshWorkArea();
    UPROPERTY() TObjectPtr<UGHRegionPresence> Presence;
    void OnRegionChanged(EGHRegionState State);
    UPROPERTY() TObjectPtr<class UBoxComponent> WorkArea;
};

namespace GH::Production
{
    inline Interaction::EVerb WorkVerb(EGHAction Action)
    {
        return Action == EGHAction::StartRecipe ? Interaction::EVerb::StartWork : Interaction::EVerb::Collect;
    }
    GALAXYHAVENGAMEPLAY_API AGHFieldStation* OrderStation(const FGHJournal& Journal, int32 PlaceId);
    // 面板未指定操作时，每个工位按自己的工单阶段参与同一次排序。
    GALAXYHAVENGAMEPLAY_API Interaction::FOption WorkOption(const AGHPlanetCharacter* Actor,
        const FGHJournal& Journal, TOptional<EGHAction> Requested, int32 RequiredFacility = 0,
        int32 PlaceId = INDEX_NONE, int32* SelectedId = nullptr);
}
