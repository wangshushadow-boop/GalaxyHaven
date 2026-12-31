#include "Coop/GHGuild.h"
#include "Galaxy/GHTransit.h"
#include "Inventory/GHMaterials.h"
#include "Planet/GHPlanetCatalog.h"
#include <gametools/inventory/batch.hpp>

namespace
{
    auto* GuildOf(auto& Charters, const FString& Name)
    {
        return Name.IsEmpty() ? nullptr : Charters.FindByPredicate([&](const auto& G)
            { return Name == G.Leader || Name == G.Member; });
    }

    void LogGoods(FGHGuild& State, FGHCharter& Guild, FGHGuildEntry Entry)
    {
        Entry.Balance = Guild.Stock[Entry.Material];
        State.Pending.Add({Guild.Id, ++Guild.EntryCount, MoveTemp(Entry)});
    }
}

bool FGHGuildEntry::Valid() const
{
    using namespace GH::Coop;
    return At > 0 && !Actor.IsEmpty() && !Planet.IsEmpty() && Material >= 0 && Material < GH::Inventory::MaterialCount() &&
        Quantity > 0 && Quantity <= GuildLimit && Balance >= 0 && Balance <= GuildLimit &&
        (Action == uint8(EGuild::Ship) ? Fee > 0 : Fee == 0) &&
        Action >= uint8(EGuild::Build) && Action <= uint8(EGuild::Arrive);
}

const FGHCharter* FGHGuild::Find(const FString& Who) const
{
    return GuildOf(Charters, Who);
}

const FGHCharter* FGHGuild::Ally(const FGHCharter& Guild) const
{
    const auto* Other = Find(Guild.Pact);
    return Other && Other->Leader == Guild.Pact && Other->Pact == Guild.Leader ? Other : nullptr;
}

bool FGHGuild::Valid() const
{
    using namespace GH::Coop;
    if (LastId < 0) return false;
    TSet<FString> Members;
    TSet<int64> Ids;
    for (const auto& G : Charters)
    {
        if (G.Leader.IsEmpty() || Members.Contains(G.Leader) || (G.bDepot && G.Builder.IsEmpty()) ||
            G.Stock.Num() != GH::Inventory::MaterialCount() || G.Id <= 0 || G.Id > LastId || Ids.Contains(G.Id) ||
            G.EntryCount < 0 || G.EntryCount >= MAX_int64) return false;
        Ids.Add(G.Id);
        Members.Add(G.Leader);
        if (!G.Member.IsEmpty())
        {
            if (Members.Contains(G.Member) || !G.Invitation.IsEmpty()) return false;
            Members.Add(G.Member);
        }
        else if (G.bKeeper || Find(G.Invitation)) return false;
        if (!G.Pact.IsEmpty())
        {
            const auto* Partner = Find(G.Pact);
            if (!Partner || Partner == &G || Partner->Leader != G.Pact) return false;
        }
        for (int32 Count : G.Stock) if (Count < 0 || Count > GuildLimit) return false;
        const auto& F = G.Shipment;
        if (F.At)
        {
            if (!F.Valid() || F.Action != uint8(EGuild::Ship) || G.Space(F.Material) < 0) return false;
        }
        else if (F.Quantity || F.Material != INDEX_NONE) return false;
    }
    return true;
}

namespace GH::Coop
{
    FReadGuildLedger ReadGuildLedger;

    bool AdvanceGuild(FGHGuild& State, int64 Now)
    {
        State.Pending.Reset();
        for (auto& Guild : State.Charters)
        {
            auto& Freight = Guild.Shipment;
            if (!Freight.At || Now < Freight.At) continue;
            Guild.Stock[Freight.Material] += Freight.Quantity;
            Freight.Action = uint8(EGuild::Arrive);
            Freight.Fee = 0;
            LogGoods(State, Guild, MoveTemp(Freight));
            Freight = {};
        }
        return !State.Pending.IsEmpty();
    }

