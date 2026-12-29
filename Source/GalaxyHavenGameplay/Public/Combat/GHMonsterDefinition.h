#pragma once

#include "CoreMinimal.h"
#include "GHMonsterDefinition.generated.h"

// 枚举值参与目录版本。出生地点决定可用实体、数值绑定和掉落归属，策略仅供专服决策。
UENUM()
enum class EGHMonsterSite : uint8 { None = 0, Camp = 1, Field = 2 };

UENUM()
enum class EGHMonsterBrain : uint8 { None = 0, Counter = 1, Hunter = 2, CautiousHunter = 3 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMonsterDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() EGHMonsterSite Site = EGHMonsterSite::None;
    UPROPERTY(NotReplicated) EGHMonsterBrain Brain = EGHMonsterBrain::None;
    UPROPERTY() int32 Health = 0;
    UPROPERTY() int32 Power = 0;
    UPROPERTY() int32 RespawnMs = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY(NotReplicated) int32 OpenWeight = 0;
    UPROPERTY(NotReplicated) int32 GroveWeight = 0;
    UPROPERTY(NotReplicated) int32 BankWeight = 0;
    UPROPERTY(NotReplicated) int32 HighlandWeight = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};
