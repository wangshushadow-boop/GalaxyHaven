#pragma once

#include "CoreMinimal.h"
#include "Combat/GHMonsterDefinition.h"
#include "GHWildTactic.generated.h"

UENUM()
enum class EGHWildChoice : uint8 { Pursue, Withdraw };

// 策略只能在本步可执行的战术间选择，不能取得目标、移动实体或结算伤害。
struct FGHWildChoiceInput
{
    EGHMonsterBrain Brain = EGHMonsterBrain::None;
    float Health01 = 0.f;
    bool bCanPursue = false;
    bool bCanWithdraw = false;
};
