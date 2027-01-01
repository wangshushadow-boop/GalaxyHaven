#pragma once

#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"

struct FGHOfflinePlayer
{
    FGHPlayerInventory Inventory;
    FGHSessionSnapshot Session;
};

// 只保存星球本地状态。玩家移动时仓库和设施不离开原来的物理世界。
struct FGHPlanetHold
{
    FGHLocalInventory Inventory;
    FGHLocalProduction Jobs;
    FGHRewardQueue Receipts;

    void Exchange(FGHOfflinePlayer& Data);
};

struct FGHCharacterRecord;
class AGHInventoryPlayerController;

struct FGHPlayerSlot
{
    struct FFlight
    {
        FGuid Id;
        FString Destination;
        double Deadline = 0.;
        TOptional<FGHFlightPlan> Plan{};
    };
    enum class ELogin { Refused, Redirect, Prepare };

    TWeakObjectPtr<AGHInventoryPlayerController> Online;
    TOptional<FGHOfflinePlayer> Offline;
    TMap<FString, FGHPlanetHold> Holds;
    FString Current;
    FFlight Flight;

    FText Load(uint32 Seed, int32 Id, const FString& Entry);
    void Restore(FGHCharacterRecord&& Record);
    GALAXYHAVENGAMEPLAY_API bool RestoreHome(UWorld& World, const FString& Planet);
    GALAXYHAVENGAMEPLAY_API void FinishRecovery(const FString& Id, UGHPlayerSession& Session, FGHCharacterRecord&& Saved);
    GALAXYHAVENGAMEPLAY_API FGHCharacterRecord Capture(const UGHPlayerSession& Session, const FGHInventorySnapshot& Bag,
        const FGHAmmunition& Ammo, const FGHJournal& Journal) const;
    struct FAdmission
    {
        ELogin Result;
        double Deadline = 0.;
        TOptional<FGHFlightPlan> Plan{};
    };
    FAdmission Admit(const FString& Planet, const FString& Entry, FGuid FlightId, double Now);
    GALAXYHAVENGAMEPLAY_API FString CheckArrival(const UWorld& World, const FString& Planet, const FGHInventorySnapshot& Bag,
        const FGHJournal& Journal) const;
    void RebuildAway(FGHProductionState& Local) const;
    GALAXYHAVENGAMEPLAY_API void Arrive(const FString& Planet, FGHOfflinePlayer& Data);
};
