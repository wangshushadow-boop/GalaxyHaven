#include "Data/GHOfferRules.h"
#include "Inventory/GHMaterials.h"
#include "Debug/GHDebug.h"
#include "Math/BigInt.h"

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
        // 单价共用分母 Scale。至多 15 轮，每轮最多 16 个新分母，各不超过 2^11。
        // 初值、整批求和及交叉比较合计最多 209 + 15*16*11 + 15 + 11 位。
        static_assert(ResourceCount <= 16 && NumberRange(EGHOfferField::WorkInput).Max <= 2048 &&
            NumberRange(EGHOfferField::WorkOutput).Max <= 2048);
        using FCost = TBigInt<3072, false>;
        FCost Scale(1), Unpriced(int64{0});
        // 不可购材料即使连续放大 16 次，折算成本仍高于任意售价，同时能检测自身增殖。
        Unpriced.SetBit(208, 1);
        const int32 Count = MaterialCount();
        TArray<FCost> Cost, Next;
        Cost.Init(Unpriced, Count);
        for (const auto& [Offers, Values] : Markets)
            for (const auto& Item : Offers->Shops.Entries)
                if (Item.Kind == EGHOfferKind::Buy)
                {
                    auto& Unit = Cost[Item.Material()];
                    const FCost Price(Value(Item.UnitPrice, Values));
                    if (Unit > Price) Unit = Price;
                }

        // 加工和拆料共用 Work，按整批投入计算。稳定后每笔可重复操作都不能凭空增加总价值。
        // 超过材料种数仍降价意味着成本依赖循环，拒绝发布。装备与设施不支持转售。
        for (int32 Pass = 0; Pass < Count; ++Pass)
        {
            Next = Cost;
            std::array<int32, ResourceCount> Batch;
            Batch.fill(1);
            bool bChanged = false;
            for (const auto& [Offers, Values] : Markets)
            for (const auto& Work : Offers->Recipes.Entries)
            {
                if (Work.Kind != EGHOfferKind::Work) continue;
                FCost Total(int64{0});
                for (const auto& Input : Work.Inputs)
                    Total += Cost[Input.Item] * FCost(Value(Input.Quantity, Values));
                const int32 Item = Work.Material(), Quantity = Value(Work.Quantity, Values);
                if (Total * FCost(Batch[Item]) >= Next[Item] * FCost(Quantity)) continue;
                if (Pass + 1 == Count)
                    return FString::Printf(TEXT("Recipes Id=%d 加工或拆解存在循环降本风险"), Work.Id);
                Next[Item] = Total;
                Batch[Item] = Quantity;
                bChanged = true;
            }
            if (!bChanged) break;
            // 只对本轮胜出的批量报价通分。等价拆装无舍入损失，微小正收益也不会被容差吞掉。
            for (int32 I = 0; I < Count; ++I)
            {
                if (Batch[I] == 1) continue;
                const FCost Factor(Batch[I]);
                Scale *= Factor;
                for (int32 J = 0; J < Count; ++J)
                    if (J != I) Next[J] *= Factor;
            }
            Swap(Cost, Next);
        }
        for (const auto& [Offers, Values] : Markets)
            for (const auto& Item : Offers->Shops.Entries)
                if (Item.Kind == EGHOfferKind::Sell && Scale * FCost(Value(Item.UnitPrice, Values)) > Cost[Item.Material()])
                    return FString::Printf(TEXT("Shops Id=%d 收购价高于最低购入或加工成本"), Item.Id);
        return {};
    }
}
