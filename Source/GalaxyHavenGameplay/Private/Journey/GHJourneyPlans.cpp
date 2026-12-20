#include "Journey/GHJourneyPlans.h"
#include "Journey/GHJourneyRules.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include <gametools/crafting/recipe.hpp>
#include <gametools/economy/trade.hpp>
#include <gametools/quest/progress.hpp>
#include <gametools/resource/harvest.hpp>
#include <gametools/skill/eligibility.hpp>

namespace GH::Journey
{
    using namespace GH::Inventory;
    using namespace gametools;

    using P = EGHParam;
    static int32 Value(const UWorld* World, P Id) { return int32(Debug::Read(World,Id)); }

    bool OrderFits(const FGHJournal& Order, int32 Item, int32 Limit)
    {
        const bool bRefund = Order.Order == EGHOrder::Running || Order.Order == EGHOrder::Refund;
        const bool bProduct = Order.Order == EGHOrder::Running || Order.Order == EGHOrder::Ready;
        return (!bRefund || Order.Consumed(Item) <= Limit) && (!bProduct || Order.Produced(Item) <= Limit);
    }

    static FString CheckAmount(TConstArrayView<double> Values, int32 Item, int32 Amount, const TCHAR* Table, int32 Id)
    {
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
                (Game && !Game->GetQuestCatalog().AllowsWeights(Values)))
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
            if (auto Error = CheckQuantities(Game ? Game->GetJourneyCatalog() : Loaded, Values); !Error.IsEmpty())
                return Error;
        }
        if (bLimits || Changed(P::StoneWallCost))
        {
            FGHWallCatalog Loaded;
            if (!Game)
                if (auto Error = Building::LoadWallCatalog(Loaded, nullptr); !Error.IsEmpty()) return Error;
            const auto& Walls = Game ? Game->GetWallCatalog() : Loaded;
            for (const auto& Wall : Walls.Entries)
                for (int32 Item = 0; Item < Wall.Costs.Num(); ++Item)
                {
                    const int32 Cost = Item == Stone && Wall.bUseStonePrice ? Amount(P::StoneWallCost) : Wall.Costs[Item];
                    auto Error = CheckAmount(Values, Item, Cost, TEXT("WallCosts.Quantity"), Wall.Id);
                    if (!Error.IsEmpty()) return Error;
                }
        }
        if (!bLimits) return {};
#if WITH_SERVER_CODE
        // 掉落明细不进入客户端包。专服须保证最小空包也能整份领取。
        if (!World || World->GetNetMode() != NM_Client)
        {
            FGHQuestCatalog Loaded;
            if (!Game)
                if (auto Error = Quests::LoadCatalog(Loaded, nullptr); !Error.IsEmpty()) return Error;
            const auto& QuestsCatalog = Game ? Game->GetQuestCatalog() : Loaded;
            for (const auto& Table : QuestsCatalog.Tables)
                for (const auto& Entry : Table.Entries)
                {
                    auto Error = CheckAmount(Values, Entry.Material, Entry.Amount, TEXT("LootEntries.Amount"), Table.Id);
                    if (!Error.IsEmpty()) return Error;
                }
        }
