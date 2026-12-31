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
    // 以下时间只在专服使用。主题独立对时一次，运行中只累计单调时钟的增量。
    int64 Updated = 0;
    double ClockOffset = 0.;
    void StartClock(int64 Utc, double Tick) { ClockOffset = double(FMath::Max(Updated, Utc)) - Tick; }
    int64 TimeAt(double Tick) const { return FMath::Max(Updated, int64(ClockOffset + Tick)); }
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
