#include "Inventory/GHItemProfiles.h"
#include "Data/GHItemRows.h"
#include <bit>

namespace GH::Pack
{
    static bool IsVisualToken(const FString& Text)
    {
        if (Text.IsEmpty() || Text.Len() > 96) return false;
        for (TCHAR Ch : Text)
            if (!FChar::IsAlnum(Ch) && Ch != TEXT('_')) return false;
        return true;
    }

    FString BuildWeaponVisuals(TConstArrayView<FGHWeaponVisualRow> Rows, FItemCatalog& Candidate)
    {
        TArray<uint32> Hashes;
        for (const auto& Row : Rows)
        {
            if (!IsVisualToken(Row.Key) || FName(*Row.Key).IsNone() || Candidate.Visuals.Contains(FName(*Row.Key)) ||
                (Row.Hand != TEXT("Sword") && Row.Hand != TEXT("Bow")) || !IsVisualToken(Row.Mesh) ||
                !IsVisualToken(Row.Texture) || !FMath::IsFinite(Row.Scale) || Row.Scale < .25f || Row.Scale > 2.f)
                return FString::Printf(TEXT("Items/WeaponVisuals Key=%s 外观键重复、手持行为、资源名或比例无效"), *Row.Key);
            const FName Key(*Row.Key);
            const auto Hand = Row.Hand == TEXT("Sword") ? EGHHeldItem::Sword : EGHHeldItem::Bow;
            Candidate.Visuals.Add(Key, FWeaponVisual{Key, Hand, Row.Mesh, Row.Texture, Row.Scale});
            Hashes.Add(Data::ItemFieldsHash({*Row.Key, *Row.Hand, *Row.Mesh, *Row.Texture}, std::bit_cast<uint32>(Row.Scale)));
        }
        Candidate.Version = Data::ItemTableVersion(Hashes, Candidate.Weapons.Version);
        return {};
    }

    const FWeaponVisual* FindWeaponVisual(FName Key)
    {
        return ItemCatalog().Visuals.Find(Key);
    }
}
