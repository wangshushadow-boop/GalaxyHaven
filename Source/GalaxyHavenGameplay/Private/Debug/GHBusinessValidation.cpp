#include "Debug/GHBusinessValidation.h"
#include "Data/GHDataTables.h"
#include "Data/GHOfferRules.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHOrderRules.h"
#include "Rewards/GHLootTable.h"
#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GameFramework/PlayerController.h"

namespace GH::Debug
{
    using namespace GH::Inventory;
    using P = EGHParam;

    FString ValidateLimits(const FGHInventorySnapshot& Stock, const FGHJournal& Journal, int32 WoodLimit, int32 MaterialLimit)
    {
        if (Stock.Chest.Num() != MaterialCount()) return TEXT("仓库容量数据无效");
        const bool bChanged = Stock.WoodLimit != WoodLimit || Stock.MaterialLimit != MaterialLimit;
        if (!bChanged)
        {
            for (int32 Item = 0; Item < MaterialCount(); ++Item)
                if (Stock.Quantity(Item, false) > Stock.Limit(Item)) return TEXT("仓库存量超过星球上限");
            return {};
        }
        if (Stock.Revision >= LastRegularVersion) return TEXT("库存版本已用尽");
        const auto Materials = Stock.Layout.Materials();
        if (!Materials) return TEXT("背包布局无效，无法复核容量");
        auto Next = Stock;
        Next.WoodLimit = WoodLimit;
        Next.MaterialLimit = MaterialLimit;
        ++Next.Revision;
        for (int32 Item = 0; Item < MaterialCount(); ++Item)
        {
            const int32 Limit = Next.Limit(Item);
            if ((*Materials)[Item] > Limit || Stock.Quantity(Item, false) > Limit)
                return TEXT("新上限低于现有背包或箱子数量，请先整理物品");
            bool bFits = true;
            Journal.Production.ForEachOrder([&](const auto& Order)
            {
                bFits &= GH::Production::OrderFits(Order, Item, Limit);
            });
            if (!bFits)
                return TEXT("容量无法容纳待退原料或工单成品");
        }
        if (Journal.PendingGrants().Check(Next) != EChange::Success)
            return TEXT("剩余库存操作次数不足以完成委托或交付工单");
        return {};
    }

