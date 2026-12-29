#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GalaxyMap.h"
#include <gametools/voxel/demand.hpp>

int32 FGHPlanetDefinition::DiameterFor(uint32 GalaxySeed) const
{
    if (DefaultDiameterM) return DefaultDiameterM;
    return GH::Galaxy::SampleDiameter(GalaxySeed, TCHAR_TO_UTF8(*Id), MinDiameterM, MaxDiameterM).value_or(0);
}

const FGHPlanetDefinition* UGHPlanetCatalog::StartSite(const FString& Requested, bool bPreset) const
{
    if (!bPreset) return Find(Requested.IsEmpty() ? DefaultId : Requested);
    // 预设只应用于明确登记的家园，不能把种子单独套到公共星位。
    if (!Requested.IsEmpty() || PresetHomeId.IsEmpty()) return nullptr;
    const auto* Home = Find(PresetHomeId);
    return Home && Home->HomeSlot > 0 ? Home : nullptr;
}

bool FGHStreamingRadii::Valid() const
{
    return CoreM > 0 && CacheM <= MaxCacheM &&
        gametools::voxel::ChunkBands::make(CoreM, ActiveM, PreloadM, CacheM).has_value();
}

const FGHStreamingRadii* UGHPlanetCatalog::Policy(const FString& Key) const
{
    return Policies.FindByPredicate([&](const auto& P) { return P.Key.Equals(Key, ESearchCase::CaseSensitive); });
}

const FGHPlanetDefinition* UGHPlanetCatalog::Find(const FString& Id) const
{
    const auto* D = Planets.FindByPredicate([&](const auto& P) { return P.Id.Equals(Id, ESearchCase::CaseSensitive); });
    if (!D || D->Templates.IsEmpty() || D->MinDiameterM <= 0 || D->MaxDiameterM < D->MinDiameterM ||
        (D->DefaultDiameterM && !FMath::IsWithinInclusive(D->DefaultDiameterM, D->MinDiameterM, D->MaxDiameterM)))
        return nullptr;
    if (D->HomeSlot < 0 || (D->HomeSlot
        ? !D->Id.Equals(TEXT("H") + LexToString(D->HomeSlot), ESearchCase::CaseSensitive)
        : !GH::Galaxy::IsPublicSite(TCHAR_TO_UTF8(*D->Id)))) return nullptr;
    const auto* Radii = Policy(D->Streaming);
    return Radii && Radii->Valid() ? D : nullptr;
}

FString UGHPlanetCatalog::Validate(const TSet<FString>& TemplateIds) const
{
    TSet<FString> Keys;
    for (const auto& P : Policies)
    {
        if (P.Key.IsEmpty() || Keys.Contains(P.Key) || !P.Valid()) return TEXT("加载策略无效或重复 ") + P.Key;
        Keys.Add(P.Key);
    }
    // FString 的集合查找忽略大小写。配置引用须和生成时的模板选择一样精确匹配。
    const auto HasTemplate = [&](const FString& Name)
    {
        const auto* Id = TemplateIds.Find(Name);
        return Id && Id->Equals(Name, ESearchCase::CaseSensitive);
    };
    Keys.Reset();
    for (const auto& Name : ResourceForests)
    {
        if (!HasTemplate(Name) || Keys.Contains(Name)) return TEXT("资源林模板缺失或重复 ") + Name;
        Keys.Add(Name);
    }
    if (!Find(DefaultId)) return TEXT("默认星球无效 ") + DefaultId;
    if (!PresetHomeId.IsEmpty() && !StartSite({}, true)) return TEXT("预设目标须为已登记的家园 ") + PresetHomeId;
    Keys.Reset();
    for (const auto& D : Planets)
    {
        if (Keys.Contains(D.Id) || !Find(D.Id))
            return TEXT("登陆定义无效或重复 ") + D.Id;
        Keys.Add(D.Id);
        TSet<FString> Used;
        for (const auto& Name : D.Templates)
        {
            if (!HasTemplate(Name) || Used.Contains(Name)) return D.Id + TEXT(" 模板缺失或重复 ") + Name;
            Used.Add(Name);
        }
    }
    return {};
}
