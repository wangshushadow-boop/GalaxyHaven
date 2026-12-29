#include "Combat/GHRangedWeapons.h"
#include "Data/GHItemRows.h"
#include "Debug/GHDebug.h"

namespace GH::Pack
{
    FGHArrowEffect FRangedProfile::ReadEffect(FGHArrowEffect::EKind Kind, TFunctionRef<double(EGHParam)> Read) const
    {
        const auto Value = [&](EGHParam Id){ return int32(Read(Id)); };
        if (Kind == FGHArrowEffect::EKind::Poison)
            return {Kind, Value(PoisonPower), Value(PoisonDurationMs), Value(PoisonIntervalMs), Value(PoisonMaxStacks)};
        if (Kind == FGHArrowEffect::EKind::Fire)
            return {Kind, Value(FirePower), Value(FireDurationMs), Value(FireIntervalMs)};
        return {};
    }

    FString FRangedProfile::ValidateEffects(TFunctionRef<double(EGHParam)> Read) const
    {
        // 未选中的箭种也须有效，避免切换时才发现没有有效跳点。
        if (!ReadEffect(FGHArrowEffect::EKind::Poison, Read).Valid())
            return TEXT("Bow.PoisonDurationMs 须大于 Bow.PoisonIntervalMs，叠层伤害不得溢出");
        if (!ReadEffect(FGHArrowEffect::EKind::Fire, Read).Valid())
            return TEXT("Bow.FireDurationMs 须大于 Bow.FireIntervalMs");
        return {};
    }

    double FWeaponValue::Get(const UWorld* World) const
    {
        return Key == EGHParam::Invalid ? Constant : Debug::Read(World, Key);
    }

    // 同名列共用调参目录的类型和范围，新增物品无需指定一把参照枪。
    static const Debug::FDef* GunLimit(const TCHAR* Label)
    {
        for (const auto& Def : Debug::Definitions())
        {
            if (!Def.Business() || FCString::Strcmp(Def.Domain, TEXT("Firearms"))) continue;
            const auto* Dot = FCString::Strrchr(Def.Key, TEXT('.'));
            if (Dot && !FCString::Strcmp(Dot + 1, Label)) return &Def;
        }
        return nullptr;
    }