    void FilterGuild(FGHGuild& State, const FString& Me, const FString& Peer)
    {
        const auto* Mine = State.Find(Me);
        const auto* Other = State.Find(Peer);
        const auto* Ally = Mine ? State.Ally(*Mine) : nullptr;
        // 盟友只共享货站使用权，不下发对方仓库、在途货单或账目。
        TArray<FGHCharter> Visible;
        for (const auto& G : State.Charters)
        {
            if (&G == Mine) Visible.Add(G);
            else if (&G == Ally || &G == Other)
            {
                auto& Public = Visible.AddDefaulted_GetRef();
                Public.Leader = G.Leader;
                if (G.Member == Peer) Public.Member = Peer;
                if (G.Invitation == Me) Public.Invitation = Me;
                if (G.Pact == Me || &G == Ally) Public.Pact = G.Pact;
                if (&G == Ally)
                {
                    Public.Builder = G.Builder;
                    Public.bDepot = G.bDepot;
                }
            }
        }
        State = {};
        State.Charters = MoveTemp(Visible);
    }

    FString ApplyGuild(FGHGuild& State, const FContext& C, FEffect& Effect)
    {
        State.Pending.Reset();
        using A = EGuild;
        const auto Action = A(C.Action);
        if (C.Me.IsEmpty() || C.Now <= 0 || (Action == A::Ship ? !C.bResource : !C.bHub))
            return TEXT("请在主星管理公会，或在资源星办理托运。");
        auto* G = GuildOf(State.Charters, C.Me);
        auto* Other = GuildOf(State.Charters, C.Peer);
        const bool bPeer = !C.Peer.IsEmpty() && C.Peer != C.Me;
        if (Action == A::Create || Action == A::Join)
        {
            if (G) return TEXT("已有所属公会。");
            if (Action == A::Join)
            {
                if (!Other || Other->Leader != C.Peer || Other->Invitation != C.Me || !Other->Member.IsEmpty())
                    return TEXT("入会邀请已失效。");
                Other->Member = C.Me;
            }
            else
            {
                if (State.LastId == MAX_int64) return TEXT("公会编号已用尽。");
                auto& New = State.Charters.AddDefaulted_GetRef();
                New.Id = ++State.LastId;
                New.Leader = C.Me;
                New.Stock.Init(0, Inventory::MaterialCount());
            }
            for (auto& Row : State.Charters) if (Row.Invitation == C.Me) Row.Invitation.Reset();
            return {};
        }
        if (!G) return TEXT("请先创建或加入公会。");
        const bool bLeader = G->Leader == C.Me;
        if (Action == A::Leave || Action == A::Remove)
        {
            if (G->Member.IsEmpty() || bLeader != (Action == A::Remove)) return TEXT("请核对成员或先移交会长。");
            G->Member.Reset();
            G->bKeeper = false;
            return {};
        }
        if (Action == A::Build || Action == A::Assist)
        {
            if (Action == A::Assist)
            {
                if (!bLeader || !Other || Other->Leader != C.Peer || State.Ally(*G) != Other || Other->Builder.IsEmpty())
                    return TEXT("仅能协助已开工的盟会货站。");
                G = Other;
            }
            if (G->bDepot || G->Builder == C.Me) return TEXT("货站需两名不同角色各建设一次。");
            G->bDepot = !G->Builder.IsEmpty();
            if (!G->bDepot) G->Builder = C.Me;
            Effect.Materials[Inventory::Plank] = -GuildPlanks;
            LogGoods(State, *G, {C.Me, C.Planet, C.Now, C.Action, Inventory::Plank, GuildPlanks});
            return {};
        }
        if (Action == A::Deposit || Action == A::Withdraw || Action == A::Ship)
        {
            if (!G->Stock.IsValidIndex(C.Material) || C.Quantity <= 0 || C.Quantity > GuildLimit ||
                (Action == A::Withdraw && !G->CanTake(C.Me))) return TEXT("请检查公会仓权限、材料和数量。");

            // 待到货占用空间但不可提取。实际背包和交付预留由角色结算统一复核。
            const int32 Delta = Action == A::Withdraw ? -C.Quantity : C.Quantity;
            int32 Next = G->Stock[C.Material];
            const int32 Limit = Next + G->Space(C.Material);
            using namespace gametools::inventory;
            if (apply_batch({&Next, 1}, {&Delta, 1}, {&Limit, 1}) != BatchStatus::Success)
                return TEXT("公会仓库存或剩余容量不足。");
            FGHGuildEntry Entry{C.Me, C.Planet, C.Now, C.Action, C.Material, C.Quantity};
            if (Action == A::Ship)
            {
                const auto* Ally = State.Ally(*G);
                if ((!G->bDepot && !(Ally && Ally->bDepot)) || G->Shipment.At)
                    return TEXT("需要已建成的公会或盟会货站，且当前没有在途货单。");
                const auto Quote = Transit::Quote(EGHRoute::Freight, C.Planet, GetDefault<UGHPlanetCatalog>()->DefaultId, C.Quantity);
                if (!Quote.Valid() || C.Now > MAX_int64 - Quote.Seconds) return TEXT("托运航线不可用。");
                Effect.Coins = -Quote.Coins;
                Entry.Fee = Quote.Coins;
                G->Shipment = Entry;
                G->Shipment.At += Quote.Seconds;
            }
            else G->Stock[C.Material] = Next;
            Effect.Materials[C.Material] = -Delta;
            LogGoods(State, *G, MoveTemp(Entry));
            return {};
        }

        if (!bLeader) return TEXT("仅会长可以管理公会。");
        switch (Action)
        {
        case A::Invite:
            if (!bPeer || Other || !G->Member.IsEmpty() || !G->Invitation.IsEmpty()) return TEXT("暂不可邀请该成员。");
            G->Invitation = C.Peer;
            break;
        case A::CancelInvite:
            if (G->Invitation.IsEmpty()) return TEXT("邀请已失效。");
            G->Invitation.Reset();
            break;
        case A::Promote:
        case A::Demote:
            if (G->Member.IsEmpty() || G->bKeeper == (Action == A::Promote)) return TEXT("请核对仓管身份。");
            G->bKeeper = Action == A::Promote;
            break;
        case A::Propose:
        case A::Accept:
            // 单向提议不占用对方的盟约。收到提议时必须显式接受，不能用提议绕过确认。
            if (!bPeer || !Other || Other->Leader != C.Peer || !G->Pact.IsEmpty() ||
                (Action == A::Accept) != (Other->Pact == C.Me)) return TEXT("请核对双方盟约。");
            G->Pact = C.Peer;
            break;
        case A::Break:
            if (G->Pact.IsEmpty()) return TEXT("没有待处理的盟约。");
            if (auto* Peer = GuildOf(State.Charters, G->Pact); Peer && Peer->Pact == C.Me) Peer->Pact.Reset();
            G->Pact.Reset();
            break;
        case A::Transfer:
        case A::Disband:
            if (Action == A::Transfer && (!bPeer || G->Member != C.Peer)) return TEXT("只能移交给当前名单中的成员。");
            if (Action == A::Disband && (!G->Member.IsEmpty() || !G->Empty()))
                return TEXT("解散前请清空仓库、在途货物和成员。");
            // 盟约基于两位会长的授权，不跟随领导权自动转让。
            for (auto& Row : State.Charters) if (Row.Pact == C.Me) Row.Pact.Reset();
            if (Action == A::Disband)
                State.Charters.RemoveAll([&](const auto& Row){ return Row.Leader == C.Me; });
            else
            {
                G->Pact.Reset();
                Swap(G->Leader, G->Member);
                G->bKeeper = false;
            }
            break;
        default: return TEXT("无效公会操作。");
        }
        return {};
    }
}
