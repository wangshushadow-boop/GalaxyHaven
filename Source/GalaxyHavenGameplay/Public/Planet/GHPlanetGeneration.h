#pragma once

#include "CoreMinimal.h"
#include "GHPlanetGeneration.generated.h"

// 专服选定后随星图发布。客户端只重建这个候选，落地前回报完整描述。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHPlanetGeneration
{
    GENERATED_BODY()

    UPROPERTY() FString PlanetId;
    UPROPERTY() int32 DiameterM = 0;
    UPROPERTY() uint32 TerrainSeed = 0;
    UPROPERTY() FString TemplateId;
    UPROPERTY() uint32 ConfigCRC = 0;
    UPROPERTY() int32 GeneratorVersion = 0;
    UPROPERTY() int32 Candidate = INDEX_NONE;

    bool operator==(const FGHPlanetGeneration& Other) const
    {
        return PlanetId.Equals(Other.PlanetId, ESearchCase::CaseSensitive) &&
            TemplateId.Equals(Other.TemplateId, ESearchCase::CaseSensitive) &&
            DiameterM == Other.DiameterM && TerrainSeed == Other.TerrainSeed &&
            ConfigCRC == Other.ConfigCRC && GeneratorVersion == Other.GeneratorVersion &&
            Candidate == Other.Candidate;
    }
};

namespace GH::Planet
{
    // 在游戏线程读取本地模板并校验新世界输入。种子 0 有效。
    GALAXYHAVENGAMEPLAY_API TOptional<FGHPlanetGeneration> DescribePlanet(
        const FString& PlanetId, int32 DiameterM, uint32 TerrainSeed, int32 Candidate, const FString& TemplateId);
}
