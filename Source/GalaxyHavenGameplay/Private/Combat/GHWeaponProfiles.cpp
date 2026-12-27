#include "Combat/GHWeaponProfiles.h"
#include "Algo/AllOf.h"
#include "Data/GHItemRows.h"
#include "Debug/GHDebug.h"
#include <gametools/combat/damage.hpp>

namespace GH::Melee
{
    using P = EGHParam;

    static bool ParseField(const FString& Text, P Key, TOptional<double>& Constant)
    {
        const auto& Def = Debug::Def(Key);
        if (Text.Equals(Def.Key, ESearchCase::CaseSensitive)) return true;
        double Value = 0.;
        if (!Text.IsNumeric() || !LexTryParseString(Value, *Text) ||
            !FMath::IsFinite(Value) || Value < Def.Min || Value > Def.Max ||
            (Def.Integer && Value != int32(Value))) return false;
        Constant = Value;
        return true;
    }

    // 配置加载校验基线，F10 成组调整时复核全部偏移对应的实际接触窗口。
    static bool FitsWindows(double Offset, TFunctionRef<double(P)> V)
    {
        const auto Fits = [&](P Begin, P End, P Stop)
        {
            return V(Begin) + Offset > 0. && V(Begin) < V(End) && V(End) + Offset <= V(Stop);
        };
        return Fits(P::TapContactBeginMs,P::TapContactEndMs,P::ComboOpenMs) &&
            Fits(P::ThirdContactBeginMs,P::ThirdContactEndMs,P::ComboOpenMs) &&
            Fits(P::LightContactBeginMs,P::LightContactEndMs,P::HeavyDurationMs) &&
            Fits(P::HeavyContactBeginMs,P::HeavyContactEndMs,P::HeavyDurationMs) &&
            Fits(P::FullContactBeginMs,P::FullContactEndMs,P::HeavyDurationMs);
    }

    FString BuildWeaponProfiles(TConstArrayView<FGHWeaponRow> Rows, FWeaponProfiles& Out)
    {
        if (Rows.IsEmpty() || Rows.Num() > 128) return TEXT("Items/Weapons 需有 1 至 128 条");
        const auto Baseline = [](P Key){ return Debug::Read(nullptr, Key); };
        FWeaponProfiles Candidate;
        TArray<uint32> Hashes;
        for (const auto& Row : Rows)
        {
            if (Row.Key.IsEmpty() || Row.Key.Len() > 64 ||
                !Algo::AllOf(Row.Key, [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); }))
                return FString::Printf(TEXT("Items/Weapons Key=%s 需为有效攻击键"), *Row.Key);
            const FName Name(*Row.Key);
            if (Name.IsNone() || Candidate.Rows.Contains(Name))
                return FString::Printf(TEXT("Items/Weapons Key=%s 无效或重复"), *Row.Key);
            auto& Profile = Candidate.Rows.Add(Name);
            if (!ParseField(Row.ReachCm, P::SwordReachCm, Profile.ReachCm) ||
                !ParseField(Row.HalfAngleDeg, P::SwordHalfAngleDeg, Profile.HalfAngleDeg) ||
                !ParseField(Row.OffsetMs, P::SwordOffsetMs, Profile.OffsetMs))
                return FString::Printf(TEXT("Items/Weapons Key=%s 的距离、半角或窗口无效"), *Row.Key);
            const double Offset = Profile.OffsetMs.Get(Baseline(P::SwordOffsetMs));
            if (!FitsWindows(Offset, Baseline))
                return FString::Printf(TEXT("Items/Weapons Key=%s 的接触窗口无效"), *Row.Key);
            if (Row.DrainBp < 0 || Row.DrainBp > gametools::combat::full_bp)
                return FString::Printf(TEXT("Items/Weapons Key=%s 的 DrainBp 须在 0 至 10000 之间"), *Row.Key);
            Profile.DrainBp = Row.DrainBp;
            // 同一键的判定参数或吸血比例变化也需更新武器版本。
            const double Base[] = {Profile.ReachCm.Get(Baseline(P::SwordReachCm)),
                Profile.HalfAngleDeg.Get(Baseline(P::SwordHalfAngleDeg)), Offset};
            Hashes.Add(Data::ItemFieldsHash({*Row.Key, *Row.ReachCm, *Row.HalfAngleDeg, *Row.OffsetMs},
                HashCombine(FCrc::MemCrc32(Base, sizeof(Base)), Profile.DrainBp)));
        }
        Candidate.Version = Data::ItemTableVersion(Hashes);
        Out = MoveTemp(Candidate);
        return {};
    }

    static const FWeaponProfiles& Weapons()
    {
        return Pack::ItemCatalog().Weapons;
    }

    const FWeaponProfile* FindWeaponProfile(FName Name)
    {
        return Weapons().Rows.Find(Name);
    }

    bool HasWeaponProfile(FName Name)
    {
        return FindWeaponProfile(Name) != nullptr;
    }

    bool ContactWindowsValid(TFunctionRef<double(P)> V)
    {
        if (!FitsWindows(0., V) || !FitsWindows(V(P::SwordOffsetMs), V)) return false;
        for (const auto& Pair : Weapons().Rows)
            if (Pair.Value.OffsetMs.IsSet() && !FitsWindows(*Pair.Value.OffsetMs, V)) return false;
        return true;
    }
}
