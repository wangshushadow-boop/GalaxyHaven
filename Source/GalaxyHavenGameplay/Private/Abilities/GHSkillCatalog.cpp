#include "Abilities/GHSkillCatalog.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHCatalogLimits.h"
#include "Quest/GHQuestProgress.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Data/GHProgressionRows.h"

namespace GH::Skills::Catalog
{
    using P = EGHParam;
    enum EBinding : uint8 { Price = 1, Cost = 2, Cooldown = 4, Duration = 8, Speed = 16 };

    struct FEffect
    {
        EBinding Kind;
        int32 Value = 0;
        uint8 Bindings = 0;
    };

    static bool ParseConstant(const FString& Text, int32& Out)
    {
        return Data::ParseInteger(Text, 0, MAX_int32, Out);
    }

    static bool ParseConstant(const FString& Text, double& Out)
    {
        if (!Text.IsNumeric()) return false;
        Out = FCString::Atod(*Text);
        return FMath::IsFinite(Out);
    }

    // 常量与绑定键共用 F10 范围。只接受当前字段的键，不允许任意选择调参项。
    template<class T>
    static bool Number(const FString& Text, P Key, EBinding Bit, T& Value, uint8& Bindings)
    {
        const auto& Def = Debug::Def(Key);
        if (Text.Equals(Def.Key, ESearchCase::CaseSensitive))
        {
            Bindings |= Bit;
            return true;
        }
        return ParseConstant(Text, Value) && Value >= Def.Min && Value <= Def.Max;
    }

    static const TCHAR* ParseEffect(const FGHEffectRow& Row, FEffect& Effect)
    {
        if (Row.Kind == TEXT("StaminaCost")) Effect.Kind = Cost;
        else if (Row.Kind == TEXT("Cooldown")) Effect.Kind = Cooldown;
        else return TEXT("Kind");
        const P Key = Effect.Kind == Cost ? P::DashCost : P::DashCooldownMs;
        if (!Number(Row.Value, Key, Effect.Kind, Effect.Value, Effect.Bindings)) return TEXT("Value");
        return nullptr;
    }

    static const TCHAR* ParseSkill(const FGHSkillRow& Row, const TMap<int32, FEffect>& Effects, FGHSkillDefinition& Skill)
    {
        if (Row.Enabled != TEXT("On") && Row.Enabled != TEXT("Off")) return TEXT("Enabled");
        if (Row.Label.TrimStartAndEnd().IsEmpty() || Row.Label.Len() > 32) return TEXT("Label");
        Skill.Label = Row.Label;
        if (Row.RequiredQuest < 0 || (Row.Id == DefaultDash && Row.RequiredQuest)) return TEXT("RequiredQuest");
        Skill.RequiredQuest = Row.RequiredQuest;
        if (!Number(Row.LearnPrice, P::LearnPrice, Price, Skill.LearnPrice, Skill.Bindings)) return TEXT("LearnPrice");
#if WITH_DEV_AUTOMATION_TESTS
        // 仅测试目录提供被动技能，不借用位移参数或消耗效果。
        if (Row.bFromFixture && Row.Behavior == TEXT("TestPassive") && Row.Id != DefaultDash)
        {
            if (Row.CostId || Row.CooldownId || Row.DurationMs != TEXT("0") || Row.Speed != TEXT("0"))
                return TEXT("TestPassive");
            Skill.Behavior = EGHSkillBehavior::Passive;
            return nullptr;
        }
#endif
        if (Row.Behavior != TEXT("Dash")) return TEXT("Behavior");
        Skill.Behavior = EGHSkillBehavior::Dash;
        const auto ResolveEffect = [&](int32 Id, EBinding Kind, int32& Value)
        {
            const auto* Effect = Effects.Find(Id);
            if (!Effect || Effect->Kind != Kind) return false;
            Value = Effect->Value;
            Skill.Bindings |= Effect->Bindings;
            return true;
        };
        if (!ResolveEffect(Row.CostId, Cost, Skill.Cost)) return TEXT("CostId");
        if (!ResolveEffect(Row.CooldownId, Cooldown, Skill.CooldownMs)) return TEXT("CooldownId");
        if (!Number(Row.DurationMs, P::DashDurationMs, Duration, Skill.DurationMs, Skill.Bindings)) return TEXT("DurationMs");
        if (!Number(Row.Speed, P::DashSpeed, Speed, Skill.Speed, Skill.Bindings)) return TEXT("Speed");
        return nullptr;
    }

    static FString Error(const TCHAR* Table, int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("Combat/%s.csv Id=%d 字段 %s 无效"), Table, Id, Field);
    }
}

int32 FGHSkillDefinition::StaminaCost(const FGHQuestLog& Quests) const
{
    return Quests.ReducedByProficiency(EGHQuestKind::Gather, Cost);
}

