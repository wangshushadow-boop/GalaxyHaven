#include "Journey/GHJourneyPlans.h"
#include "Journey/GHJourneyRules.h"
#include "Journey/GHJourney.h"
#include "Journey/GHQuestCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GameFramework/PlayerController.h"
#include <gametools/resource/harvest.hpp>

namespace GH::Journey
{
    using namespace GH::Inventory;
    using P = EGHParam;

    static FString CheckAmount(TConstArrayView<double> Values, int32 Item, int32 Amount, const TCHAR* Table, int32 Id)
    {
        if (Item < 0 || Item >= ResourceCount)
            return FString::Printf(TEXT("%s Id=%d 的材料索引 %d 无效"), Table, Id, Item);
        const P Key = Item == Wood ? P::WoodLimit : P::MaterialLimit;
        const int32 Limit = int32(Values[uint16(Key)]);
        if (Amount <= Limit) return {};
        return FString::Printf(TEXT("%s Id=%d 的%s数量 %d 超过 %s=%d"),
            Table, Id, Resources[Item].Name, Amount, Debug::Def(Key).Key, Limit);
    }

    FString CheckQuantities(const FGHJourneyCatalog& Catalog, TConstArrayView<double> Values)
    {
        // 对同料工单也分别校验全额投入和产出，净额无法判定能否开工和领取。
        const auto Quantity = [Values](const FGHJourneyNumber& N)
        {
            return N.Parameter < uint16(P::Count) ? int32(Values[N.Parameter]) : N.Constant;
        };
        using K = EGHJourneyKind;
        for (const auto& Entry : Catalog.Entries)
        {
            if (Entry.Item < ResourceCount)
            {
                const auto* Field = Entry.Kind == K::Work ? TEXT("Recipes.Quantity") : TEXT("Shops.Quantity");
                auto Error = CheckAmount(Values, Entry.Item, Quantity(Entry.Quantity), Field, Entry.Id);
                if (!Error.IsEmpty()) return Error;
            }
            const auto* InputField = Entry.Kind == K::Facility ? TEXT("FacilityCosts.Quantity") : TEXT("RecipeInputs.Quantity");
            for (const auto& Input : Entry.Inputs)
            {
                auto Error = CheckAmount(Values, Input.Item, Quantity(Input.Quantity), InputField, Entry.Id);
                if (!Error.IsEmpty()) return Error;
            }
        }
        return {};
    }

