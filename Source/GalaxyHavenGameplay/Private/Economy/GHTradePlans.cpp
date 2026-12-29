#include "Economy/GHTradePlans.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include <gametools/economy/trade.hpp>

namespace GH::Economy
{
    using namespace GH::Inventory;
    using namespace gametools;

    TOptional<FPrice> Price(const FGHOffer* Line, const UWorld* World)
    {
        if (!Line || !Line->IsTrade()) return {};
        const uint8 Material = Line->Material();
        if (Material >= MaterialCount()) return {};
        const bool Sell = Line->Kind == EGHOfferKind::Sell;
        const int32 Quantity = Line->Quantity.Get(World);
        const auto Q = economy::quote(Line->UnitPrice.Get(World), Quantity, 0);
        if (Q.status != economy::TradeStatus::Success) return {};
        return FPrice{EResource(Material), Sell ? -Quantity : Quantity, Sell ? Q.seller_gets : -Q.buyer_pays};
    }

    EGHResult ApplyBalance(int64& Balance, int64 Delta)
    {
        const auto Plan = economy::plan_balance(Balance, Delta);
        switch (Plan.status)
        {
        case economy::TradeStatus::Success:
            Balance = Plan.balance_after;
            return EGHResult::Success;
        case economy::TradeStatus::InsufficientFunds: return EGHResult::Funds;
        case economy::TradeStatus::Overflow: return EGHResult::WalletLimit;
        default: return EGHResult::Invalid;
        }
    }

    EGHResult Exchange(const FGHOffer* Line, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World)
    {
        const auto Offer = Price(Line, World);
        if (!Offer) return EGHResult::Invalid;
        int64 After = Balance;
        if (const auto Wallet = ApplyBalance(After, Offer->Coins); Wallet != EGHResult::Success) return Wallet;
        FAmounts Changes{};
        Changes[Offer->Item] = Offer->Quantity;
        const auto Result = InventoryResult(Bag.PlanMaterials(Changes));
        if (Result == EGHResult::Success) Balance = After;
        return Result;
    }
}