int32 FGHSkillDefinition::Cooldown(const FGHQuestLog& Quests) const
{
    return Quests.ReducedByProficiency(EGHQuestKind::Defeat, CooldownMs);
}

bool FGHSkillCatalog::CaptureValues(const UWorld* World)
{
    using namespace GH::Skills::Catalog;
    if (Entries.IsEmpty()) return false;
    uint32 Hash = 0;
    for (auto& Entry : Entries)
    {
        if (Entry.Bindings & Price) Entry.LearnPrice = int32(GH::Debug::Read(World, P::LearnPrice));
        if (Entry.Bindings & Cost) Entry.Cost = int32(GH::Debug::Read(World, P::DashCost));
        if (Entry.Bindings & Cooldown) Entry.CooldownMs = int32(GH::Debug::Read(World, P::DashCooldownMs));
        if (Entry.Bindings & Duration) Entry.DurationMs = int32(GH::Debug::Read(World, P::DashDurationMs));
        if (Entry.Bindings & Speed) Entry.Speed = GH::Debug::Read(World, P::DashSpeed);
        // 按编号排序后只对实际发布的字段计算版本，重排行或改用等值效果不影响报价。
        const int32 Values[] = {Entry.Id, int32(Entry.Behavior), Entry.LearnPrice, Entry.Cost, Entry.CooldownMs, Entry.DurationMs, Entry.RequiredQuest};
        Hash = FCrc::MemCrc32(Values, sizeof(Values), Hash);
        Hash = FCrc::MemCrc32(&Entry.Speed, sizeof(Entry.Speed), Hash);
        Hash = FCrc::StrCrc32(*Entry.Label, Hash);
    }
    const int32 Previous = Version;
    Version = FMath::Max(1, int32(Hash & MAX_int32));
    return Version != Previous;
}

const FGHSkillDefinition* FGHSkillCatalog::Find(int32 Id) const
{
    return Id > 0 ? Entries.FindByPredicate([Id](const FGHSkillDefinition& Skill){ return Skill.Id == Id; }) : nullptr;
}

namespace GH::Skills
{
    const FGHSkillDefinition* Resolve(const UWorld* World, int32 Id)
    {
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return State ? State->Catalogs().Skills().Find(Id) : nullptr;
    }

    FString BuildCatalog(const FSkillRows& Rows, FGHSkillCatalog& Out, const UWorld* World)
    {
        if (auto Error = Data::CheckRows(TEXT("Combat/Effects"), Rows.Effects.Num(), Data::EffectRows); !Error.IsEmpty())
            return Error;
        TMap<int32, Catalog::FEffect> Effects;
        TSet<int32> Seen;
        for (const auto& Row : Rows.Effects)
        {
            if (Row.Id <= 0) return Catalog::Error(TEXT("Effects"), Row.Id, TEXT("Id"));
            if (Row.Id == DefaultDash) return Catalog::Error(TEXT("Effects"), Row.Id, TEXT("Id 为疾步保留"));
            if (Seen.Contains(Row.Id)) return Catalog::Error(TEXT("Effects"), Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            if (const TCHAR* Reason = Catalog::ParseEffect(Row, Effects.Add(Row.Id)))
                return Catalog::Error(TEXT("Effects"), Row.Id, Reason);
        }
        FGHSkillCatalog Candidate;
        for (const auto& Row : Rows.Skills)
        {
            if (Row.Id <= 0 || Row.Id > MaxId) return Catalog::Error(TEXT("Skills"), Row.Id, TEXT("Id"));
            if (Seen.Contains(Row.Id)) return Catalog::Error(TEXT("Skills"), Row.Id, TEXT("Id 重复"));
            Seen.Add(Row.Id);
            FGHSkillDefinition Skill;
            Skill.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseSkill(Row, Effects, Skill))
                return Catalog::Error(TEXT("Skills"), Row.Id, Reason);
            if (Row.Enabled == TEXT("On")) Candidate.Entries.Add(MoveTemp(Skill));
        }
        if (!Seen.Contains(DefaultDash)) return TEXT("Combat/Skills.csv 缺少固定技能 Id=3001");
        if (auto Error = Data::CheckRows(TEXT("Combat/Skills 启用总数"), Candidate.Entries.Num()); !Error.IsEmpty()) return Error;
        Candidate.Entries.Sort([](const FGHSkillDefinition& A, const FGHSkillDefinition& B){ return A.Id < B.Id; });
        Candidate.Version = 1; // 全部停用时仍是一份有效的空目录。
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHSkillCatalog& Out, const UWorld* World)
    {
        bool bVariant = false;
#if WITH_DEV_AUTOMATION_TESTS
        bVariant = IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHSkillVariantTest"));
#endif
        FSkillRows Rows;
        if (auto Error = Rows.Read(bVariant); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Out, World);
    }
}
