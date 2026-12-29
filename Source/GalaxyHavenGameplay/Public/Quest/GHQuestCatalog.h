#pragma once

#include "CoreMinimal.h"
#include "Combat/GHMonsterDefinition.h"
#include "Rewards/GHLootTable.h"
#include "GHQuestCatalog.generated.h"

// 固定值参与目录版本，接单后按锁定的类型和怪物编号共同匹配。
UENUM()
enum class EGHQuestKind : uint8 { None = 0, Defeat = 1, FieldHunt = 2 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHQuestKind Kind = EGHQuestKind::None;
    UPROPERTY() FString Label;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() int32 Target = 0;
    UPROPERTY() int32 Reward = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};

// 与委托目录一起发布，专服登记命中和结算贡献使用同一组参数。
struct FGHFieldHuntRules
{
    double CreditSeconds;
    double CreditRangeCm;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHQuestCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHQuestDefinition> Entries;
    UPROPERTY() TArray<FGHMonsterDefinition> Monsters;
    // 仅专服解析和持有抽样数据，客户端只接收已确定的个人奖励。
    TArray<FGHLootTable> Tables;
    // 专服按定义编号排序生成种群，客户端从每只野兽的复制编号查公开定义。
    TArray<int32> WildMonsterIds;
    TOptional<FGHFieldHuntRules> FieldRules;
    const FGHQuestDefinition* Find(int32 Id) const;
    const FGHMonsterDefinition* FindMonster(int32 Id) const;
    const FGHLootTable* FindTable(int32 Id) const;
    bool AllowsWeights(TConstArrayView<double> Values) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Quests
{
    inline constexpr int32 DefaultQuest = 5001;
    inline constexpr int32 DefaultMonster = 6001;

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

    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHQuestCatalog& Out, const UWorld* World);
}