    FString ValidateBusiness(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto Changed = [&Seen](P Id){ return Seen[uint16(Id)]; };
        const auto Amount = [Values](P Id){ return int32(Values[uint16(Id)]); };
        if (Changed(P::LootOne) || Changed(P::LootTwo) || Changed(P::LootThree))
        {
            if (Values[uint16(P::LootOne)] + Values[uint16(P::LootTwo)] + Values[uint16(P::LootThree)] == 0 ||
                (Game && !Game->Catalogs().Loot().AllowsWeights(Values)))
                return TEXT("每张掉落表至少一项权重须大于零");
        }
        const bool bLimits = Changed(P::WoodLimit) || Changed(P::MaterialLimit);
        TArray<TPair<P, P>, TInlineAllocator<4>> Costs;
        for (P Key : {P::ChestCost, P::BowWood}) Costs.Emplace(Key, P::WoodLimit);
        for (const auto& Source : Resource::CampSources)
            Costs.Emplace(Source.YieldParam, Source.Item == Wood ? P::WoodLimit : P::MaterialLimit);
        for (const auto& [Key, Limit] : Costs)
            if ((bLimits || Changed(Key)) && Amount(Key) > Amount(Limit))
                return FString::Printf(TEXT("%s=%d 超过 %s=%d"),
                    Debug::Def(Key).Key, Amount(Key), Debug::Def(Limit).Key, Amount(Limit));

        // 运行中只读取本局目录。导入、启动和显式保存时还没有本局目录，从当前批次的表构造。
        bool bCheckOffers = bLimits;
        for (const auto& Item : Definitions())
            if (Item.Field != EGHOfferField::None && Changed(Item.Id))
            {
                bCheckOffers = true;
                break;
            }
        if (bCheckOffers)
        {
            FGHOffers Loaded;
            if (!Game)
                if (auto Error = Offers::LoadCatalog(Loaded); !Error.IsEmpty()) return Error;
            const auto& Catalogs = Game ? Game->Catalogs().Offers() : Loaded;
            for (const auto* Catalog : {&Catalogs.Shops, &Catalogs.Recipes, &Catalogs.Facilities})
                if (auto Error = Offers::CheckQuantities(*Catalog, Values); !Error.IsEmpty()) return Error;
            TArray<Offers::FMarket, TInlineAllocator<6>> Markets;
            Markets.Add({&Catalogs, Values});
            // 免费转乘可组合本星试调价、其他星实价以及尚未开星的基准价。
            if (const auto* Host = World ? FGHGalaxyHost::For(*World) : nullptr)
            {
                Markets.Add({&Catalogs, Data::ParameterDefaults()});
                for (const auto& [Id, Peer] : Host->Worlds)
                    if (Peer.IsValid() && Peer.Get() != World)
                        if (const auto* Other = Peer->GetGameState<AGHGalaxyGameState>())
                            Markets.Add({&Other->Catalogs().Offers(), {}});
            }
            if (auto Error = Offers::CheckEconomy(Markets); !Error.IsEmpty()) return Error;
        }
        if (!bLimits) return {};
#if WITH_SERVER_CODE
        // 掉落明细不进入客户端包。专服须保证最小空包也能整份领取。
        if (!World || World->GetNetMode() != NM_Client)
        {
            FGHLootCatalog Loaded;
            if (!Game)
                if (auto Error = Rewards::LoadCatalog(Loaded, nullptr); !Error.IsEmpty()) return Error;
            const auto& LootCatalog = Game ? Game->Catalogs().Loot() : Loaded;
            for (const auto& Table : LootCatalog.Tables)
                for (const auto& Entry : Table.Entries)
                {
                    auto Error = Offers::CheckAmount(Values, Entry.Material, Entry.Amount, TEXT("LootEntries.Amount"), Table.Id);
                    if (!Error.IsEmpty()) return Error;
                }
        }
#endif
        if (!World) return {};
        const auto CheckPlayer = [Amount](const FGHInventorySnapshot& Stock, const FGHJournal& Journal)
        {
            return ValidateLimits(Stock, Journal, Amount(P::WoodLimit), Amount(P::MaterialLimit));
        };
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            if (!It->IsValid()) continue;
            const auto* Bag = It->Get()->FindComponentByClass<UGHInventoryComponent>();
            const auto* Session = It->Get()->FindComponentByClass<UGHPlayerSession>();
            if (!Bag || !Session || !Bag->GetSnapshot().Revision) continue;
            if (auto Error = CheckPlayer(Bag->GetSnapshot(),Session->State()); !Error.IsEmpty()) return Error;
        }

        const auto* Host = Game && World->GetAuthGameMode<AGHInventoryGameMode>() ? FGHGalaxyHost::For(*World) : nullptr;
        if (!Host) return {};
        const auto& Planet = Game->GetChart().Generation.PlanetId;
        for (const auto& [Id, Slot] : Host->Players)
        {
            if (Slot.Current == Planet)
            {
                if (!Slot.Offline) continue;
                auto Error = CheckPlayer(Slot.Offline->Inventory.Snapshot, Slot.Offline->Session.Journal);
                if (!Error.IsEmpty()) return Error;
            }
            else if (const auto* Local = Slot.Holds.Find(Planet))
            {
                // 离星玩家在本星只保有箱子，随身物品在抵达时复核。
                FGHInventorySnapshot Chest;
                Chest.WoodLimit = Amount(P::WoodLimit);
                Chest.MaterialLimit = Amount(P::MaterialLimit);
                const auto* Owner = Slot.Online.Get();
                const auto* Bag = Owner ? Owner->FindComponentByClass<UGHInventoryComponent>() : nullptr;
                Chest.bFreeTerrain = Slot.Offline ? Slot.Offline->Inventory.Snapshot.bFreeTerrain :
                    Bag && Bag->GetSnapshot().bFreeTerrain;
                Chest.Chest = Local->Inventory.Chest;
                if (auto Error = CheckPlayer(Chest, {}); !Error.IsEmpty()) return Error;
            }
        }
        return {};
    }
}
