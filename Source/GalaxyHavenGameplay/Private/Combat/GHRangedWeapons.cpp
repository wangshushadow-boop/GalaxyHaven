#include "Combat/GHRangedWeapons.h"
#include "Data/GHItemRows.h"
#include "Debug/GHDebug.h"

namespace GH::Pack
{
    FString BuildRangedProfiles(TConstArrayView<FGHRangedWeaponRow> Rows, FItemCatalog& Candidate)
    {
        using P = EGHParam;
        // 每一列只允许绑定同一枪型、同一含义的键，防止 F10 修改其他武器。
        constexpr EEntry Entries[] = {EEntry::Bow, EEntry::Rifle, EEntry::Pistol, EEntry::LongPistol};
        struct FField
        {
            const TCHAR* Label;
            FString FGHRangedWeaponRow::* Source;
            P FRangedProfile::* Target;
            P Keys[UE_ARRAY_COUNT(Entries)];
        };
        static constexpr FField Fields[] = {
            {TEXT("Damage"), &FGHRangedWeaponRow::Damage, &FRangedProfile::Damage,
                {P::BowPower, P::RifleDamage, P::PistolDamage, P::LongPistolDamage}},
            {TEXT("IntervalMs"), &FGHRangedWeaponRow::IntervalMs, &FRangedProfile::IntervalMs,
                {P::BowIntervalMs, P::RifleIntervalMs, P::PistolIntervalMs, P::LongPistolIntervalMs}},
            {TEXT("Capacity"), &FGHRangedWeaponRow::Capacity, &FRangedProfile::Capacity,
                {P::BowQuiver, P::RifleCapacity, P::PistolCapacity, P::LongPistolCapacity}},
            {TEXT("ReloadMs"), &FGHRangedWeaponRow::ReloadMs, &FRangedProfile::ReloadMs,
                {P::Count, P::RifleReloadMs, P::PistolReloadMs, P::LongPistolReloadMs}},
            {TEXT("RangeCm"), &FGHRangedWeaponRow::RangeCm, &FRangedProfile::RangeCm,
                {P::BowRange, P::RifleRangeCm, P::PistolRangeCm, P::LongPistolRangeCm}},
            {TEXT("RadiusCm"), &FGHRangedWeaponRow::RadiusCm, &FRangedProfile::RadiusCm,
                {P::BowRadius, P::RifleRadiusCm, P::PistolRadiusCm, P::LongPistolRadiusCm}},
            {TEXT("HeightCm"), &FGHRangedWeaponRow::HeightCm, &FRangedProfile::HeightCm,
                {P::BowHeight, P::RifleHeightCm, P::PistolHeightCm, P::LongPistolHeightCm}},
            {TEXT("BackToleranceDeg"), &FGHRangedWeaponRow::BackToleranceDeg, &FRangedProfile::BackToleranceDeg,
                {P::BowBackTolerance, P::RifleBackToleranceDeg, P::PistolBackToleranceDeg, P::LongPistolBackToleranceDeg}},
            {TEXT("Bonus"), &FGHRangedWeaponRow::Bonus, &FRangedProfile::Bonus, {P::BowBonus, P::Count, P::Count, P::Count}},
            {TEXT("DrawMs"), &FGHRangedWeaponRow::DrawMs, &FRangedProfile::DrawMs, {P::BowDrawMs, P::Count, P::Count, P::Count}},
            {TEXT("HoldMs"), &FGHRangedWeaponRow::HoldMs, &FRangedProfile::HoldMs, {P::BowHoldMs, P::Count, P::Count, P::Count}},
            {TEXT("SpeedCmS"), &FGHRangedWeaponRow::SpeedCmS, &FRangedProfile::SpeedCmS, {P::BowSpeed, P::Count, P::Count, P::Count}},
            {TEXT("Bundle"), &FGHRangedWeaponRow::Bundle, &FRangedProfile::Bundle, {P::BowBundle, P::Count, P::Count, P::Count}},
            {TEXT("Wood"), &FGHRangedWeaponRow::Wood, &FRangedProfile::Wood, {P::BowWood, P::Count, P::Count, P::Count}}
        };

        TArray<uint32> Hashes;
        for (const auto& Row : Rows)
        {
            int32 Index = 0;
            while (Index < UE_ARRAY_COUNT(Entries) && int32(Entries[Index]) != Row.ItemId) ++Index;
            if (Index == UE_ARRAY_COUNT(Entries) || !Candidate.Items.Contains(Entries[Index]) ||
                Candidate.Ranged.Contains(Entries[Index]))
                return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 重复或未定义远程物品"), Row.ItemId);

            FRangedProfile Profile{};
            uint32 Hash = Row.ItemId;
            for (const auto& Field : Fields)
            {
                const auto& Text = Row.*Field.Source;
                const auto Key = Field.Keys[Index];
                const TCHAR* Expected = Key == P::Count ? TEXT("-") : Debug::Def(Key).Key;
                if (!Text.Equals(Expected, ESearchCase::CaseSensitive))
                    return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 的 %s 需要 %s"),
                        Row.ItemId, Field.Label, Expected);
                Profile.*Field.Target = Key;
                if (Key == P::Count) continue;
                const double Base = Debug::Read(nullptr, Key);
                Hash = FCrc::MemCrc32(&Base, sizeof(Base), FCrc::StrCrc32(*Text, Hash));
            }
            Hashes.Add(Hash);
            if (Profile.Wood != P::Count && Debug::Read(nullptr,Profile.Wood) > Debug::Read(nullptr,P::WoodLimit))
                return TEXT("Items/RangedWeapons 制箭消耗 Bow.Wood 超过 Inventory.WoodLimit");
            Candidate.Ranged.Add(Entries[Index], Profile);
        }
        for (const auto Entry : Entries)
            if (!Candidate.Ranged.Contains(Entry))
                return FString::Printf(TEXT("Items/RangedWeapons 缺少 ItemId=%d"), int32(Entry));
        Candidate.Version = Data::ItemTableVersion(Hashes, Candidate.Version);
        return {};
    }

    const FRangedProfile* FindRanged(EEntry Entry)
    {
        return ItemCatalog().Ranged.Find(Entry);
    }
}
