#pragma once

#include "CoreMinimal.h"
#include "GHPlanetCatalog.generated.h"

UENUM()
enum class EGHPlanetRole : uint8 { Hub, Resource, TestHome, Home };

namespace GH::Planet
{
    inline constexpr double SafeRadiusCm = 900.;
    GALAXYHAVENGAMEPLAY_API EGHPlanetRole Role(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API bool CrossesProtected(const UWorld& World, FVector FromCm, FVector ToCm, double MarginCm = 0.);
    inline bool Protected(const UWorld& World, FVector PointCm, double MarginCm = 0.)
    {
        return CrossesProtected(World, PointCm, PointCm, MarginCm);
    }
    inline bool IsHome(EGHPlanetRole Site) { return Site == EGHPlanetRole::Home || Site == EGHPlanetRole::TestHome; }
    inline bool CanTrain(EGHPlanetRole Site) { return Site == EGHPlanetRole::Resource || Site == EGHPlanetRole::TestHome; }
    inline bool CanBuild(const UWorld& World) { return IsHome(Role(World)); }
}

// 单位为米。上限约束单个观察者的一次网格查询预算。
USTRUCT()
struct FGHStreamingRadii
{
    GENERATED_BODY()
    static constexpr int32 MaxCacheM = 192;

    UPROPERTY() FString Key;
    UPROPERTY() int32 CoreM = 0;
    UPROPERTY() int32 ActiveM = 0;
    UPROPERTY() int32 PreloadM = 0;
    UPROPERTY() int32 CacheM = 0;

    bool Valid() const;
    bool operator==(const FGHStreamingRadii&) const = default;
};

USTRUCT()
struct FGHPlanetDefinition
{
    GENERATED_BODY()

    UPROPERTY() FString Id;
    UPROPERTY() EGHPlanetRole Role = EGHPlanetRole::Resource;
    UPROPERTY() int32 HomeSlot = 0; // 零为现有公共节点，正数为追加的家园编号。
    UPROPERTY() TArray<FString> Templates;
    UPROPERTY() int32 MinDiameterM = 0;
    UPROPERTY() int32 MaxDiameterM = 0;
    UPROPERTY() int32 DefaultDiameterM = 0; // 未指定时按银河种子在区间内采样。
    UPROPERTY() FString Streaming;
    UPROPERTY() TArray<int32> WildMonsterIds; // 留空表示所有野外物种。

    int32 DiameterFor(uint32 GalaxySeed) const;

    bool Allows(const FString& TemplateId, int32 DiameterM) const
    {
        return FMath::IsWithinInclusive(DiameterM, MinDiameterM, MaxDiameterM) &&
            Templates.ContainsByPredicate([&](const FString& Name)
                { return Name.Equals(TemplateId, ESearchCase::CaseSensitive); });
    }
};

// 只登记可登陆节点。星位和地表种子归星图，生成参数归地貌表。
UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHPlanetCatalog : public UObject
{
    GENERATED_BODY()
public:
    virtual void PostInitProperties() override;
    UPROPERTY(Config) FString DefaultId;
    UPROPERTY(Config) TArray<FGHPlanetDefinition> Planets;
    UPROPERTY(Config) TArray<FGHStreamingRadii> Policies;
    UPROPERTY(Config) TArray<FString> ResourceForests;

    // 测试入口在正式烘焙目录之外，开发联调留下的 H1 地图不随正式包分发。
    static FString WorldPackage(const FString& Id)
    {
        return (Id == TEXT("H1") ? TEXT("/Game/GalaxyHaven/PlanetHosts/GH_") :
            TEXT("/Game/GalaxyHaven/PlanetHosts/Live/GH_")) + Id;
    }
    const FGHPlanetDefinition* Find(const FString& Id) const;
    bool CanFly(const FString& From, const FString& To, bool bTestHome = false) const;
    bool IsFreightStop(const FString& Id) const;
    const FGHPlanetDefinition* StartSite(const FString& Requested, bool bPreset) const;
    const FGHStreamingRadii* Policy(const FString& Key) const;
    FString Validate(const TSet<FString>& TemplateIds) const;
};
