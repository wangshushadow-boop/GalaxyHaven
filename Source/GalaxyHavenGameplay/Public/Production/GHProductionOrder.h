#pragma once

#include "CoreMinimal.h"
#include "Production/GHFarm.h"
#include "GHProductionOrder.generated.h"

UENUM()
enum class EGHOrder : uint8 { Idle, Running, Ready, Refund, Collected };

// 开工时按库存材料索引锁定投入和产出。失去设施后仍按原工单结算。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHProductionOrder
{
    GENERATED_BODY()
    UPROPERTY() EGHOrder Stage = EGHOrder::Idle;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 DefinitionId = 0;
    UPROPERTY() int32 FacilityId = 0;
    UPROPERTY() TArray<int32> Inputs;
    UPROPERTY() TArray<int32> Outputs;
    UPROPERTY() int32 DurationMs = 0;
    UPROPERTY() double EndTime = 0;
    // 开工时固定家园归属，跨星预留、回收和主星领取使用同一来源。
    UPROPERTY() FString HomeId;

    bool Refundable() const { return FacilityId != 0 || !HomeId.IsEmpty(); }

    int32 Consumed(int32 Item) const { return Inputs.IsValidIndex(Item) ? Inputs[Item] : 0; }
    int32 Produced(int32 Item) const { return Outputs.IsValidIndex(Item) ? Outputs[Item] : 0; }
};

class AGHFieldStation;

// 营地工位编号为 0，私人设施沿用安装时的日志版本。同种设施也各有独立工单。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWorkplace
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() TObjectPtr<AGHFieldStation> Station;
    UPROPERTY() FGHProductionOrder Order;
    // 复制时 Actor 可能尚未解析，只有专服明确失厂才允许到营地领取。
    UPROPERTY() bool bLost = false;
    UPROPERTY() int32 SourcePlaceId = INDEX_NONE; // 转入主星的工单保留原工位号。
    bool Selectable() const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHProductionState
{
    GENERATED_BODY()
    UPROPERTY() TArray<FGHWorkplace> Places;
    UPROPERTY() FGHFarmState Farm;

    // 异星设施和计时留在原星球，仅带上跨星球共享的交付与日志预留。
    UPROPERTY() TArray<FGHProductionOrder> Away;
    UPROPERTY() int32 AwayFacilities = 0;
    void ClearAway() { Away.Reset(); AwayFacilities = 0; }
    void AddAway(const FGHWorkplace& Place);

    FGHProductionState() { Places.AddDefaulted(); }
    template<class F> void ForEachOrder(F&& Visit, const FGHWorkplace* Candidate = nullptr) const
    {
        for (const auto& Place : Places)
            Visit(Candidate && Candidate->Id == Place.Id ? Candidate->Order : Place.Order);
        for (const auto& Order : Away) Visit(Order);
    }
    const FGHWorkplace* Find(int32 Id) const
    {
        return Places.FindByPredicate([Id](const auto& P){ return P.Id == Id; });
    }
    FGHWorkplace* Find(int32 Id)
    {
        return Places.FindByPredicate([Id](const auto& P){ return P.Id == Id; });
    }
    const FGHWorkplace* Owned(const AGHFieldStation& Station) const;
};

// 离线不持有场景对象。截止时间按专服当前世界重新建立。
struct FGHPausedWork
{
    TWeakObjectPtr<AGHFieldStation> Station;
    float Remaining = 0.f;
};
