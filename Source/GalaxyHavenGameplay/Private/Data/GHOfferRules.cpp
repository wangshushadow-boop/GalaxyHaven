#include "Data/GHOfferRules.h"
#include "Inventory/GHMaterials.h"
#include "Debug/GHDebug.h"

namespace GH::Offers
{
    using namespace GH::Inventory;
    using P = EGHParam;

    FString CheckAmount(TConstArrayView<double> Values, int32 Item, int32 Amount, const TCHAR* Table, int32 Id)
    {
        if (Item < 0 || Item >= MaterialCount())
            return FString::Printf(TEXT("%s Id=%d 的材料索引 %d 无效"), Table, Id, Item);
        const P Key = Item == Wood ? P::WoodLimit : P::MaterialLimit;
        const int32 Limit = int32(Values[uint16(Key)]);
        if (Amount <= Limit) return {};
        return FString::Printf(TEXT("%s Id=%d 的%s数量 %d 超过 %s=%d"),
            Table, Id, MaterialName(Item), Amount, Debug::Def(Key).Key, Limit);
    }

    static int32 Value(const FGHOfferNumber& N, TConstArrayView<double> Values)
    {
        return N.Parameter < Values.Num() ? int32(Values[N.Parameter]) : N.Constant;
    }

    FString CheckQuantities(const FGHOfferCatalog& Catalog, TConstArrayView<double> Values)
    {
        // 对同料工单也分别校验全额投入和产出，净额无法判定能否开工和领取。
        using K = EGHOfferKind;
        for (const auto& Entry : Catalog.Entries)
        {
            if (Entry.IsTrade() || Entry.Kind == K::Work)
            {
                const auto* Field = Entry.Kind == K::Work ? TEXT("Recipes.Quantity") : TEXT("Shops.Quantity");
                auto Error = CheckAmount(Values, Entry.Material(), Value(Entry.Quantity, Values), Field, Entry.Id);
                if (!Error.IsEmpty()) return Error;
            }
            const auto* InputField = Entry.Kind == K::Facility ? TEXT("FacilityCosts.Quantity") : TEXT("RecipeInputs.Quantity");
            for (const auto& Input : Entry.Inputs)
            {
                auto Error = CheckAmount(Values, Input.Item, Value(Input.Quantity, Values), InputField, Entry.Id);
                if (!Error.IsEmpty()) return Error;
            }
        }
        return {};
    }

    FString CheckEconomy(TConstArrayView<FMarket> Markets)
    {
        // 每种材料取全航线最低购入成本。只使用整数，按百万分之一星币向下折算。
        // 原料不可重复，单项数量已校验，故一笔工单的投入总值不会溢出。
        constexpr int64 Scale = 1000000;
        std::array<int64, ResourceCount> Cost;
        Cost.fill(MAX_int64 / ResourceCount / NumberRange(EGHOfferField::WorkInput).Max);
        for (const auto& [Offers, Values] : Markets)
            for (const auto& Item : Offers->Shops.Entries)
                if (Item.Kind == EGHOfferKind::Buy)
                {
                    auto& Unit = Cost[Item.Material()];
                    Unit = FMath::Min(Unit, Scale * Value(Item.UnitPrice, Values));
                }

        // 加工和拆料共用 Work，按整批投入计算。稳定后每笔可重复操作都不能凭空增加总价值。
        // 超过材料种数仍降价意味着成本依赖循环，拒绝发布。装备与设施不支持转售。
        const int32 Count = MaterialCount();
        for (int32 Pass = 0; Pass < Count; ++Pass)
        {
            bool bChanged = false;
            for (const auto& [Offers, Values] : Markets)
            for (const auto& Work : Offers->Recipes.Entries)
            {
                if (Work.Kind != EGHOfferKind::Work) continue;
                int64 Total = 0;
                for (const auto& Input : Work.Inputs)
                    Total += Cost[Input.Item] * Value(Input.Quantity, Values);
                const int64 Next = Total / Value(Work.Quantity, Values);
                auto& Unit = Cost[Work.Material()];
                if (Next >= Unit) continue;
                if (Pass + 1 == Count || !Next)
                    return FString::Printf(TEXT("Recipes Id=%d 加工或拆解存在循环降本风险"), Work.Id);
                Unit = Next;
                bChanged = true;
            }
            if (!bChanged) break;
        }
        for (const auto& [Offers, Values] : Markets)
            for (const auto& Item : Offers->Shops.Entries)
                if (Item.Kind == EGHOfferKind::Sell && Scale * Value(Item.UnitPrice, Values) > Cost[Item.Material()])
                    return FString::Printf(TEXT("Shops Id=%d 收购价高于最低购入或加工成本"), Item.Id);
        return {};
    }
}
