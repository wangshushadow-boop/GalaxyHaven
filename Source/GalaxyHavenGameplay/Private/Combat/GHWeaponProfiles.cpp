#include "Combat/GHWeaponProfiles.h"
#include "Algo/AllOf.h"
#include "Debug/GHDebug.h"
#include "Misc/Crc.h"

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
    static bool FitsWindows(double Offset, TConstArrayView<double> Values)
    {
        const auto V = [&](P Key) { return Values.IsEmpty() ? Debug::Def(Key).Default : Values[uint16(Key)]; };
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

    FString BuildWeaponProfiles(TConstArrayView<FString> Rows, FWeaponProfiles& Out)
    {
        if (Rows.IsEmpty() || Rows.Num() > 128) return TEXT("GHWeaponSettings.Profiles 需有 1 至 128 条");
        FWeaponProfiles Candidate;
        for (int32 Index = 0; Index < Rows.Num(); ++Index)
        {
            TArray<FString> Fields;
            Rows[Index].ParseIntoArray(Fields, TEXT("|"), false);
            if (Fields.Num() != 4 || Fields[0].IsEmpty() || Fields[0].Len() > 64 ||
                !Algo::AllOf(Fields[0], [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); }))
                return FString::Printf(TEXT("GHWeaponSettings.Profiles[%d] 名称或列数无效"), Index);
            const FName Name(*Fields[0]);
            if (Name.IsNone() || Candidate.Rows.Contains(Name))
                return FString::Printf(TEXT("GHWeaponSettings.Profiles[%d] 名称 %s 无效或重复"), Index, *Fields[0]);
            auto& Profile = Candidate.Rows.Add(Name);
            if (!ParseField(Fields[1], P::SwordReachCm, Profile.ReachCm) ||
                !ParseField(Fields[2], P::SwordHalfAngleDeg, Profile.HalfAngleDeg) ||
                !ParseField(Fields[3], P::SwordOffsetMs, Profile.OffsetMs) ||
                !FitsWindows(Profile.OffsetMs.Get(Debug::Def(P::SwordOffsetMs).Default), {}))
                return FString::Printf(TEXT("GHWeaponSettings.Profiles[%d] %s 的距离、半角或窗口无效"), Index, *Fields[0]);
        }
        Candidate.Version = int32(FCrc::StrCrc32(*FString::Join(Rows, TEXT("\n"))) & MAX_int32);
        if (!Candidate.Version) Candidate.Version = 1;
        Out = MoveTemp(Candidate);
        return {};
    }

    static const FWeaponProfiles& Weapons()
    {
        static const FWeaponProfiles Table = []
        {
            FWeaponProfiles Result;
            const auto Error = BuildWeaponProfiles(GetDefault<UGHWeaponSettings>()->Profiles, Result);
            if (!Error.IsEmpty()) UE_LOG(LogTemp, Error, TEXT("攻击配置加载失败 %s"), *Error);
            return Result;
        }();
        return Table;
    }

    const FWeaponProfile* FindWeaponProfile(FName Name)
    {
        return Weapons().Rows.Find(Name);
    }

    bool HasWeaponProfile(FName Name)
    {
        return FindWeaponProfile(Name) != nullptr;
    }

    int32 WeaponProfilesVersion()
    {
        return Weapons().Version;
    }

    bool ContactWindowsValid(TConstArrayView<double> Values)
    {
        if (!FitsWindows(0., Values) || !FitsWindows(Values[uint16(P::SwordOffsetMs)], Values)) return false;
        for (const auto& Pair : Weapons().Rows)
            if (Pair.Value.OffsetMs.IsSet() && !FitsWindows(*Pair.Value.OffsetMs, Values)) return false;
        return true;
    }
}
