#pragma once

#include "CoreMinimal.h"
#include "Action/GHActorIntent.h"

class AGHPlanetCharacter;

// 仅在拉弦时读表。箭和命中后的状态各自保留快照，不跟随换装和调参。
struct FGHArrowEffect
{
    enum class EKind : uint8 { None, Poison, Fire };
    EKind Kind = EKind::None;
    int32 Power = 0, DurationMs = 0, IntervalMs = 0, MaxStacks = 1;
    bool Valid() const;
};

// 失控后即使同一控制器重新接管同一生命，旧箭和旧状态仍然失效。
struct GALAXYHAVENGAMEPLAY_API FGHArrowSource
{
    FGHArrowSource() = default;
    explicit FGHArrowSource(AGHPlanetCharacter& Character);
    bool operator==(const FGHArrowSource&) const = default;
    AGHPlanetCharacter* Get() const;

private:
    FGHActorAuthority Shooter;
    uint32 Session = 0; // 同一控制期也可单独取消飞行中的箭和持续伤害。
};

struct FGHArrowStatus
{
    FGHArrowSource Source;
    FGHArrowEffect Rules;
    int64 StartMs = 0, EndMs = 0, NextMs = 0;
    int32 Stacks = 0;
    uint64 Instance = 0;

    void Apply(const FGHArrowSource& Shooter, const FGHArrowEffect& Effect, int64 Now, uint64& Serial);
};
