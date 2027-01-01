#pragma once

#include "AI/GHWorkSlots.h"
#include "Action/GHActorIntent.h"
#include "Engine/TimerHandle.h"
#include "Production/GHProductionOrder.h"
#include "Shared/GHAction.h"
#include "Subsystems/WorldSubsystem.h"
#include "GHWorkBoard.generated.h"

class AGHFieldStation;
class AGHHomeScene;
class AGHPlanetCharacter;
class UGHPlayerSession;

// 只在专服流转。授权人和工作位置都按实例识别，一张票只对应一笔操作。
struct FWorkTicket
{
    static constexpr double LifetimeSeconds = 30.;
    uint64 JobId = 0;
    FGHActorAuthority Employer;
    TWeakObjectPtr<AGHPlanetCharacter> Worker;
    FGHActionEpoch WorkerEpoch;
    TWeakObjectPtr<AGHFieldStation> Station;
    TWeakObjectPtr<AGHHomeScene> Scene;
    EGHAction Action = EGHAction::StartRecipe;
    int32 DefinitionId = 0;
    int32 OrderId = 0;
    double ExpiresAt = 0.;
    int32 PlaceId = 0;
    bool bDispatched = false;
    bool HasLiveWorker(const UWorld* World) const;
    bool operator==(const FWorkTicket& Other) const;
};

struct FWorkClaim
{
    uint64 JobId = 0;
    uint64 Serial = 0;
    TWeakObjectPtr<AGHPlanetCharacter> Worker;
    int32 WorkerLife = 0;
    double ExpiresAt = 0.;
    bool operator==(const FWorkClaim& Other) const;
};

struct FWorkSnapshot
{
    int32 Journal = 0;
    int32 Inventory = 0;
    int32 Layout = 0;
    int32 OrderId = 0;
    EGHOrder OrderStage = EGHOrder::Idle;
    int32 CatalogVersion = 0;
    int64 PriceVersion = 0;
    bool operator==(const FWorkSnapshot&) const = default;
};

struct FWorkAssignment
{
    FWorkTicket Ticket;
    FWorkSnapshot Snapshot;
    FWorkClaim Claim;
};

// 授权、短期认领和实体工位分别管理。归还认领不退料，开工后的工单由会话持有。
class FGHWorkBoard
{
public:
    static FGHWorkBoard* Find(UWorld* World);
    TOptional<FWorkTicket> Authorize(const FGHActorAuthority& Employer, AGHPlanetCharacter& Worker,
        AGHFieldStation& Station, EGHAction Action, int32 DefinitionId, double LifetimeSeconds = FWorkTicket::LifetimeSeconds,
        int32 PlaceId = INDEX_NONE, const FWorkSnapshot* Dispatch = nullptr);
    bool IsApproaching(const FWorkTicket& Ticket) const;
    bool ShouldYield(const FWorkTicket& Ticket) const;
    bool Revoke(UGHPlayerSession& Session, uint64 JobId);
    TOptional<FWorkTicket> Reassign(UGHPlayerSession& Session, uint64 JobId, AGHPlanetCharacter& Worker);
    TOptional<FWorkAssignment> TryClaim(uint64 JobId, AGHPlanetCharacter& Worker);
    bool TryOccupy(const FWorkClaim& Claim);
    bool Release(const FWorkClaim& Claim);
    EGHResult Submit(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot, const FWorkClaim& Claim,
        TFunctionRef<EGHResult()> Execute);
    bool IsExecuting(const FWorkTicket& Ticket) const;

private:
    friend class UGHWorkSubsystem;
    struct FJob
    {
        FWorkAssignment Work;
        TOptional<FSmartObjectClaimHandle> Slot;
        TOptional<EGHResult> Receipt;
        bool bExecuting = false;
    };

    bool IsAuthorized(const FWorkTicket& Ticket) const;
    bool ClaimCurrent(const FJob& Job) const;
    void Sweep(const AGHFieldStation* StartedAt = nullptr, uint64 ThroughJob = 0);
    void Reset();

    TWeakObjectPtr<UWorld> World;
    FSimpleDelegate ActivityChanged;
    FGHWorkSlots Slots;
    TMap<uint64, FJob> Jobs;
    uint64 LastJob = 0;
    uint64 LastClaim = 0;
};

UCLASS()
class UGHWorkSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    FGHWorkBoard& Board() { return Work; }

private:
    void UpdateActivity();
    void ActorDestroyed(AActor* Actor);
    void Sweep();
    FGHWorkBoard Work;
    FDelegateHandle DestroyHandle;
    FTimerHandle CleanupTimer;
};
