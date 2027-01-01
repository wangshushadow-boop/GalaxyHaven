#pragma once

#include "Engine/GameInstance.h"
#include "Home/GHHomeStore.h"
#include "Coop/GHCoopComponent.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Players/GHPlayerSlot.h"
#include "GHGalaxyHost.generated.h"

class AGHGalaxyGameState;

// 一个专服进程的星球目录。每个世界独立运行 UE 物理、复制、区域和定时器。
struct FGHGalaxyHost
{
    GH::Home::FRegistry Homes;
    // 同一银河的各个世界共用副本、组织和战区，只有主星定时推进。
    TMap<EGHCoopTopic, FGHCoopState> Coop;
    bool bFrontierPublished = false;
    GALAXYHAVENGAMEPLAY_API void AdvanceCoop();
    TSet<FString> FailedHomes; // 隔离或正在卸载的家园，在旧世界销毁前禁止复开。
    GALAXYHAVENGAMEPLAY_API void SetHomeIsolation(const FString& Planet, bool bIsolated);
    struct FFare : GH::Transit::FQuote
    {
        int64 BalanceAfter = 0;
        int32 FuelAfter = 0;
        GALAXYHAVENGAMEPLAY_API void Apply(FGHJournal& Journal) const;
    };
    bool CanEnter(int32 Id, const FString& Planet) const
    {
        return !FailedHomes.Contains(Planet) && Homes.CanEnter(Id, Planet);
    }
    GALAXYHAVENGAMEPLAY_API FFare CheckFlight(int32 Id, const FString& From, const FString& To,
        const FGHFlightPlan& Plan, const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    GALAXYHAVENGAMEPLAY_API void RefreshHomes();
    GALAXYHAVENGAMEPLAY_API bool Vacant(const FString& Planet) const;
    GALAXYHAVENGAMEPLAY_API void Retire(const FString& Planet);
    uint32 Seed = 0;
    FString Entry;
    int32 BasePort = 0;
    TMap<FString, TWeakObjectPtr<UWorld>> Worlds;
    TMap<int32, FGHPlayerSlot> Players;

    GALAXYHAVENGAMEPLAY_API static int32 ListeningPort(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API const FGHPlayerSlot* ActiveSlot(const AGHInventoryPlayerController& Player, const AGHGalaxyGameState* Game) const;
    GALAXYHAVENGAMEPLAY_API UWorld* Open(const FString& Planet, const FString& NewTemplate = {});
    GALAXYHAVENGAMEPLAY_API bool PrepareGateTarget(int32 Id, const FString& Planet);
    static GALAXYHAVENGAMEPLAY_API FGHGalaxyHost* For(const UWorld& World);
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
