#pragma once

#include "Coop/GHCoopTypes.h"
#include "GHGuild.generated.h"

namespace GH::Coop
{
    enum class EGuild : uint8
    {
        Refresh, Create, Invite, CancelInvite, Join, Promote, Demote, Leave, Remove, Transfer, Disband,
        Propose, Accept, Break, Build, Assist, Deposit, Withdraw, Ship, Arrive
    };
    inline constexpr int32 GuildLimit = 64; // 主星每种材料的上限，含在途预留。
    inline constexpr int32 GuildPlanks = 2;
    inline constexpr int32 LedgerPageSize = 8;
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

    bool Valid() const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHCharter
{
    GENERATED_BODY()
    UPROPERTY() int64 Id = 0;
    UPROPERTY() int64 EntryCount = 0;
    UPROPERTY() FString Leader;
    UPROPERTY() FString Member;
    UPROPERTY() FString Invitation;
    UPROPERTY() bool bKeeper = false;
    UPROPERTY() FString Pact; // 两位会长互相确认才生效。
    UPROPERTY() FString Builder;
    UPROPERTY() bool bDepot = false;
    UPROPERTY() TArray<int32> Stock;
    UPROPERTY() FGHGuildEntry Shipment;

    bool ShipmentDue(int64 Now) const { return Shipment.At && Now >= Shipment.At; }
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
    UPROPERTY() int64 LastId = 0;
    UPROPERTY() TArray<FGHCharter> Charters;
    // 仅本人回包携带所查的一页。权威快照只保存每个公会的账目序号。
    UPROPERTY(Transient) int32 Page = 0;
    UPROPERTY(Transient) TArray<FGHGuildEntry> Ledger;
    // 一次到期结算可覆盖多个公会，逐笔随本次版本一并落账。
    struct FChange { int64 GuildId, Seq; FGHGuildEntry Entry; };
    TArray<FChange> Pending;

    const FGHCharter* Find(const FString& Who) const;
    const FGHCharter* Ally(const FGHCharter& Guild) const;
    bool HasArrivals(int64 Now) const
    {
        return Charters.ContainsByPredicate([Now](const auto& G){ return G.ShipmentDue(Now); });
    }
    bool Valid() const;
};

namespace GH::Coop
{
    DECLARE_DELEGATE_RetVal_FourParams(bool, FReadGuildLedger, uint32, int32, int32, FGHGuild&);
    extern GALAXYHAVENGAMEPLAY_API FReadGuildLedger ReadGuildLedger;
    GALAXYHAVENGAMEPLAY_API FString ApplyGuild(FGHGuild& State, const FContext& C, FEffect& Effect);
    GALAXYHAVENGAMEPLAY_API bool AdvanceGuild(FGHGuild& State, int64 Now);
    GALAXYHAVENGAMEPLAY_API FGHGuild GuildView(const FGHGuild& State, const FString& Me, const FString& Peer);
}
