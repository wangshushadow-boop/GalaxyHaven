#pragma once

#include "CoreMinimal.h"
#include "Combat/GHMonsterDefinition.h"
#include "Inventory/GHMaterials.h"
#include "GHQuestCatalog.generated.h"

struct FGHMonsterCatalog;
struct FGHLootCatalog;

// 固定值参与目录版本，接单时锁定目标类型和对应的怪物或材料。
UENUM()
enum class EGHQuestKind : uint8 { None = 0, Defeat = 1, FieldHunt = 2, Gather = 3, Freight = 4, Craft = 5 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestTerms
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHQuestKind Kind = EGHQuestKind::None;
    UPROPERTY() FString Label;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() uint8 Material = GH::Inventory::ResourceCount;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY() FString Origin;
    UPROPERTY() FString Destination;
};

// 可调参数与前置条件只在接单前使用。入账始终读取角色已接受的条款。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestDefinition : public FGHQuestTerms
{
    GENERATED_BODY()
    UPROPERTY() int32 Prerequisite = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};

// 与委托目录一起发布，专服登记命中和结算贡献使用同一组参数。
struct GALAXYHAVENGAMEPLAY_API FGHFieldHuntRules
{
    double CreditSeconds = 15.;
    double CreditRangeCm = 3000.;

    bool HasCredit(int32 HitLife, int32 CurrentLife, double LastHitTime, double At, double DistanceSqCm) const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHQuestDefinition> Entries;
    TOptional<FGHFieldHuntRules> FieldRules;
    const FGHQuestDefinition* Find(int32 Id) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Quests
{
    inline constexpr int32 DefaultQuest = 5001;
    inline constexpr int32 FirstVoyage = 5010;

    GALAXYHAVENGAMEPLAY_API bool FreightStop(const FString& PlanetId);

    // 目录校验和击败结算共用地点映射，切换战术不影响委托资格。
    constexpr EGHQuestKind KindForSite(EGHMonsterSite Site)
    {
        switch (Site)
        {
        case EGHMonsterSite::Camp: return EGHQuestKind::Defeat;
        case EGHMonsterSite::Field: return EGHQuestKind::FieldHunt;
        default: return EGHQuestKind::None;
        }
    }

    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHQuestCatalog& Out, const FGHMonsterCatalog& Monsters,
        const FGHLootCatalog& Loot, const UWorld* World);
}
