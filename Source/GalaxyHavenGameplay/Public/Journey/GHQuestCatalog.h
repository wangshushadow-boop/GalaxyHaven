#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"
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

// 枚举值参与目录版本。出生地点决定可用实体、数值绑定和掉落归属，策略仅供专服决策。
UENUM()
enum class EGHMonsterSite : uint8 { None = 0, Camp = 1, Field = 2 };

UENUM()
enum class EGHMonsterBrain : uint8 { None = 0, Counter = 1, Hunter = 2, CautiousHunter = 3 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHMonsterDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Label;
    UPROPERTY() EGHMonsterSite Site = EGHMonsterSite::None;
    UPROPERTY(NotReplicated) EGHMonsterBrain Brain = EGHMonsterBrain::None;
    UPROPERTY() int32 Health = 0;
    UPROPERTY() int32 Power = 0;
    UPROPERTY() int32 RespawnMs = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY(NotReplicated) int32 OpenWeight = 0;
    UPROPERTY(NotReplicated) int32 GroveWeight = 0;
    UPROPERTY(NotReplicated) int32 BankWeight = 0;
    UPROPERTY(NotReplicated) int32 HighlandWeight = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;
};

struct FGHLootEntry
{
    int32 Material = INDEX_NONE;
    int32 Amount = 0;
    EGHParam WeightKey = EGHParam::Count;
};

struct GALAXYHAVENGAMEPLAY_API FGHLootTable
{
    int32 Id = 0;
    int32 Version = 0;
    TArray<FGHLootEntry> Entries;
    TArray<uint32> Weights;
    uint32 TotalWeight() const;
    const FGHLootEntry* Draw(uint32 Ticket) const;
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
