#include "UI/Coop/GHCoopPanel.h"
#include "Galaxy/GHTransit.h"
#include "Planet/GHPlanetCatalog.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Coop
{
    static void GuildStore(FPanel& P, const FGHCharter& G, bool bCanShip, const FGHInventoryReservation& Pending)
    {
        using namespace UIStyle;
        using A = EGuild;
        P.Line(FString::Printf(TEXT("主星公会仓    ·    每种上限 %d 件，含在途货物"), GuildLimit), Cyan);
        P.Line(TEXT("存入和托运的物资归公会，退会不返还。只有会长和仓管可在主星取货。"));
        const auto& Freight = G.Shipment;
        if (Freight.At)
            P.Countdown(FString::Printf(TEXT("%s → 主星   %s ×%d    入库倒计时"), *Freight.Planet,
                Inventory::MaterialName(Freight.Material), Freight.Quantity), Freight.At);
        else if (P.C.bResource && !bCanShip) P.Line(TEXT("请先在主星与成员或盟会共同建成货站。"), Gold);

        const auto Bag = P.Bag.Layout.Materials();
        if (!Bag) return;
        for (int32 Item = 0; Item < G.Stock.Num(); ++Item)
        {
            const int32 Held = (*Bag)[Item], Stored = G.Stock[Item];
            if (!Held && !Stored) continue;
            const auto Row = SNew(SHorizontalBox);
            Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)
            [
                MakeCaption(FText::FromString(FString::Printf(TEXT("%s    背包 %d    公会仓 %d"),
                    Inventory::MaterialName(Item), Held, Stored)), 12, Light, false)
            ];
            const auto Offer = [&](A Action, int32 Count)
            {
                if (Count <= 0) return;
                if (Action == A::Withdraw)
                {
                    // 数量上限只给出候选值，按专服的格位和交付预留规则逐笔试算。
                    Inventory::FAmounts Delta{};
                    Delta[Item] = Count;
                    auto Candidate = P.Bag;
                    if (Pending.PlanMaterials(Candidate, Delta) != Inventory::EChange::Success) return;
                }
                FString Label;
                if (Action == A::Ship)
                {
                    const auto Cost = Transit::Quote(EGHRoute::Freight, P.C.Planet, GetDefault<UGHPlanetCatalog>()->DefaultId, Count);
                    if (!Cost.Valid()) return;
                    Label = FString::Printf(TEXT("托运 %d · %d 星币 · %d 秒"), Count, Cost.Coins, Cost.Seconds);
                }
                else Label = FString::Printf(TEXT("%s %d"), Action == A::Deposit ? TEXT("存入") : TEXT("取出"), Count);
                Row->AddSlot().AutoWidth().Padding(2,0)[P.MakeButton(Label, Action, Item, Count)];
            };
            const int32 Count = FMath::Min(Held, G.Space(Item));
            if (P.C.bHub)
            {
                Offer(A::Deposit, FMath::Min(Count, 1));
                if (Count > 1) Offer(A::Deposit, Count);
                if (G.CanTake(P.C.Me))
                {
                    const int32 Take = P.Bag.ReceiveAmount(Item, Stored);
                    Offer(A::Withdraw, FMath::Min(Take, 1));
                    if (Take > 1) Offer(A::Withdraw, Take);
                }
            }
            else if (bCanShip && !Freight.At)
            {
                Offer(A::Ship, FMath::Min(Count, 1));
                if (Count > 1) Offer(A::Ship, FMath::Min(Count, Transit::Hold));
            }
            P.Body->AddSlot().AutoHeight().Padding(0,2)[Row];
        }
    }

    static void GuildLedger(FPanel& P, const FGHGuild& State, int64 Count)
    {
        using A = EGuild;
        if (State.Ledger.IsEmpty()) return;
        const int64 Pages = 1 + (Count - 1) / LedgerPageSize;
        P.Line(FString::Printf(TEXT("公会物资流水    ·    最新在前    ·    第 %lld / %lld 页"),
            int64(State.Page) + 1, Pages), UIStyle::Cyan);
        for (const auto& E : State.Ledger)
        {
            const auto Action = A(E.Action);
            const TCHAR* Kind = Action == A::Deposit ? TEXT("存入") : Action == A::Withdraw ? TEXT("取出") :
                Action == A::Ship ? TEXT("发货") : Action == A::Arrive ? TEXT("到仓") :
                Action == A::Assist ? TEXT("盟会协建") : TEXT("共建");
            P.Line(FString::Printf(TEXT("%s UTC   %s · %s   %s %s ×%d    运费 %d    结存 %d"),
                *FDateTime::FromUnixTimestamp(E.At).ToString(TEXT("%m-%d %H:%M")), *E.Actor, *E.Planet,
                Kind, Inventory::MaterialName(E.Material), E.Quantity, E.Fee, E.Balance), UIStyle::Muted);
        }
        if (State.Page > 0) P.Button(TEXT("上一页"), A::Refresh, INDEX_NONE, State.Page - 1);
        if (State.Page < MAX_int32 && State.Page + 1 < Pages)
            P.Button(TEXT("下一页"), A::Refresh, INDEX_NONE, State.Page + 1);
    }

    void GuildPanel(FPanel& P, const FGHGuild& State, const FGHInventoryReservation& Pending)
    {
        using namespace UIStyle;
        using A = EGuild;
        const auto& C = P.C;
        const auto* G = State.Find(C.Me);
        const auto* Other = State.Find(C.Peer);
        if (!G)
        {
            P.Line(TEXT("在主星创建公会或接受邀请。公会和联盟均不改变个人家园产权。"), Cyan);
            if (!C.bHub) return;
            if (Other && Other->Invitation == C.Me) P.Button(TEXT("接受邀请 · 会长 ") + C.Peer, A::Join);
            P.Button(TEXT("创建公会"), A::Create);
            return;
        }

        const bool bLeader = G->Leader == C.Me;
        const auto* Ally = State.Ally(*G);
        P.Line(FString::Printf(TEXT("会长 %s    ·    %s %s"), *G->Leader, G->bKeeper ? TEXT("仓管") : TEXT("成员"),
            G->Member.IsEmpty() ? TEXT("空缺") : *G->Member), Cyan);
        if (Ally) P.Line(TEXT("盟会 · ") + Ally->Leader + TEXT("    共享货站航线，双方仓库独立。"), Gold);
        if (C.bHub && bLeader)
        {
            if (!G->Member.IsEmpty())
            {
                P.Button(G->bKeeper ? TEXT("收回仓管") : TEXT("授权仓管"), G->bKeeper ? A::Demote : A::Promote);
                if (G->Member == C.Peer) P.Button(TEXT("移交会长 · 原盟约将解除"), A::Transfer);
                P.Button(TEXT("移除成员"), A::Remove);
            }
            else if (!G->Invitation.IsEmpty()) P.Button(TEXT("撤回邀请 · ") + G->Invitation, A::CancelInvite);
            else if (!C.Peer.IsEmpty() && !Other) P.Button(TEXT("邀请入会 · ") + C.Peer, A::Invite);

            if (!G->Pact.IsEmpty()) P.Button(Ally ? TEXT("解除联盟") : TEXT("撤回盟约提议"), A::Break);
            else if (Other && Other != G && Other->Leader == C.Peer)
            {
                if (Other->Pact == C.Me) P.Button(TEXT("接受结盟 · ") + C.Peer, A::Accept);
                else P.Button(TEXT("提议结盟 · ") + C.Peer, A::Propose);
            }
            if (G->Member.IsEmpty() && G->Empty()) P.Button(TEXT("解散空公会 · 货站与建设进度将清除"), A::Disband);
        }
        else if (C.bHub) P.Button(TEXT("退出公会 · 已存物资留在公会仓"), A::Leave);

        if (G->bDepot) P.Line(TEXT("公会货站已建成，可从资源星托运到主星公会仓。"), Cyan);
        else
        {
            P.Line(FString::Printf(TEXT("货站共建 %d / 2    ·    两位不同的成员或盟友各投入 %d 木板。"),
                G->Builder.IsEmpty() ? 0 : 1, GuildPlanks), Gold);
            if (C.bHub && G->Builder != C.Me) P.Button(TEXT("共建货站"), A::Build);
        }
        if (C.bHub && bLeader && Ally && Ally->Leader == C.Peer && !Ally->bDepot &&
            !Ally->Builder.IsEmpty() && Ally->Builder != C.Me)
            P.Button(FString::Printf(TEXT("协助盟会 · 投入 %d 木板"), GuildPlanks), A::Assist);
        GuildStore(P, *G, G->bDepot || (Ally && Ally->bDepot), Pending);
        GuildLedger(P, State, G->EntryCount);
    }
}
