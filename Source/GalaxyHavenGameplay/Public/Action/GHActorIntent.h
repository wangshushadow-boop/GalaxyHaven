#pragma once

#include "CoreMinimal.h"
#include "GHActorIntent.generated.h"

class AActor;
class AGHPlanetCharacter;

// 角色组件的 RPC 已经由 UE 指定角色，仍需区分该角色的每次接管和复活。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHActionEpoch
{
    GENERATED_BODY()

    UPROPERTY() uint32 Control = 0;
    UPROPERTY() int32 Life = 0;

    FGHActionEpoch() = default;
    FGHActionEpoch(uint32 InControl, int32 InLife) : Control(InControl), Life(InLife) {}
    explicit FGHActionEpoch(const AGHPlanetCharacter& Actor);
    bool Matches(const AGHPlanetCharacter& Actor) const;
    bool operator==(const FGHActionEpoch&) const = default;
};

// 控制器跨角色存在。只认发起时的角色，拒绝用接收时的新角色补全旧请求。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHActorIntent : public FGHActionEpoch
{
    GENERATED_BODY()

    UPROPERTY() TWeakObjectPtr<AGHPlanetCharacter> Source;

    FGHActorIntent() = default;
    explicit FGHActorIntent(AGHPlanetCharacter& Actor);
    static FGHActorIntent From(const AActor* Controller);
    void Capture(AGHPlanetCharacter& Actor) { *this = FGHActorIntent(Actor); }
    bool Matches(const AGHPlanetCharacter& Actor) const;
    // 内部回调只持有原角色快照。控制器收取的请求仍须用 Resolve 核对发送者。
    AGHPlanetCharacter* Current() const;
    AGHPlanetCharacter* Resolve(const AActor* Controller) const;
    bool operator==(const FGHActorIntent& Other) const
    {
        return FGHActionEpoch::operator==(Other) && Source.HasSameIndexAndSerialNumber(Other.Source);
    }
};
