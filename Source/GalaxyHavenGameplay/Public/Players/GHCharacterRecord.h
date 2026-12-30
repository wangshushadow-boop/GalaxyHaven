#pragma once

#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "GHCharacterRecord.generated.h"

// 只保存已归属角色的权益。场景、临时登录票、动作和游戏时间戳不跨进程。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCharacterRecord
{
    GENERATED_BODY()
    UPROPERTY() FString Planet;
    UPROPERTY() FGHInventorySnapshot Bag;
    UPROPERTY() FGHAmmunition Ammo;
    UPROPERTY() FGHJournal Journal;
    UPROPERTY() TMap<FString, FGHProductionOrder> Orders;
    UPROPERTY() TArray<FGHProductionOrder> Unclaimed;
    UPROPERTY() TArray<FGHRewardDrop> Drops;

    bool Valid() const;
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FRead, uint32, int32, FGHCharacterRecord&);
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FWrite, uint32, int32, FGHCharacterRecord);
    static FRead Read;
    static FWrite Write;
};
