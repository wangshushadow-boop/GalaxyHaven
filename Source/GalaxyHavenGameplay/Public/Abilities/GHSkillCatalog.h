#pragma once

#include "Shared/GHAction.h"
#include "GHSkillCatalog.generated.h"

UENUM()
enum class EGHSkillBehavior : uint8 { None, Dash, Passive };

// 专服按效果编号解析后，只发布可用技能及其本次生效的数值。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHSkillDefinition
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() EGHSkillBehavior Behavior = EGHSkillBehavior::None;
    UPROPERTY() FString Label;
    UPROPERTY() int32 LearnPrice = 0;
    UPROPERTY() int32 Cost = 0;
    UPROPERTY() int32 CooldownMs = 0;
    UPROPERTY() int32 DurationMs = 0;
    UPROPERTY() double Speed = 0;
    UPROPERTY() int32 RequiredQuest = 0;
    UPROPERTY(NotReplicated) uint8 Bindings = 0;

    bool Supports(EGHAction Action) const
    {
        return Action == EGHAction::Learn || (Action == EGHAction::Dash && Behavior == EGHSkillBehavior::Dash);
    }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHSkillCatalog
{
    GENERATED_BODY()
    UPROPERTY() int32 Version = 0;
    UPROPERTY() TArray<FGHSkillDefinition> Entries;
    const FGHSkillDefinition* Find(int32 Id) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Skills
{
    inline constexpr int32 DefaultDash = 3001;
    GALAXYHAVENGAMEPLAY_API const FGHSkillDefinition* Resolve(const UWorld* World, int32 Id);
    // 返回非空诊断时保留此前的目录和版本。
    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHSkillCatalog& Out, const UWorld* World);
}
