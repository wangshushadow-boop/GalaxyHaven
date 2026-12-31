#pragma once

#include "Components/ActorComponent.h"
#include "Coop/GHExpedition.h"
#include "Coop/GHGuild.h"
#include "Coop/GHFrontier.h"
#include "GHCoopComponent.generated.h"

struct FGHCharacterRecord;

UENUM()
enum class EGHCoopTopic : uint8 { Expedition, Guild, Frontier };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCoopIntent
{
    GENERATED_BODY()
    UPROPERTY() EGHCoopTopic Topic = EGHCoopTopic::Expedition;
    UPROPERTY() uint8 Action = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int64 Revision = 0;
    UPROPERTY() int32 Journal = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
};

// 每个主题各有一份权威状态和版本，发给本人前仅填充当前主题可见的字段。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCoopState
{
    GENERATED_BODY()
    UPROPERTY() int64 Revision = 0;
    // 专服按主题持久化开机原点，进程重启仍沿用同一毫秒时间轴。
    int64 Updated = 0;
    FGuid Boot;
    int64 OriginMs = 0;
    bool bInterrupted = false;
    void StartClock(const GH::Coop::FBootClock& Clock, int64 Utc);
    int64 TimeAt(int64 Millis) const { return (OriginMs + Millis) / 1000; }
    int64 ServerTime() const;
    bool Advance(EGHCoopTopic Topic, int64 Now);

    UPROPERTY() FGHExpedition Expedition;
    GH::Coop::FRescueCredit PendingRescue;
    UPROPERTY() FGHGuild Guild;
    UPROPERTY() FGHFrontier Frontier;
    int64 PublicRevision(EGHCoopTopic Topic) const
    {
        return Topic == EGHCoopTopic::Frontier ? Frontier.RoundRevision(Revision) : Revision;
    }
};

namespace GH::Coop
{
    DECLARE_DELEGATE_RetVal(FBootClock, FClock);
    extern GALAXYHAVENGAMEPLAY_API FClock Clock;
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FRead, uint32, EGHCoopTopic, FGHCoopState&);
    DECLARE_DELEGATE_RetVal_SevenParams(bool, FWrite, uint32, EGHCoopTopic, FGHCoopState&, int32,
        const FContext&, const FEffect&, FGHCharacterRecord*);
    extern GALAXYHAVENGAMEPLAY_API FRead Read;
    extern GALAXYHAVENGAMEPLAY_API FWrite Write;

    // 击败凭据只从权威战斗结算产生，客户端没有对应 RPC。
    struct FRescueHit
    {
        const AActor* Player;
        int64 EventId;
    };
    GALAXYHAVENGAMEPLAY_API int64 ActiveEvent(const AActor& Player);
    GALAXYHAVENGAMEPLAY_API void CreditDefeat(const UWorld& World, TConstArrayView<FRescueHit> Hits);
}

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHCoopComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHCoopComponent();
    void Request(EGHCoopTopic Topic, uint8 Action = 0, int32 Material = INDEX_NONE, int32 Quantity = 0);
    int64 Now() const;
    EGHCoopTopic Current = EGHCoopTopic::Expedition;
    FGHCoopState View;
    FString Me, Peer;
    FText Feedback;
    bool bWaiting = false, bStale = false;
    uint32 Serial = 0;

    UFUNCTION(Client, Reliable)
    void ClientChanged(EGHCoopTopic Topic, int64 Revision);

private:
    double ClockOffset = 0.;
    UFUNCTION(Server, Reliable)
    void ServerRequest(const FGHCoopIntent& Intent);
    UFUNCTION(Client, Reliable)
    void ClientResult(EGHCoopTopic Topic, const FGHCoopState& Snapshot, const FString& Name,
        const FString& Partner, int64 ServerTime, const FText& Message);
};
