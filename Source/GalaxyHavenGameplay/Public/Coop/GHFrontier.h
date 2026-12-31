#pragma once

#include "Coop/GHCoopTypes.h"
#include "GHFrontier.generated.h"

struct FGHGalaxyHost;

namespace GH::Coop
{
    enum class EFrontier : uint8 { Refresh, Join, Withdraw, Left, Right, Fire, Shield, Claim };
}

UENUM()
enum class EGHFrontierPhase : uint8 { Open, Matching, Duel, Occupied, Recovery, Offline };

UENUM()
enum class EGHFrontierResult : uint8 { None, Destroyed, Capture, Score, Surrender, Timeout, Draw, Interrupted };

// F1 有两条独立轨道。战术舰体不引用角色生命、真实货舱或任何家园数据。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHOrbitalShip
{
    GENERATED_BODY()
    static constexpr int32 MaxHull = 6;
    static constexpr int32 Range = 2;
    static constexpr int32 Power = 3;
    static constexpr int32 Boost = 2;

    UPROPERTY() FString Pilot;
    UPROPERTY() int32 Sector = 0;
    UPROPERTY() int32 Hull = MaxHull;
    UPROPERTY() int32 Control = 0;
    UPROPERTY() uint8 Order = 0;
    UPROPERTY() uint8 Previous = 0;

    bool CanOrder(GH::Coop::EFrontier Action) const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHFrontierPrize
{
    GENERATED_BODY()
    UPROPERTY() FString Pilot;
    UPROPERTY() int32 Coins = 0;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHFrontier
{
    GENERATED_BODY()

    static constexpr int32 PrizeLimit = 64;
    static constexpr int32 Stake = 4;
    static constexpr int32 Center = 3;
    static constexpr int32 ControlGoal = 3;
    static constexpr int32 RoundLimit = 8;
    static constexpr int32 TurnSeconds = 45;
    static constexpr int32 OccupationSeconds = 90;
    static constexpr int32 RecoverySeconds = 30;
    static constexpr int32 MatchSeconds = 120;

    // 报名时绑定专服星图上的边境星。复原完毕才解除，客户端不可传入目标。
    UPROPERTY() FString Target;
    UPROPERTY() EGHFrontierPhase Phase = EGHFrontierPhase::Open;
    UPROPERTY() EGHFrontierResult Result = EGHFrontierResult::None;
    UPROPERTY() FGHOrbitalShip North;
    UPROPERTY() FGHOrbitalShip South;
    UPROPERTY() int32 Round = 0;
    UPROPERTY() int64 Until = 0;
    UPROPERTY() FString Winner;
    UPROPERTY() TArray<FGHFrontierPrize> Prizes;

    // 首道密令已落库，但双方仍在同一回合。对手可以同时提交，不能把旧回合命令带到下一轮。
    int64 RoundRevision(int64 Revision) const
    {
        return Phase == EGHFrontierPhase::Duel && (North.Order || South.Order) ? Revision - 1 : Revision;
    }
    bool SameChartAs(const FGHFrontier& Other) const
    {
        return Phase == Other.Phase && (Phase != EGHFrontierPhase::Occupied || Winner == Other.Winner);
    }
    bool HasValidTarget() const;
    bool Valid() const;
};

namespace GH::Coop
{
    GALAXYHAVENGAMEPLAY_API FString ApplyFrontier(FGHFrontier& State, const FContext& C, FEffect& Effect);
    GALAXYHAVENGAMEPLAY_API bool AdvanceFrontier(FGHFrontier& State, int64 Now);
    void InterruptFrontier(FGHFrontier& Zone, int64 Observed, int64 Now);
    GALAXYHAVENGAMEPLAY_API void FilterFrontier(FGHFrontier& State, const FString& Me);
    void PublishFrontier(FGHGalaxyHost& Host, const FGHFrontier* Zone);
}
