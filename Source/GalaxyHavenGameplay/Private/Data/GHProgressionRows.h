#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "Debug/GHParamId.h"
#include "Quest/GHQuestCatalog.h"
#include "GHProgressionRows.generated.h"

struct FGHSkillCatalog;

// 可调数值同时允许常量与本字段的 F10 键。关联编号在导入时即为整数。
USTRUCT()
struct FGHEffectRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Id = 0;
    UPROPERTY(EditAnywhere) FString Kind;
    UPROPERTY(EditAnywhere) FString Value;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHSkillRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Id = 0;
    UPROPERTY(EditAnywhere) FString Enabled;
    UPROPERTY(EditAnywhere) FString Behavior;
    UPROPERTY(EditAnywhere) FString Label;
    UPROPERTY(EditAnywhere) FString LearnPrice;
    UPROPERTY(EditAnywhere) int32 CostId = 0;
    UPROPERTY(EditAnywhere) int32 CooldownId = 0;
    UPROPERTY(EditAnywhere) FString DurationMs;
    UPROPERTY(EditAnywhere) FString Speed;
    UPROPERTY(EditAnywhere) int32 RequiredQuest = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
#if WITH_DEV_AUTOMATION_TESTS
    // 该标记只由附加测试表的读取过程设置，正式 CSV 没有对应列。
    bool bFromFixture = false;
#endif
};

USTRUCT()
struct FGHQuestRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Id = 0;
    UPROPERTY(EditAnywhere) FString Enabled;
    UPROPERTY(EditAnywhere) FString Behavior;
    UPROPERTY(EditAnywhere) FString Label;
    UPROPERTY(EditAnywhere) int32 MonsterId = 0;
    UPROPERTY(EditAnywhere) FString Material = TEXT("-");
    UPROPERTY(EditAnywhere) FString Target;
    UPROPERTY(EditAnywhere) FString Reward;
    UPROPERTY(EditAnywhere) FString Origin = TEXT("-");
    UPROPERTY(EditAnywhere) FString Destination = TEXT("-");
    UPROPERTY(EditAnywhere) int32 Prerequisite = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHMonsterRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Id = 0;
    UPROPERTY(EditAnywhere) FString Site;
    UPROPERTY(EditAnywhere) FString Brain;
    UPROPERTY(EditAnywhere) FString Label;
    UPROPERTY(EditAnywhere) FString Health;
    UPROPERTY(EditAnywhere) FString Power;
    UPROPERTY(EditAnywhere) FString RespawnMs;
    UPROPERTY(EditAnywhere) int32 TableId = 0;
    UPROPERTY(EditAnywhere) int32 OpenWeight = 0;
    UPROPERTY(EditAnywhere) int32 GroveWeight = 0;
    UPROPERTY(EditAnywhere) int32 BankWeight = 0;
    UPROPERTY(EditAnywhere) int32 HighlandWeight = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHLootTableRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Id = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHLootEntryRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 TableId = 0;
    UPROPERTY(EditAnywhere) int32 SortOrder = 0;
    UPROPERTY(EditAnywhere) FString Material;
    UPROPERTY(EditAnywhere) int32 Amount = 0;
    UPROPERTY(EditAnywhere) FString Weight;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Skills
{
    struct FSkillRows
    {
        TArray<FGHEffectRow> Effects;
        TArray<FGHSkillRow> Skills;
        FString Read(bool bVariant = false);
    };
    FString BuildCatalog(const FSkillRows& Rows, FGHSkillCatalog& Out, const UWorld* World = nullptr);
}

namespace GH::Data
{
    enum class EWorldFixture : uint8 { None, QuestVariant, FieldHunt, GatherQuest, ItemVariant };
    FString SelectWorldFixture(EWorldFixture& Out);
    bool ParseBoundInteger(const FString& Text, EGHParam Key, uint8 Bit, int32& Value, uint8& Bindings);
}

namespace GH::Rewards
{
    struct FLootRows
    {
        TArray<FGHLootTableRow> Tables;
        TArray<FGHLootEntryRow> Entries;
        FString Read(Data::EWorldFixture Fixture);
    };
    FString BuildCatalog(const FLootRows& Rows, FGHLootCatalog& Out, const UWorld* World = nullptr);
}

namespace GH::Monsters
{
    FString ReadRows(TArray<FGHMonsterRow>& Rows, Data::EWorldFixture Fixture);
    FString BuildCatalog(TConstArrayView<FGHMonsterRow> Rows, FGHMonsterCatalog& Out,
        const FGHLootCatalog& Loot, const UWorld* World = nullptr, const FString& PlanetId = {});
}

namespace GH::Quests
{
    struct FQuestRows
    {
        TArray<FGHQuestRow> Quests;
        TOptional<FGHFieldHuntRules> FieldRules;
        FString Read(Data::EWorldFixture Fixture);
    };
    FString BuildCatalog(const FQuestRows& Rows, FGHQuestCatalog& Out, const FGHMonsterCatalog& Monsters,
        const FGHLootCatalog& Loot, const UWorld* World = nullptr);
}
