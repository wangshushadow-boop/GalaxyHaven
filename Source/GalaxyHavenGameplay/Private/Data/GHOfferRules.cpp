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

    FString CheckQuantities(const FGHOfferCatalog& Catalog, TConstArrayView<double> Values)
    {
        // 对同料工单也分别校验全额投入和产出，净额无法判定能否开工和领取。
        const auto Quantity = [Values](const FGHOfferNumber& N)
        {
            return N.Parameter < uint16(P::Count) ? int32(Values[N.Parameter]) : N.Constant;
        };
        using K = EGHOfferKind;
        for (const auto& Entry : Catalog.Entries)
        {
            if (Entry.IsTrade() || Entry.Kind == K::Work)
            {
                const auto* Field = Entry.Kind == K::Work ? TEXT("Recipes.Quantity") : TEXT("Shops.Quantity");
                auto Error = CheckAmount(Values, Entry.Material(), Quantity(Entry.Quantity), Field, Entry.Id);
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
}
