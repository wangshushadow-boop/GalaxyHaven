#pragma once

#include "Coop/GHCoopTypes.h"
#include "GHGuild.generated.h"

namespace GH::Coop
{
    enum class EGuild : uint8
    {
        Create = 1, Invite, CancelInvite, Join, Promote, Demote, Leave, Remove, Transfer, Disband,
        Propose, Accept, Break, Build, Assist, Deposit, Withdraw, Ship, Arrive
    };
    inline constexpr int32 GuildLimit = 64; // 主星每种材料的上限，含在途预留。
    inline constexpr int32 GuildPlanks = 2;
    inline constexpr int32 RecentEntries = 8;
}

// 同一笔托运到站时只转换资产归属，不重新查运费、发货人的会员资格或盟约。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHGuildEntry
{
    GENERATED_BODY()
    UPROPERTY() FString Actor;
    UPROPERTY() FString Planet;
    UPROPERTY() int64 At = 0;
    UPROPERTY() uint8 Action = 0;
    UPROPERTY() int32 Material = INDEX_NONE;
    UPROPERTY() int32 Quantity = 0;
    UPROPERTY() int32 Balance = 0;
    UPROPERTY() int32 Fee = 0;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCharter
{
    GENERATED_BODY()
    UPROPERTY() FString Leader;
    UPROPERTY() FString Member;
    UPROPERTY() FString Invitation;
    UPROPERTY() bool bKeeper = false;
    UPROPERTY() FString Pact; // 两位会长互相确认才生效。
    UPROPERTY() FString Builder;
    UPROPERTY() bool bDepot = false;
    UPROPERTY() TArray<int32> Stock;
    UPROPERTY() FGHGuildEntry Shipment;
    UPROPERTY() TArray<FGHGuildEntry> Ledger;

    bool CanTake(const FString& Who) const { return Who == Leader || (bKeeper && Who == Member); }
    int32 Space(int32 Item) const
    {
        return GH::Coop::GuildLimit - Stock[Item] - (Shipment.Material == Item ? Shipment.Quantity : 0);
    }
    bool Empty() const
    {
        return !Shipment.At && !Stock.ContainsByPredicate([](int32 Count){ return Count != 0; });
    }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHGuild
{
    GENERATED_BODY()
    UPROPERTY() TArray<FGHCharter> Charters;

    const FGHCharter* Find(const FString& Who) const;
    const FGHCharter* Ally(const FGHCharter& Guild) const;
    bool Valid() const;
};

namespace GH::Coop
{
    GALAXYHAVENGAMEPLAY_API FString ApplyGuild(FGHGuild& State, const FContext& C, FEffect& Effect);
    GALAXYHAVENGAMEPLAY_API bool AdvanceGuild(FGHGuild& State, int64 Now);
    GALAXYHAVENGAMEPLAY_API void FilterGuild(FGHGuild& State, const FString& Me, const FString& Peer);
}