    FString Validate(TConstArrayView<double> Values, const TBitArray<>& Seen, UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto Changed = [&Seen](P Id){ return Seen[uint16(Id)]; };
        const auto Amount = [Values](P Id){ return int32(Values[uint16(Id)]); };
        if (Changed(P::LootOne) || Changed(P::LootTwo) || Changed(P::LootThree))
        {
            if (Values[uint16(P::LootOne)] + Values[uint16(P::LootTwo)] + Values[uint16(P::LootThree)] == 0 ||
                (Game && !Game->Catalogs().Quests().AllowsWeights(Values)))
                return TEXT("每张掉落表至少一项权重须大于零");
        }
        const bool bLimits = Changed(P::WoodLimit) || Changed(P::MaterialLimit);
        for (P Key : {P::ChestCost, P::BowWood, P::WoodYield, P::MetalYield})
        {
            const P Limit = Key == P::MetalYield ? P::MaterialLimit : P::WoodLimit;
            if ((bLimits || Changed(Key)) && Amount(Key) > Amount(Limit))
                return FString::Printf(TEXT("%s=%d 超过 %s=%d"),
                    Debug::Def(Key).Key, Amount(Key), Debug::Def(Limit).Key, Amount(Limit));
        }

        // 运行中只读取本局目录。导入、启动和显式保存时还没有本局目录，从当前批次的表构造。
        if (bLimits || Changed(P::SellMetalCount) || Changed(P::SellWoodCount) || Changed(P::OrderWood) ||
            Changed(P::OrderPlanks) || Changed(P::GearMetal) || Changed(P::GearPlank) || Changed(P::MillWood))
        {
            FGHJourneyCatalog Loaded;
            if (!Game)
                if (auto Error = LoadCatalog(Loaded); !Error.IsEmpty()) return Error;
            if (auto Error = CheckQuantities(Game ? Game->Catalogs().Journey() : Loaded, Values); !Error.IsEmpty())
                return Error;
        }
        if (!bLimits) return {};
#if WITH_SERVER_CODE
        // 掉落明细不进入客户端包。专服须保证最小空包也能整份领取。
        if (!World || World->GetNetMode() != NM_Client)
        {
            FGHQuestCatalog Loaded;
            if (!Game)
                if (auto Error = Quests::LoadCatalog(Loaded, nullptr); !Error.IsEmpty()) return Error;
            const auto& QuestsCatalog = Game ? Game->Catalogs().Quests() : Loaded;
            for (const auto& Table : QuestsCatalog.Tables)
                for (const auto& Entry : Table.Entries)
                {
                    auto Error = CheckAmount(Values, Entry.Material, Entry.Amount, TEXT("LootEntries.Amount"), Table.Id);
                    if (!Error.IsEmpty()) return Error;
                }
        }
#endif
        if (!World) return {};
        const auto CheckPlayer = [Values](const FGHInventorySnapshot& Stock, const FGHProductionOrder& Order) -> FString
        {
            if (Stock.Revision >= LastRegularVersion) return TEXT("库存版本已用尽");
            const auto Materials = Stock.Layout.Materials();
            if (!Materials) return TEXT("背包布局无效，无法复核容量");
            for (int32 Item = 0; Item < ResourceCount; ++Item)
            {
                if (Stock.bFreeTerrain && Item >= Soil && Item <= CopperOre) continue;
                const int32 Limit = int32(Values[uint16(Item == Wood ? P::WoodLimit : P::MaterialLimit)]);
                if ((*Materials)[Item] > Limit || Stock.Quantity(Item, false) > Limit)
                    return TEXT("新上限低于现有背包或箱子数量，请先整理物品");
                if (!OrderFits(Order, Item, Limit))
                    return TEXT("容量无法容纳待退原料或工单成品");
            }
            return {};
        };
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            if (!It->IsValid()) continue;
            const auto* Bag = It->Get()->FindComponentByClass<UGHInventoryComponent>();
            const auto* Session = It->Get()->FindComponentByClass<UGHJourney>();
            if (!Bag || !Session || !Bag->GetSnapshot().Revision) continue;
            if (auto Error = CheckPlayer(Bag->GetSnapshot(),Session->State().Order); !Error.IsEmpty()) return Error;
        }
        if (const auto* Mode = World->GetAuthGameMode<AGHInventoryGameMode>())
        {
            for (const auto& Pair : Mode->PlayerSlots())
            {
                const auto& Saved = Pair.Value.Offline;
                if (!Saved) continue;
                if (auto Error = CheckPlayer(Saved->Inventory.Snapshot,Saved->Journey.Journal.Order); !Error.IsEmpty()) return Error;
            }
        }
        return {};
    }

    FSelection SelectDefinition(const AGHGalaxyGameState& State, EGHAction Action, int32 Id,
        TOptional<int32> ExpectedVersion)
    {
        using A = EGHAction;
        using R = EGHResult;
        FSelection Selected;
        const auto Find = [&](const auto& Catalog, auto& Entry)
        {
            Selected.Version = Catalog.Version;
            if (Id <= 0) Selected.Result = R::Invalid;
            else if (ExpectedVersion && (!Catalog.Version || *ExpectedVersion != Catalog.Version))
                Selected.Result = R::Stale;
            else
            {
                Entry = Catalog.Find(Id);
                if (!Entry) Selected.Result = R::Invalid;
            }
        };
        switch (Action)
        {
        case A::Accept: Find(State.Catalogs().Quests(), Selected.Quest); break;
        case A::Learn: case A::Dash: Find(State.Catalogs().Skills(), Selected.Skill); break;
        case A::Trade: case A::StartRecipe: case A::CraftRecipe: case A::BuildMill:
            Find(State.Catalogs().Journey(), Selected.Line);
            if (Selected.Line && !MatchesAction(Action, *Selected.Line)) Selected.Result = R::Invalid;
            break;
        default:
            if (Id || ExpectedVersion.Get(0)) Selected.Result = R::Invalid;
            break;
        }
        return Selected;
    }

    int64 QuoteVersion(EGHAction Action, const UWorld* World, int32 CatalogVersion)
    {
        // 每类报价只检查自身领域版本。取消、松键和已开工单不依赖当前价格。
        if (!World) return RulesVersion;
        P Id;
        switch (Action)
        {
        case EGHAction::Trade: Id = P::BuyMetalPrice; break;
        case EGHAction::StartRecipe: case EGHAction::CraftRecipe:
        case EGHAction::BuildMill: Id = P::OrderWood; break;
        case EGHAction::Learn: case EGHAction::Accept: return int64(RulesVersion) + CatalogVersion;
        default: return RulesVersion;
        }
        if (World->GetNetMode() == NM_Client)
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game) return RulesVersion;
            const auto& Catalog = Game->Catalogs().Journey();
            return int64(RulesVersion) + (Id == P::BuyMetalPrice ? Catalog.TradeRevision : Catalog.RecipeRevision);
        }
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        return Debug::Enabled() && Store ? int64(RulesVersion) + Store->Revision(Id) : RulesVersion;
    }

    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return Game ? ResolveDefinition(Action, Id, Game->Catalogs().Journey()) : nullptr;
    }

    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const FGHJourneyCatalog& Entries)
    {
        const auto* Line = Entries.Find(Id);
        return Line && MatchesAction(Action, *Line) ? Line : nullptr;
    }

    bool MatchesAction(EGHAction Action, const FGHJourneyDefinition& Line)
    {
        using K = EGHJourneyKind;
        switch (Action)
        {
        case EGHAction::Trade: return Line.Kind == K::Buy || Line.Kind == K::Sell;
        case EGHAction::StartRecipe: return Line.Kind == K::Work;
        case EGHAction::BuildMill: return Line.Kind == K::Facility;
        case EGHAction::CraftRecipe: return Line.Kind == K::Craft;
        default: return false;
        }
    }

    EGHResult InventoryResult(EChange Change)
    {
        switch (Change)
        {
        case EChange::Success: return EGHResult::Success;
        case EChange::Insufficient: return EGHResult::Missing;
        case EChange::Already: return EGHResult::Already;
        case EChange::NoCapacity:
        case EChange::NoSlot: return EGHResult::NoRoom;
        case EChange::Stale:
        case EChange::Exhausted: return EGHResult::Stale;
        default: return EGHResult::Invalid;
        }
    }

    EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After, const UWorld* World)
    {
        const EResource Item = bWood ? Wood : Metal;
        const int32 Requested = int32(Debug::Read(World, bWood ? P::WoodYield : P::MetalYield));
        const auto Plan = gametools::resource::plan_harvest(Remaining, Requested, 1, Bag.Limit(Item) - Bag.Quantity(Item));
        if (Plan.status == gametools::resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != gametools::resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        const auto Result = InventoryResult(Bag.PlanMaterials(Changes));
        if (Result == EGHResult::Success) After = Plan.remaining_after;
        return Result;
    }
}