#endif
        if (!World) return {};
        for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        {
            if (!It->IsValid()) continue;
            const auto* Component = It->Get()->FindComponentByClass<UGHInventoryComponent>();
            const auto* Session = It->Get()->FindComponentByClass<UGHJourney>();
            const auto* Stock = Component ? &Component->GetSnapshot() : nullptr;
            if (Stock && Stock->Revision == MAX_int32) return TEXT("库存版本已用尽");
            for (int32 Item = 0; Item < ResourceCount; ++Item)
            {
                if (Stock && Stock->bFreeTerrain && Item >= Soil && Item <= CopperOre) continue;
                const int32 Limit = int32(Values[uint16(Item == Wood ? P::WoodLimit : P::MaterialLimit)]);
                if (Stock && (Stock->Quantity(Item) > Limit || Stock->Quantity(Item, false) > Limit))
                    return TEXT("新上限低于现有背包或箱子数量，请先整理物品");
                if (Session && !OrderFits(Session->State(), Item, Limit))
                    return TEXT("容量无法容纳待退原料或工单成品");
            }
        }
        return {};
    }

    int64 QuoteVersion(EGHAction Action, const UWorld* World)
    {
        // 每类报价只检查自身领域版本。取消、松键和已开工单不依赖当前价格。
        if (!World) return RulesVersion;
        P Id;
        switch (Action)
        {
        case EGHAction::Trade: case EGHAction::SellMetal: case EGHAction::SellWood:
        case EGHAction::BuyBrick: case EGHAction::BuyMetal: Id = P::BuyMetalPrice; break;
        case EGHAction::StartRecipe: case EGHAction::CraftRecipe:
        case EGHAction::Craft: case EGHAction::BuildMill: case EGHAction::Start: Id = P::OrderWood; break;
        case EGHAction::Learn:
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            return Game ? int64(RulesVersion) + Game->GetSkillCatalog().Version : RulesVersion;
        }
        case EGHAction::Accept:
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            return Game ? int64(RulesVersion) + Game->GetQuestCatalog().Version : RulesVersion;
        }
        default: return RulesVersion;
        }
        if (World->GetNetMode() == NM_Client)
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game) return RulesVersion;
            const auto& Catalog = Game->GetJourneyCatalog();
            return int64(RulesVersion) + (Id == P::BuyMetalPrice ? Catalog.TradeRevision : Catalog.RecipeRevision);
        }
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        return Debug::Enabled() && Store ? int64(RulesVersion) + Store->Revision(Id) : RulesVersion;
    }

    // 旧命令保留默认编号。新内容通过通用行为和定义号访问。
    int32 DefaultId(EGHAction Action)
    {
        switch (Action)
        {
        case EGHAction::SellMetal: return 1001;
        case EGHAction::SellWood: return 1002;
        case EGHAction::BuyBrick: return 1003;
        case EGHAction::BuyMetal: return 1004;
        case EGHAction::Start: return 2001;
        case EGHAction::Craft: return 2002;
        case EGHAction::BuildMill: return 8001;
        default: return 0;
        }
    }

    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return Game ? ResolveDefinition(Action, Id, Game->GetJourneyCatalog()) : nullptr;
    }

    const FGHJourneyDefinition* ResolveDefinition(EGHAction Action, int32 Id, const FGHJourneyCatalog& Entries)
    {
        using K = EGHJourneyKind;
        const int32 Legacy = Action == EGHAction::BuildMill ? 0 : DefaultId(Action);
        if (Legacy && Id && Id != Legacy) return nullptr;
        const auto* Line = Entries.Find(Legacy ? Legacy : Id);
        if (!Line) return nullptr;
        switch (Action)
        {
        case EGHAction::Trade: return Line->Kind == K::Buy || Line->Kind == K::Sell ? Line : nullptr;
        case EGHAction::SellMetal: return Line->Kind == K::Sell && Line->Item == Metal ? Line : nullptr;
        case EGHAction::SellWood: return Line->Kind == K::Sell && Line->Item == Wood ? Line : nullptr;
        case EGHAction::BuyBrick: return Line->Kind == K::Buy && Line->Item == Brick ? Line : nullptr;
        case EGHAction::BuyMetal: return Line->Kind == K::Buy && Line->Item == Metal ? Line : nullptr;
        case EGHAction::Start: return Line->Kind == K::Work && !Line->FacilityId && Line->Item == Plank &&
            Line->Inputs.Num() == 1 && Line->Inputs[0].Item == Wood ? Line : nullptr;
        case EGHAction::StartRecipe: return Line->Kind == K::Work ? Line : nullptr;
        case EGHAction::BuildMill: return Line->Kind == K::Facility ? Line : nullptr;
        case EGHAction::CraftRecipe: case EGHAction::Craft: return Line->Kind == K::Craft ? Line : nullptr;
        default: return nullptr;
        }
    }

    TOptional<FPrice> Price(int32 Id, const UWorld* World)
    {
        return Price(ResolveDefinition(EGHAction::Trade, Id, World), World);
    }

    TOptional<FPrice> Price(const FGHJourneyDefinition* Line, const UWorld* World)
    {
        if (!Line || Line->Item >= ResourceCount ||
            (Line->Kind != EGHJourneyKind::Buy && Line->Kind != EGHJourneyKind::Sell)) return {};
        const bool Sell = Line->Kind == EGHJourneyKind::Sell;
        const int32 Quantity = Line->Quantity.Get(World);
        const auto Q = economy::quote(Line->UnitPrice.Get(World), Quantity, 0);
        if (Q.status != economy::TradeStatus::Success) return {};
        return FPrice{EResource(Line->Item), Sell ? -Quantity : Quantity, Sell ? Q.seller_gets : -Q.buyer_pays};
    }

    TOptional<FPrice> Price(EGHAction Action, const UWorld* World)
    {
        const auto* Line = ResolveDefinition(Action, 0, World);
        return Price(Line, World);
    }

    // 所有入账入口共用同一余额边界，不允许先扣款再补偿。
    static bool Adjust(int64& Balance, int64 Delta)
    {
        if (Balance < 0 || Delta < -Balance || Delta > MAX_int64 - Balance) return false;
        Balance += Delta;
        return true;
    }

    EGHResult Exchange(int32 Id, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World)
    {
        return Exchange(ResolveDefinition(EGHAction::Trade, Id, World), Bag, Balance, World);
    }

    EGHResult Exchange(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, int64& Balance, const UWorld* World)
    {
        const auto Offer = Price(Line, World);
        if (!Offer) return EGHResult::Invalid;
        int64 Candidate = Balance;
        if (!Adjust(Candidate, Offer->Coins)) return EGHResult::Funds;
        FAmounts Changes{};
        Changes[Offer->Item] = Offer->Quantity;
        if (!Bag.PlanMaterials(Changes)) return Offer->Quantity < 0 ? EGHResult::Missing : EGHResult::NoRoom;
        Balance = Candidate;
        return EGHResult::Success;
    }

    EGHResult Recipe(int32 Id, FGHInventorySnapshot& Bag, int32& Products, int32& DurationMs, const UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return Recipe(Game ? Game->GetJourneyCatalog().Find(Id) : nullptr, Bag, Products, DurationMs, World);
    }

    EGHResult Recipe(const FGHJourneyDefinition* Line, FGHInventorySnapshot& Bag, int32& Products, int32& DurationMs,
        const UWorld* World, FGHJournal* Order)
    {
        using namespace crafting;
        if (!Line || Bag.Bag.Num() != ResourceCount || Line->Inputs.Num() > ResourceCount) return EGHResult::Invalid;
        const bool bEquipment = Line->Kind == EGHJourneyKind::Craft;
        const bool bWork = Line->Kind == EGHJourneyKind::Work;
        if (!bEquipment && !bWork && Line->Kind != EGHJourneyKind::Facility) return EGHResult::Invalid;
        if (bWork && Line->Item >= ResourceCount) return EGHResult::Invalid;
        if (bEquipment && Bag.Layout.Has(Pack::EEntry::SurveyPack)) return EGHResult::Already;
        // 最后一项代表独立产物。勘探背包由格位布局创建，设施由专服提交时放置。
        Ingredient Inputs[ResourceCount]{};
        int32 Size = 0;
        for (const auto& Input : Line->Inputs)
            Inputs[Size++] = {Input.Item, Input.Quantity.Get(World)};
        const int32 Quantity = Line->Quantity.Get(World);
        const Ingredient Result[]{{bWork ? uint32(Line->Item) : uint32(ResourceCount), Quantity}};
        int32 Counts[ResourceCount + 1]{};
        for (int32 I = 0; I < ResourceCount; ++I) Counts[I] = Bag.Bag[I];
        RecipeLine Lines[ResourceCount + 1]{};
        const auto Plan = plan_recipe({Inputs, size_t(Size)}, Result, 1, Counts, Lines);
        if (Plan.status == RecipeStatus::InsufficientMaterials) return EGHResult::Missing;
        if (Plan.status != RecipeStatus::Success) return EGHResult::Invalid;
        // 同一材料可同时出现在两端。先独立检查全额投入，再按扣料后的余量检查成品容量。
        if (bWork && Quantity > Bag.Limit(Line->Item) - (Counts[Line->Item] - Lines[Line->Item].consume))
            return EGHResult::NoRoom;
        FAmounts Changes{};
        for (int32 I = 0; I < ResourceCount; ++I) Changes[I] = -Lines[I].consume;
        if (!Bag.PlanMaterials(Changes, bEquipment)) return EGHResult::NoRoom;
        Products = Lines[Result[0].index].produce;
        DurationMs = Line->DurationMs.Get(World);
        if (Order)
        {
            Order->OrderInputs.SetNumUninitialized(ResourceCount);
            Order->OrderOutputs.SetNumUninitialized(ResourceCount);
            for (int32 I = 0; I < ResourceCount; ++I)
            {
                Order->OrderInputs[I] = Lines[I].consume;
                Order->OrderOutputs[I] = Lines[I].produce;
            }
        }
        return EGHResult::Success;
    }

    EGHResult StartOrder(const FGHJourneyDefinition* Line, int32 FacilityId, FGHInventorySnapshot& Bag,
        FGHJournal& Order, const UWorld* World)
    {
        if (!Line || Line->Kind != EGHJourneyKind::Work || (Line->FacilityId && Line->FacilityId != FacilityId))
            return EGHResult::Invalid;
        int32 Products = 0;
        const auto Result = Recipe(Line, Bag, Products, Order.OrderDurationMs, World, &Order);
        if (Result != EGHResult::Success) return Result;
        Order.OrderDefinitionId = Line->Id;
        Order.OrderFacilityId = FacilityId;
        return EGHResult::Success;
    }

    EGHResult CollectOrder(const FGHJournal& Order, FGHInventorySnapshot& Bag)
    {
        // 领取时只认开工快照。整笔原料或成品必须一次入包，失败保留工单供重试。
        if (Order.Order != EGHOrder::Ready && Order.Order != EGHOrder::Refund) return EGHResult::NotReady;
        const auto& Amounts = Order.Order == EGHOrder::Ready ? Order.OrderOutputs : Order.OrderInputs;
        if (Amounts.Num() != ResourceCount) return EGHResult::Invalid;
        FAmounts Delta{};
        for (int32 I = 0; I < ResourceCount; ++I)
        {
            if (Amounts[I] < 0) return EGHResult::Invalid;
            Delta[I] = Amounts[I];
        }
        return Bag.PlanMaterials(Delta) ? EGHResult::Success : EGHResult::NoRoom;
    }

    EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After, const UWorld* World)
    {
        const EResource Item = bWood ? Wood : Metal;
        const auto Plan = resource::plan_harvest(Remaining, Value(World,bWood ? P::WoodYield : P::MetalYield),
            1, Bag.Limit(Item) - Bag.Quantity(Item));
        if (Plan.status == resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        if (!Bag.PlanMaterials(Changes)) return EGHResult::NoRoom;
        After = Plan.remaining_after;
        return EGHResult::Success;
    }

    EGHResult AcceptQuest(FGHJournal& State, const FGHQuestDefinition* Offer)
    {
        using namespace quest;
        if (!Offer) return EGHResult::Invalid;
        if (State.ClaimedQuests.Contains(Offer->Id)) return EGHResult::Already;
        if (State.Quest == EGHQuest::Active || State.Quest == EGHQuest::Ready)
            return State.QuestId == Offer->Id ? EGHResult::Already : EGHResult::Busy;
        const auto Plan = advance(Offer->Target, {}, {EventKind::Accept});
        if (Plan.status != QuestStatus::Success) return EGHResult::Invalid;
        State.QuestId = Offer->Id;
        State.QuestLabel = Offer->Label;
        State.QuestMonsterId = Offer->MonsterId;
        State.QuestTarget = Offer->Target;
        State.QuestReward = Offer->Reward;
        State.QuestProgress = Plan.next.current;
        State.Quest = EGHQuest(Plan.next.stage);
        return EGHResult::Success;
    }

    bool CreditDefeat(FGHJournal& State, int32 MonsterId)
    {
        using namespace quest;
        if (State.Quest != EGHQuest::Active || State.QuestMonsterId != MonsterId) return false;
        const auto Plan = advance(State.QuestTarget, {Stage::Active, State.QuestProgress}, {EventKind::Progress, 1});
        if (Plan.status != QuestStatus::Success) return false;
        State.QuestProgress = Plan.next.current;
        State.Quest = EGHQuest(Plan.next.stage);
        return true;
    }

    EGHResult TurnIn(FGHJournal& State)
    {
        using namespace quest;
        if (State.Quest == EGHQuest::Claimed) return EGHResult::Already;
        const auto Plan = advance(State.QuestTarget, {Stage(State.Quest), State.QuestProgress}, {EventKind::Claim});
        if (!Plan.claim_requested) return EGHResult::NotReady;
        if (!Adjust(State.Balance, State.QuestReward)) return EGHResult::Funds;
        State.ClaimedQuests.Add(State.QuestId);
        State.Quest = EGHQuest(Plan.next.stage);
        return EGHResult::Success;
    }

    EGHResult Learn(FGHJournal& State, int32 SkillId, const UWorld* World)
    {
        const auto* Skill = GH::Skills::Resolve(World, SkillId);
        if (!Skill) return EGHResult::Invalid;
        const auto Plan = skill::check_learn(State.KnowsSkill(SkillId), true, Skill->LearnPrice, State.Balance);
        if (Plan.status == skill::LearnStatus::AlreadyKnown) return EGHResult::Already;
        if (Plan.status != skill::LearnStatus::Success || !Adjust(State.Balance, -Plan.debit)) return EGHResult::Funds;
        State.LearnedSkills.Add(SkillId);
        return EGHResult::Success;
    }

}
