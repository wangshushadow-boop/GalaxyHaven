#pragma once

#include "Coop/GHCoopTypes.h"
#include "GHExpedition.generated.h"

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHRescuePrize
{
    GENERATED_BODY()
    UPROPERTY() FString Player;
    UPROPERTY() int64 EventId = 0;
    UPROPERTY() bool bClaimed = false;
};

// 本机双人专服只有一支救援队。副本、倒计时和两人的领奖凭据随星系保存，换星不重建。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHExpedition
{
    GENERATED_BODY()
    UPROPERTY() int64 EventId = 0;
    UPROPERTY() int64 Deadline = 0;
    UPROPERTY() FString Captain;
    UPROPERTY() FString Partner;
    UPROPERTY() bool bAccepted = false;
    UPROPERTY() FString Planet;
    UPROPERTY() uint8 Credit = 0;
    UPROPERTY() uint8 Lights = 0;
    UPROPERTY() bool bPartnerTurn = false;
    UPROPERTY() TArray<FGHRescuePrize> Prizes;

    bool Valid() const;
    const FGHRescuePrize* Prize(const FString& Player) const;
    uint8 Seat(const FString& Player) const;
};

namespace GH::Coop
{
    enum class EExpedition : uint8 { Invite = 1, Accept, Locate, Switch, Leave, Claim, Defeat = 255 };
    inline constexpr int32 RescuePay = 30;
    inline constexpr int32 RescueMinutes = 15;
    inline constexpr uint8 BothRescuers = 3;
    inline constexpr int32 LampCount = 5;

    // 同一救援只需保留两个席位。重试时不再依赖玩家仍在线或野兽尚未刷新。
    struct FRescueCredit
    {
        int64 EventId = 0;
        uint8 Seats = 0;

        void Add(const FGHExpedition& State, const FContext& C, int64 HitEvent);
        bool Apply(FGHExpedition& State, int64 Now) const;
    };

    GALAXYHAVENGAMEPLAY_API FString ApplyExpedition(FGHExpedition& State, const FContext& C, FEffect& Effect);
    GALAXYHAVENGAMEPLAY_API bool AdvanceExpedition(FGHExpedition& State, int64 Now);
    GALAXYHAVENGAMEPLAY_API void FilterExpedition(FGHExpedition& State, const FString& Me);
    GALAXYHAVENGAMEPLAY_API int64 ActiveExpedition(const FGHExpedition& State, const FContext& C);
}
