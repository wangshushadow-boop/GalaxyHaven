#include "Building/GHBlockMaterial.h"
#include "Building/GHMaterialDamage.h"
#include "Building/GHPartShape.h"
#include "Inventory/GHStock.h"
#include "Debug/GHDebug.h"

namespace GH::Building::Block
{
    namespace
    {
        // 材料号与背包下标不同。按配方判定木质和矿物的耐久档，计费仍用真实配方。
        uint8 Armor(uint8 Material)
        {
            if (IsSolidMaterial(Material)) return Material;
            Inventory::FAmounts Needs{};
            if (!GH::Stock::GetIngredients(Material,EGHShape::Cube,Needs)) return 0;
            return Needs[Inventory::Plank] ? Wood : Stone;
        }
    }
    bool IsWood(uint8 Material)
    {
        return Armor(Material) == Wood;
    }

    int32 MaxHP(uint8 Material, const UWorld* World)
    {
        Material = Armor(Material);
        if (!Material) return 0;
        return int32(GH::Debug::Read(World, Material == Wood ? EGHParam::WoodMaxHP : EGHParam::StoneMaxHP));
    }

    int32 DamageReduction(uint8 Material)
    {
        const uint8 Type = Armor(Material);
        return Type == Wood ? 2 : Type ? 6 : 0;
    }

    int32 RemainingHP(uint8 Material, int32 HP, int32 Damage, const UWorld* World)
    {
        if (HP <= 0 || HP > MaxHP(Material, World) || Damage < 0) return -1;
        return ApplyMaterialDamage(HP, Damage, DamageReduction(Material));
    }
}
