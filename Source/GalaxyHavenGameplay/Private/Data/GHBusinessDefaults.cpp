#include "Data/GHBusinessDefaults.h"
#include "Data/GHDataTables.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHMaterials.h"
#include "Planet/GHPlanetCatalog.h"
#include "Production/GHFarmRules.h"
#include <charconv>

TConstArrayView<FGHRegionalDemand> GH::Commerce::Demand()
{
    static const auto Rows = []
    {
        const auto& Config = GetDefault<UGHOfferTuning>()->RegionalDemand;
        if (auto Error = Data::ValidateRegionalDemand(Config); !Error.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("DefaultGame.ini RegionalDemand 无效，已停用区域收购。%s"), *Error);
            return TArray<FGHRegionalDemand>{};
        }
        return Config;
    }();
    return Rows;
}

namespace GH::Data
{
    static constexpr const TCHAR* BusinessPath = TEXT("Tuning/Business");

    void RegisterBusiness(FRegistry& Registry)
    {
        Registry.Add<FGHBusinessDefaultRow>(BusinessPath);
    }

    // 物品目录依赖业务参数。待参数加载完成后再核对实际材料，避免初始化时循环读取。
    FString ValidateRegionalDemand(TConstArrayView<FGHRegionalDemand> Rows)
    {
        if (Rows.IsEmpty()) return TEXT("区域收购目录为空");
        const auto* Planets = GetDefault<UGHPlanetCatalog>();
        TSet<TPair<FString, uint8>> Seen;
        for (const auto& Row : Rows)
        {
            const auto* Site = Planets->Find(Row.PlanetId);
            if (!Site || (Site->Role != EGHPlanetRole::Hub && Site->Role != EGHPlanetRole::Resource))
                return TEXT("区域收购须指定有效的主星或资源星 ") + Row.PlanetId;
            const uint8 Material = Inventory::MaterialIndex(Row.Item);
            if (Material >= Inventory::MaterialCount())
                return TEXT("区域收购须指定有效的库存材料 ") + Row.Item;
            const TPair<FString, uint8> Key(Row.PlanetId, Material);
            if (Seen.Contains(Key) || !FMath::IsWithinInclusive(Row.UnitPrice, 3, Commerce::MaxUnitPrice))
                return TEXT("区域收购商品重复或报价无效 ") + Row.PlanetId + TEXT("/") + Row.Item;
            Seen.Add(Key);
        }
        return {};
    }

    static bool ParseBusinessValue(const FString& Text, const Debug::FDef& Def, double& Out)
    {
        if (Text.IsEmpty()) return false;
        const auto Number = StringCast<ANSICHAR>(*Text);
        const auto* End = Number.Get() + Number.Length();
        if (Def.Integer)
        {
            int32 Integer = 0;
            const auto Result = std::from_chars(Number.Get(), End, Integer);
            if (Result.ec != std::errc{} || Result.ptr != End) return false;
            Out = Integer;
        }
        else
        {
            const auto Result = std::from_chars(Number.Get(), End, Out, std::chars_format::fixed);
            if (Result.ec != std::errc{} || Result.ptr != End || !FMath::IsFinite(Out)) return false;
        }
        return Out >= Def.Min && Out <= Def.Max;
    }

    FString BuildBusinessDefaults(TConstArrayView<FGHBusinessDefaultRow> Rows, TArray<double>& InOut)
    {
        const auto* Offers = GetDefault<UGHOfferTuning>();
        if (Offers->FirstRentGoal <= 0 || Offers->HomePrice <= 0 || Offers->RentDays <= 0 || Offers->RentDays > 3650)
            return TEXT("家园租金和售价须为正，租期须为 1 至 3650 天");
        if (!FMath::IsWithinInclusive(Offers->FieldSeconds, 1, Farm::MaxOffline) ||
            !FMath::IsWithinInclusive(Offers->PenSeconds, 1, Farm::MaxOffline) || Offers->FarmHirePrice <= 0)
            return TEXT("农场生产周期必须在离线结算时限内，雇佣费用须为正");
        if (const auto& Error = Debug::BindingError(); !Error.IsEmpty()) return Error;
        const auto Definitions = Debug::Definitions();
        if (InOut.Num() != Definitions.Num()) return TEXT("Tuning/Business 参数数组长度与注册表不符");

        TArray<double> Candidate = InOut;
        TBitArray<> Seen(false, Definitions.Num());
        for (const auto& Row : Rows)
        {
            const auto* Def = Debug::Find(Row.Key);
            if (!Def || !Def->Business())
                return FString::Printf(TEXT("%s Key=%s 未注册为 CSV 业务参数"), BusinessPath, *Row.Key);
            const int32 Index = uint16(Def->Id);
            if (Seen[Index]) return FString::Printf(TEXT("%s Key=%s 重复"), BusinessPath, *Row.Key);
            if (!ParseBusinessValue(Row.Value, *Def, Candidate[Index]))
                return FString::Printf(TEXT("%s Key=%s Value=%s 需要 [%g, %g] 内的%s"),
                    BusinessPath, *Row.Key, *Row.Value, Def->Min, Def->Max, Def->Integer ? TEXT("整数") : TEXT("数值"));
            Seen[Index] = true;
        }
        for (const auto& Def : Definitions)
            if (Def.Business() && !Seen[uint16(Def.Id)])
                return FString::Printf(TEXT("%s 缺少 Key=%s"), BusinessPath, Def.Key);

        InOut = MoveTemp(Candidate);
        return {};
    }

    FString ReadBusinessRows(TArray<FGHBusinessDefaultRow>& Rows)
    {
        if (auto Error = Read(BusinessPath, Rows); !Error.IsEmpty()) return Error;
#if WITH_DEV_AUTOMATION_TESTS
        if (UseItemFixture())
        {
            // 测试只替换报价参数，其他模块保留各自的正式基线。
            const auto& Bindings = GetDefault<UGHOfferTuning>()->Bindings;
            Rows.RemoveAll([&](const auto& Row)
            {
                return Bindings.ContainsByPredicate([&](const auto& Binding){ return Binding.Key == Row.Key; });
            });
            return AppendFixture(TEXT("ItemVariant/Business"), Rows);
        }
#endif
        return {};
    }

    FString ReadBusinessDefaults(TArray<double>& InOut)
    {
        TArray<FGHBusinessDefaultRow> Rows;
        if (auto Error = ReadBusinessRows(Rows); !Error.IsEmpty()) return Error;
        return BuildBusinessDefaults(Rows, InOut);
    }
}
