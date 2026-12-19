#include "Building/GHBlockMaterial.h"
#include "Debug/GHDebug.h"

namespace GH::Building::Block
{
    namespace
    {
        struct FMaterialRule
        {
            double Mass;
            double Capacity;
            int32 Reduction;
            Inventory::EResource Item;
        };

        // 材料号 0 表示空格，不能直接转为库存下标（库存的 0 表示木材）。
        constexpr FMaterialRule Rules[] = {
            {0., 0., 0, Inventory::ResourceCount},
            {4., 3., 2, Inventory::Wood},
            {16., 10., 6, Inventory::Stone},
            // 未精炼的矿石与石材共用物理参数，仍分别结算对应库存。
            {16., 10., 6, Inventory::IronOre},
            {16., 10., 6, Inventory::CopperOre}
        };
        static_assert(Wood == 1 && Stone == 2 && Iron == 3 && Copper == 4 && UE_ARRAY_COUNT(Rules) == Copper + 1);
    }

    Inventory::EResource Resource(uint8 Material)
    {
        return IsSolidMaterial(Material) ? Rules[Material].Item : Inventory::ResourceCount;
    }

    double MassKg(uint8 Material) { return Material <= Copper ? Rules[Material].Mass : 0.; }
    double CapacityKN(uint8 Material) { return Material <= Copper ? Rules[Material].Capacity : 0.; }
    int32 MaxHP(uint8 Material, const UWorld* World)
    {
        if (!IsSolidMaterial(Material)) return 0;
        return int32(GH::Debug::Read(World, Material == Wood ? EGHParam::WoodMaxHP : EGHParam::StoneMaxHP));
    }

    int32 DamageReduction(uint8 Material)
    {
        return IsSolidMaterial(Material) ? Rules[Material].Reduction : 0;
    }

    int32 RemainingHP(uint8 Material, int32 HP, int32 Damage, const UWorld* World)
    {
        if (HP <= 0 || HP > MaxHP(Material, World) || Damage < 0) return -1;
        const int64 Loss = FMath::Max<int64>(0, int64(Damage) - DamageReduction(Material));
        return Loss >= HP ? 0 : HP - int32(Loss);
    }

    bool PlanCost(ETool Tool, TConstArrayView<FChange> Changes, Inventory::FAmounts& Out)
    {
        if (Tool > ETool::Shell || Changes.Num() > Count ||
            (Tool == ETool::Repair && Changes.Num() != 1)) return false;
        Inventory::FAmounts Cost{};
        // 同一格不能在一笔中结算两次。每格最多扣一份，总量受 Count 限制。
        int32 Last = INDEX_NONE;
        for (const FChange& Change : Changes)
        {
            const auto [I, Before, After] = Change;
            if (I <= Last || I >= Count || Before > Copper || After > Copper) return false;
            Last = I;

            if (Tool == ETool::Erase || IsShot(Tool))
            {
                if (!Before || After) return false;
                continue;
            }
            if (!After) return false;
            if (Tool == ETool::Repair)
            {
                if (Before != After) return false;
            }
            else
            {
                if (Before == After) continue;
                if ((Tool == ETool::Replace) != (Before != 0)) return false;
            }
            --Cost[Rules[After].Item];
        }
        Out = Cost;
        return true;
    }
}