    FString BuildRangedProfiles(TConstArrayView<FGHRangedWeaponRow> Rows, FItemCatalog& Candidate)
    {
        using P = EGHParam;
        using R = FGHRangedWeaponRow;
        using F = FRangedProfile;
        struct FField
        {
            const TCHAR* Label;
            FString R::* Source;
            FWeaponValue F::* Target;
            P BowKey;
            const Debug::FDef* Limit = GunLimit(Label);
        };
        static const FField Fields[] = {
            {TEXT("Damage"), &R::Damage, &F::Damage, P::BowPower},
            {TEXT("IntervalMs"), &R::IntervalMs, &F::IntervalMs, P::BowIntervalMs},
            {TEXT("Capacity"), &R::Capacity, &F::Capacity, P::BowQuiver},
            {TEXT("ReloadMs"), &R::ReloadMs, &F::ReloadMs, P::Invalid},
            {TEXT("RangeCm"), &R::RangeCm, &F::RangeCm, P::BowRange},
            {TEXT("RadiusCm"), &R::RadiusCm, &F::RadiusCm, P::BowRadius},
            {TEXT("HeightCm"), &R::HeightCm, &F::HeightCm, P::BowHeight},
            {TEXT("BackToleranceDeg"), &R::BackToleranceDeg, &F::BackToleranceDeg, P::BowBackTolerance}
        };
        struct FBowField
        {
            FString R::* Source;
            P F::* Target;
            P Key;
        };
        static constexpr FBowField BowFields[] = {
            {&R::Bonus, &F::Bonus, P::BowBonus},
            {&R::DrawMs, &F::DrawMs, P::BowDrawMs},
            {&R::HoldMs, &F::HoldMs, P::BowHoldMs},
            {&R::SpeedCmS, &F::SpeedCmS, P::BowSpeed},
            {&R::Bundle, &F::Bundle, P::BowBundle},
            {&R::Wood, &F::Wood, P::BowWood},
            {&R::ArrowEffect, &F::ArrowEffect, P::BowArrowEffect},
            {&R::PoisonPower, &F::PoisonPower, P::BowPoisonPower},
            {&R::PoisonDurationMs, &F::PoisonDurationMs, P::BowPoisonDurationMs},
            {&R::PoisonIntervalMs, &F::PoisonIntervalMs, P::BowPoisonIntervalMs},
            {&R::PoisonMaxStacks, &F::PoisonMaxStacks, P::BowPoisonMaxStacks},
            {&R::FirePower, &F::FirePower, P::BowFirePower},
            {&R::FireDurationMs, &F::FireDurationMs, P::BowFireDurationMs},
            {&R::FireIntervalMs, &F::FireIntervalMs, P::BowFireIntervalMs}
        };

        TArray<uint32> Hashes;
        for (const auto& Row : Rows)
        {
            const auto Entry = EEntry(Row.ItemId);
            const auto* Item = Row.ItemId >= 0 && Row.ItemId <= LastVariantId ? Candidate.Items.Find(Entry) : nullptr;
            if (!Item || (Item->Hand != EGHHeldItem::Bow && Item->Hand != EGHHeldItem::Firearm) ||
                Candidate.Ranged.Contains(Entry))
                return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 重复或未定义远程物品"), Row.ItemId);

            const bool bBow = Item->Hand == EGHHeldItem::Bow;
            auto& Profile = Candidate.Ranged.Add(Entry);
            Profile.bHeavyHit = Item->bHeavyHit;
            uint32 Hash = HashCombine(Row.ItemId, HashCombine(uint8(Item->GunStyle), Item->bHeavyHit));
            const auto Record = [&Hash](const FString& Text, double Base)
            {
                Hash = FCrc::MemCrc32(&Base, sizeof(Base), FCrc::StrCrc32(*Text, Hash));
            };
            for (const auto& Field : Fields)
            {
                const auto& Text = Row.*Field.Source;
                auto& Value = Profile.*Field.Target;
                if (bBow)
                    Value.Key = Field.BowKey;
                else
                {
                    const auto* Binding = Debug::Find(Item->Key + TEXT(".") + Field.Label);
                    if (!Binding && Field.Limit && Field.Limit->ParseConstant(Text, Value.Constant))
                    {
                        Record(Text, Value.Constant);
                        continue;
                    }
                    if (!Field.Limit || !Binding || !Binding->Business() || !Binding->SameDomain(*Field.Limit))
                        return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 的 %s 需要有效数值或枪械键"), Row.ItemId, Field.Label);
                    Value.Key = Binding->Id;
                }
                const TCHAR* Expected = Value.Key == P::Invalid ? TEXT("-") : Debug::Def(Value.Key).Key;
                if (!Text.Equals(Expected, ESearchCase::CaseSensitive))
                    return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 的 %s 需要 %s"), Row.ItemId, Field.Label, Expected);
                Record(Text, Value.Get(nullptr));
            }
            const auto Baseline = [](P Key){ return Debug::Read(nullptr, Key); };
            for (const auto& Field : BowFields)
            {
                const auto& Text = Row.*Field.Source;
                const auto* Key = Debug::Def(Field.Key).Key;
                if (!Text.Equals(bBow ? Key : TEXT("-"), ESearchCase::CaseSensitive))
                    return FString::Printf(TEXT("Items/RangedWeapons ItemId=%d 的 %s 绑定无效"), Row.ItemId, Key);
                if (!bBow) continue;
                Profile.*Field.Target = Field.Key;
                Record(Text, Baseline(Field.Key));
            }
            if (bBow)
            {
                if (Baseline(Profile.Wood) > Baseline(P::WoodLimit))
                    return TEXT("Items/RangedWeapons 制箭消耗 Bow.Wood 超过 Inventory.WoodLimit");
                if (auto Error = Profile.ValidateEffects(Baseline); !Error.IsEmpty()) return Error;
            }
            Hashes.Add(Hash);
        }
        // 目录已按物品编号排序，表行顺序不影响网络弹匣下标。
        for (const auto& Pair : Candidate.Items)
        {
            const auto Hand = Pair.Value.Hand;
            if (Hand != EGHHeldItem::Firearm && Hand != EGHHeldItem::Bow) continue;
            auto* Profile = Candidate.Ranged.Find(Pair.Key);
            if (!Profile) return FString::Printf(TEXT("Items/RangedWeapons 缺少 ItemId=%d"), int32(Pair.Key));
            if (Hand == EGHHeldItem::Firearm) Profile->MagazineIndex = Candidate.MagazineCount++;
        }
        Candidate.Version = Data::ItemTableVersion(Hashes, Candidate.Version);
        return {};
    }

    const FRangedProfile* FindRanged(EEntry Entry)
    {
        return ItemCatalog().Ranged.Find(Entry);
    }

    int32 MagazineCount()
    {
        return ItemCatalog().MagazineCount;
    }
}
