#pragma once

#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "GHCharacterRecord.generated.h"

// 家园资产按星位隔离，设施实体与支撑信息归世界，角色持有库存、工单和农场批次。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHPlanetAssets
{
    GENERATED_BODY()
    UPROPERTY() TArray<int32> Chest;
    UPROPERTY() TArray<FGHWorkplace> Places;
    UPROPERTY() FGHFarmState Farm;
    GALAXYHAVENGAMEPLAY_API static FString Manifest(const TArray<int32>& Stock, TConstArrayView<FGHWorkplace> Work,
        const FGHFarmState& SiteFarm = {}, int64 Until = 0);
};

// 只保存已归属角色的权益。场景、临时登录票、动作和游戏时间戳不跨进程。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCharacterRecord
{
    GENERATED_BODY()
    UPROPERTY() FString Planet;
    UPROPERTY() FGHInventorySnapshot Bag;
    UPROPERTY() FGHAmmunition Ammo;
    UPROPERTY() FGHJournal Journal;
    UPROPERTY() TMap<FString, FGHPlanetAssets> Assets;
    UPROPERTY() TArray<FGHRewardDrop> Drops;

    // 本次待追加的明细与快照共用事务，历史流水不随角色序列化或复制。
    FString FarmPlanet;
    TArray<FGHFarmEvent> FarmEvents;

    bool Valid() const;
    bool RecoverRetired(uint32 Seed, int32 Slot, const FString& Entry);
    GALAXYHAVENGAMEPLAY_API bool RecoverHome(const FString& Id, int64 Until, int64 RecoveredAt);
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FRead, uint32, int32, FGHCharacterRecord&);
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FWrite, uint32, int32, FGHCharacterRecord);
    static FRead Read;
    static FWrite Write;
    static FSimpleDelegate FinalSaveFailed;
    // 正式入口为真。调试和自动化为假，且不得写入正式角色库。
    DECLARE_DELEGATE_RetVal(bool, FFormalSave);
    static FFormalSave FormalSave;
};
