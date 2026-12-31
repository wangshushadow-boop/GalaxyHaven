#pragma once

#include "Engine/GameInstance.h"
#include "Home/GHHomeStore.h"
#include "Coop/GHCoopComponent.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GHGalaxyHost.generated.h"

struct FGHOfflinePlayer
{
    FGHPlayerInventory Inventory;
    FGHSessionSnapshot Session;
};

// 只保存星球本地状态。玩家移动时仓库和设施不离开原来的物理世界。
struct FGHPlanetHold
{
    TWeakObjectPtr<AGHStorageChest> Storage;
    TArray<int32> Chest;
    TWeakObjectPtr<AGHFieldStation> Camp;
    TMap<int32, FGHPausedWork> Work;
    FGHProductionState Production;
    FGHRewardQueue Receipts;

    void Exchange(FGHOfflinePlayer& Data);
};

struct FGHCharacterRecord;
class AGHGalaxyGameState;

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
    bool RestoreHome(UWorld& World, const FString& Planet);
    void FinishRecovery(const FString& Id, UGHPlayerSession& Session, FGHCharacterRecord&& Saved);
    FGHCharacterRecord Capture(const UGHPlayerSession& Session, const FGHInventorySnapshot& Bag,
        const FGHAmmunition& Ammo, const FGHJournal& Journal) const;
    struct FAdmission
    {
        ELogin Result;
        double Deadline = 0.;
        TOptional<FGHFlightPlan> Plan{};
    };
    FAdmission Admit(const FString& Planet, const FString& Entry, FGuid FlightId, double Now);
    FString CheckArrival(const UWorld& World, const FString& Planet, const FGHInventorySnapshot& Bag,
        const FGHJournal& Journal) const;
    void Arrive(const FString& Planet, FGHOfflinePlayer& Data);
};

// 一个专服进程的星球目录。每个世界独立运行 UE 物理、复制、区域和定时器。
struct FGHGalaxyHost
{
    GH::Home::FRegistry Homes;
    // 同一银河的各个世界共用副本、组织和战区，只有主星定时推进。
    TMap<EGHCoopTopic, FGHCoopState> Coop;
    bool bFrontierPublished = false;
    void AdvanceCoop();
    TSet<FString> FailedHomes; // 隔离或正在卸载的家园，在旧世界销毁前禁止复开。
    void SetHomeIsolation(const FString& Planet, bool bIsolated);
    struct FFare : GH::Transit::FQuote
    {
        int64 BalanceAfter = 0;
        int32 FuelAfter = 0;
        void Apply(FGHJournal& Journal) const;
    };
    bool CanEnter(int32 Id, const FString& Planet) const
    {
        return !FailedHomes.Contains(Planet) && Homes.CanEnter(Id, Planet);
    }
    FText TakeArrival(AGHInventoryPlayerController& Player, const TOptional<FGHFlightPlan>& Plan,
        const UGHPlanetLanding& Landing, FGHOfflinePlayer& Out);
    FFare CheckFlight(int32 Id, const FString& From, const FString& To,
        const FGHFlightPlan& Plan, const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    void RefreshHomes();
    bool Vacant(const FString& Planet) const;
    void Retire(const FString& Planet);
    uint32 Seed = 0;
    FString Entry;
    int32 BasePort = 0;
    TMap<FString, TWeakObjectPtr<UWorld>> Worlds;
    TMap<int32, FGHPlayerSlot> Players;

    static int32 ListeningPort(const UWorld& World);
    const FGHPlayerSlot* ActiveSlot(const AGHInventoryPlayerController& Player, const AGHGalaxyGameState* Game) const;
    UWorld* Open(const FString& Planet, const FString& NewTemplate = {});
    bool PrepareGateTarget(int32 Id, const FString& Planet);
    static FGHGalaxyHost* For(const UWorld& World);
};

UCLASS()
class UGHPlanetGameInstance final : public UGameInstance
{
    GENERATED_BODY()
public:
    TSharedPtr<FGHGalaxyHost> Host;
    FString Planet, NewTemplate;
    UWorld* Launch(int32 Port);
};
