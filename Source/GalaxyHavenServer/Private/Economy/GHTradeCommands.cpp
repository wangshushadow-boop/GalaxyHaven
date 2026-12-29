#include "Players/GHPlayerTransactions.h"
#include "Economy/GHTradePlans.h"

EGHResult GH::Economy::Trade(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    auto Wallet = C.Journal.Wallet;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        return Exchange(C.Selection.Line, Bag, Wallet.Balance, Session.GetWorld());
    }, [&]{ Session.CommitWallet(Wallet); });
}
