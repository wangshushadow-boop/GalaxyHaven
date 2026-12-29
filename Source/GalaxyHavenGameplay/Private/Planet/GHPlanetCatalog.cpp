#include "Planet/GHPlanetCatalog.h"
#include <gametools/voxel/demand.hpp>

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
    if (!D || D->Templates.IsEmpty()) return nullptr;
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
    for (const auto& Name : ResourceForests)
        if (!TemplateIds.Contains(Name)) return TEXT("未知资源林模板 ") + Name;
    if (!Find(DefaultId)) return TEXT("默认星球无效 ") + DefaultId;
    Keys.Reset();
    for (const auto& D : Planets)
    {
        if (D.Id.IsEmpty() || Keys.Contains(D.Id) || D.HomeSlot < 0 || !Find(D.Id) ||
            D.MinDiameterM <= 0 || D.MinDiameterM > D.MaxDiameterM ||
            (D.HomeSlot && !D.Id.Equals(TEXT("H") + LexToString(D.HomeSlot), ESearchCase::CaseSensitive)))
            return TEXT("登陆定义无效或重复 ") + D.Id;
        Keys.Add(D.Id);
        TSet<FString> Used;
        for (const auto& Name : D.Templates)
        {
            if (!TemplateIds.Contains(Name) || Used.Contains(Name)) return D.Id + TEXT(" 模板缺失或重复 ") + Name;
            Used.Add(Name);
        }
    }
    return {};
}
