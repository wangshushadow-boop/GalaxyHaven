#pragma once

#include "CoreMinimal.h"
#include "GHSkillBook.generated.h"

enum class EGHResult : uint8;
struct FGHSkillDefinition;
struct FGHSkillCatalog;
struct FGHQuestLog;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHSkillBook
{
    GENERATED_BODY()
    UPROPERTY() TArray<int32> Learned;

    const FGHSkillDefinition* SelectDash(const FGHSkillCatalog& Catalog, int32 Selected, bool bNext = false) const;
    EGHResult CheckLearn(const FGHSkillDefinition* Skill, const FGHQuestLog& Quests) const;
    void RecordLearning(int32 Id) { Learned.Add(Id); }
    bool Knows(int32 Id) const { return Learned.Contains(Id); }
};
