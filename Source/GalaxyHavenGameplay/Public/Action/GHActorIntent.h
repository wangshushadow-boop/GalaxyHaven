#pragma once

#include "CoreMinimal.h"
#include "GHActorIntent.generated.h"

class AActor;
class AGHPlanetCharacter;
class UGHPlayerSession;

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

// 单次等待的编号只用于客户端匹配回执。重绑清掉等待和展示者，连接内不复用旧编号。
struct FGHClientRequest
{
    FGHActorIntent Actor;
    uint32 Id = 0;
    bool bWaiting = false;

    bool Waiting(const AActor* Owner) const { return bWaiting && Actor.Resolve(Owner); }
    void Reset() { Actor = {}; bWaiting = false; }
    uint32 Begin(const FGHActorIntent& Viewer)
    {
        Actor = Viewer;
        bWaiting = true;
        return ++Id;
    }
    bool Accept(const FGHActorIntent& Viewer, uint32 RequestId, const AActor* Owner)
    {
        if (RequestId != Id || Actor != Viewer || !Waiting(Owner)) return false;
        bWaiting = false;
        return true;
    }
};

// 只在服务端捕获一次。异步执行和提交均复核原会话，不能用回调时的绑定补签。
struct GALAXYHAVENGAMEPLAY_API FGHActorAuthority
{
    FGHActorAuthority() = default;
    FGHActorAuthority(const FGHActorIntent& Intent, UGHPlayerSession& Owner);
    explicit FGHActorAuthority(AGHPlanetCharacter& Pawn);
    static FGHActorAuthority From(const AActor* Controller);
    UGHPlayerSession* BoundSession() const;
    AGHPlanetCharacter* Player() const;
    // 仅供允许无玩家会话的角色行为（如战斗）使用。
    AGHPlanetCharacter* Current() const;
    bool operator==(const FGHActorAuthority& Other) const
    {
        return Actor == Other.Actor && Binding == Other.Binding && Session.HasSameIndexAndSerialNumber(Other.Session);
    }

    FGHActorIntent Actor;
    TWeakObjectPtr<UGHPlayerSession> Session;
    uint32 Binding = 0;
};
