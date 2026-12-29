#pragma once

#include "Engine/GameInstance.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GHGalaxyHost.generated.h"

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

struct FGHPlayerSlot
{
    TWeakObjectPtr<AGHInventoryPlayerController> Online;
    TOptional<FGHOfflinePlayer> Offline;
    TMap<FString, FGHPlanetHold> Holds;
    FString Current;
    FString Destination;
    double Deadline = 0.;

    bool Admits(const FString& Planet, const FString& Entry, double Now) const;
    FString CheckArrival(const UWorld& World, const FString& Planet, const FGHInventorySnapshot& Bag,
        const FGHJournal& Journal) const;
    void Arrive(const FString& Planet, FGHOfflinePlayer& Data);
};

// 一个专服进程的星球目录。每个世界独立运行 UE 物理、复制、区域和定时器。
struct FGHGalaxyHost
{
    uint32 Seed = 0;
    FString Entry;
    int32 BasePort = 0;
    int32 EntryDiameterM = 0;
    TMap<FString, TWeakObjectPtr<UWorld>> Worlds;
    TMap<int32, FGHPlayerSlot> Players;

    static int32 ListeningPort(const UWorld& World);
    UWorld* Open(const FString& Planet);
    static FGHGalaxyHost* For(const UWorld& World);
};

UCLASS()
class UGHPlanetGameInstance final : public UGameInstance
{
    GENERATED_BODY()
public:
    TSharedPtr<FGHGalaxyHost> Host;
    FString Planet;
    UWorld* Launch(int32 Port);
};
