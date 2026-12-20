#include "Inventory/GHItemProfiles.h"
#include "Combat/GHWeaponProfiles.h"
#include "Misc/Crc.h"

namespace GH::Pack
{
    namespace
    {
        bool IsVisualToken(const FString& Text)
        {
            if (Text.IsEmpty() || Text.Len() > 96) return false;
            for (TCHAR Ch : Text)
                if (!FChar::IsAlnum(Ch) && Ch != TEXT('_')) return false;
            return true;
        }

        struct FVisualTable
        {
            TMap<FName, FWeaponVisual> Rows;
            uint32 Hash = 0;

            FVisualTable()
            {
                const auto& Definitions = GetDefault<UGHWeaponVisualSettings>()->Visuals;
                for (const FString& Row : Definitions)
                {
                    TArray<FString> Fields;
                    Row.ParseIntoArray(Fields, TEXT("|"), false);
                    float Scale = 0.f;
                    if (Fields.Num() != 5 || !IsVisualToken(Fields[0]) || FName(*Fields[0]).IsNone() ||
                        Rows.Contains(FName(*Fields[0])) || (Fields[1] != TEXT("Sword") && Fields[1] != TEXT("Bow")) ||
                        !IsVisualToken(Fields[2]) || !IsVisualToken(Fields[3]) || !Fields[4].IsNumeric() ||
                        !LexTryParseString(Scale, *Fields[4]) || !FMath::IsFinite(Scale) || Scale < .25f || Scale > 2.f)
                    {
                        UE_LOG(LogTemp, Error, TEXT("GHWeaponVisualSettings.Visuals[%d] 外观编号重复、资源名或比例无效 %s"),
                            Rows.Num(), *Row);
                        Rows.Reset();
                        return;
                    }
                    const FName Key(*Fields[0]);
                    const auto Hand = Fields[1] == TEXT("Sword") ? EGHHeldItem::Sword : EGHHeldItem::Bow;
                    Rows.Add(Key, FWeaponVisual{Key, Hand, Fields[2], Fields[3], Scale});
                }
                Hash = FCrc::StrCrc32(*FString::Join(Definitions, TEXT("\n")));
            }
        };

        const FVisualTable& WeaponVisuals()
        {
            static const FVisualTable Table;
            return Table;
        }
    }

    const FWeaponVisual* FindWeaponVisual(FName Key)
    {
        return WeaponVisuals().Rows.Find(Key);
    }

    bool ValidItemProfiles(EGHHeldItem Hand, FName Attack, FName Visual)
    {
        if (Hand != EGHHeldItem::Sword && Hand != EGHHeldItem::Bow)
            return Attack.IsNone() && Visual.IsNone();
        const auto* Model = FindWeaponVisual(Visual);
        if (!Model || Model->Hand != Hand) return false;
        return Hand == EGHHeldItem::Sword ? GH::Melee::HasWeaponProfile(Attack) : Attack.IsNone();
    }

    uint32 ItemProfilesHash()
    {
        return HashCombine(WeaponVisuals().Hash, uint32(GH::Melee::WeaponProfilesVersion()));
    }
}
