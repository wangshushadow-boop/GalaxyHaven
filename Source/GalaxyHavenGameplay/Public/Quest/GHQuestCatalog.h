#pragma once

#include "CoreMinimal.h"
#include "Combat/GHMonsterDefinition.h"
#include "Inventory/GHMaterials.h"
#include "GHQuestCatalog.generated.h"

struct FGHMonsterCatalog;
struct FGHLootCatalog;

// 固定值参与目录版本，接单时锁定目标类型和对应的怪物或材料。
UENUM()
enum class EGHQuestKind : uint8 { None = 0, Defeat = 1, FieldHunt = 2, Gather = 3 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHQuestKind Kind = EGHQuestKind::None;
    UPROPERTY() FString Label;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() uint8 Material = GH::Inventory::ResourceCount;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;

    bool NeedsInventory() const { return Kind == EGHQuestKind::Gather; }
};

// 与委托目录一起发布，专服登记命中和结算贡献使用同一组参数。
struct GALAXYHAVENGAMEPLAY_API FGHFieldHuntRules
{
    double CreditSeconds;
    double CreditRangeCm;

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
