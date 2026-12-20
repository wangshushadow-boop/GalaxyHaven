#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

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
        if (Text.IsEmpty()) return false;
        int64 Value = 0;
        for (TCHAR Digit : Text)
        {
            if (Digit < '0' || Digit > '9') return false;
            Value = Value * 10 + Digit - '0';
            if (Value > MAX_int32) return false;
        }
        Out = int32(Value);
        return true;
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

    static const TCHAR* ParseEffect(const TArray<FString>& Fields, FEffect& Effect)
    {
        if (Fields.Num() != 4) return TEXT("Fields");
        if (Fields[2] == TEXT("StaminaCost")) Effect.Kind = Cost;
        else if (Fields[2] == TEXT("Cooldown")) Effect.Kind = Cooldown;
        else return TEXT("Kind");
        const P Key = Effect.Kind == Cost ? P::DashCost : P::DashCooldownMs;
        if (!Number(Fields[3], Key, Effect.Kind, Effect.Value, Effect.Bindings)) return TEXT("Value");
        return nullptr;
    }

    static const TCHAR* ParseSkill(const TArray<FString>& Fields, const TMap<int32, FEffect>& Effects, FGHSkillDefinition& Skill)
    {
        if (Fields.Num() != 10) return TEXT("Fields");
        if (Fields[2] != TEXT("On") && Fields[2] != TEXT("Off")) return TEXT("Enabled");
        if (Fields[3] != TEXT("Dash")) return TEXT("Behavior");
        if (Fields[4].IsEmpty() || Fields[4].Len() > 32) return TEXT("Label");
        Skill.Label = Fields[4];
        if (!Number(Fields[5], P::LearnPrice, Price, Skill.LearnPrice, Skill.Bindings)) return TEXT("LearnPrice");
        const auto ResolveEffect = [&](const FString& Text, EBinding Kind, int32& Value)
        {
            int32 Id;
            const auto* Effect = ParseConstant(Text, Id) ? Effects.Find(Id) : nullptr;
            if (!Effect || Effect->Kind != Kind) return false;
            Value = Effect->Value;
            Skill.Bindings |= Effect->Bindings;
            return true;
        };
        if (!ResolveEffect(Fields[6], Cost, Skill.Cost)) return TEXT("CostId");
        if (!ResolveEffect(Fields[7], Cooldown, Skill.CooldownMs)) return TEXT("CooldownId");
        if (!Number(Fields[8], P::DashDurationMs, Duration, Skill.DurationMs, Skill.Bindings)) return TEXT("DurationMs");
        if (!Number(Fields[9], P::DashSpeed, Speed, Skill.Speed, Skill.Bindings)) return TEXT("Speed");
        return nullptr;
    }

    static FString Error(int32 Index, const TArray<FString>& Fields, const TCHAR* Field)
    {
        return FString::Printf(TEXT("GHSkillSettings.Entries[%d] Id=%s 字段 %s 无效"),
            Index, Fields.IsValidIndex(1) ? *Fields[1] : TEXT("?"), Field);
    }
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
        const int32 Values[] = {Entry.Id, Entry.LearnPrice, Entry.Cost, Entry.CooldownMs, Entry.DurationMs};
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
        return State ? State->GetSkillCatalog().Find(Id) : nullptr;
    }

    FString BuildCatalog(TConstArrayView<FString> Rows, FGHSkillCatalog& Out, const UWorld* World)
    {
        if (Rows.IsEmpty() || Rows.Num() > 192) return TEXT("GHSkillSettings.Entries 需有 1 至 192 条");
        struct FPendingSkill { int32 Index, Id; TArray<FString> Fields; };
        TArray<FPendingSkill> Skills;
        TMap<int32, Catalog::FEffect> Effects;
        TSet<int32> Seen;
        for (int32 I = 0; I < Rows.Num(); ++I)
        {
            TArray<FString> Fields;
            Rows[I].ParseIntoArray(Fields, TEXT("|"), false);
            for (auto& Field : Fields) Field.TrimStartAndEndInline();
            int32 Id;
            if (Fields.Num() < 2 || !Catalog::ParseConstant(Fields[1], Id) || Id <= 0)
                return Catalog::Error(I, Fields, TEXT("Id"));
            if (Seen.Contains(Id)) return Catalog::Error(I, Fields, TEXT("Id 重复"));
            Seen.Add(Id);
            if (Fields[0] == TEXT("Effect"))
            {
                if (Id == DefaultDash) return Catalog::Error(I, Fields, TEXT("Id 为疾步保留"));
                if (const TCHAR* Reason = Catalog::ParseEffect(Fields, Effects.Add(Id)))
                    return Catalog::Error(I, Fields, Reason);
            }
            else if (Fields[0] == TEXT("Skill"))
            {
                // 冷却效果以 GAS 的浮点等级携带技能编号，限定为能连续精确表示的整数。
                if (Id > (1 << 24)) return Catalog::Error(I, Fields, TEXT("Id"));
                if (Skills.Num() >= 64) return Catalog::Error(I, Fields, TEXT("技能超过 64 条"));
                Skills.Add(FPendingSkill{I, Id, MoveTemp(Fields)});
            }
            else return Catalog::Error(I, Fields, TEXT("Type"));
        }
        FGHSkillCatalog Candidate;
        for (const auto& Row : Skills)
        {
            FGHSkillDefinition Skill;
            Skill.Id = Row.Id;
            if (const TCHAR* Reason = Catalog::ParseSkill(Row.Fields, Effects, Skill))
                return Catalog::Error(Row.Index, Row.Fields, Reason);
            if (Row.Fields[2] == TEXT("On")) Candidate.Entries.Add(MoveTemp(Skill));
        }
        if (!Seen.Contains(DefaultDash)) return TEXT("GHSkillSettings.Entries 缺少固定技能 Id=3001");
        Candidate.Entries.Sort([](const FGHSkillDefinition& A, const FGHSkillDefinition& B){ return A.Id < B.Id; });
        Candidate.Version = 1; // 全部停用时仍是一份有效的空目录。
        Candidate.CaptureValues(World);
        Out = MoveTemp(Candidate);
        return {};
    }

    FString LoadCatalog(FGHSkillCatalog& Out, const UWorld* World)
    {
        const auto& Rows = GetDefault<UGHSkillSettings>()->Entries;
#if WITH_DEV_AUTOMATION_TESTS
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GHSkillVariantTest")))
        {
            TArray<FString> Extra;
            if (!FFileHelper::LoadFileToStringArray(Extra, *(FPaths::ProjectDir() / TEXT("Tests/SkillVariant.txt"))))
                return TEXT("GHSkillSettings 测试配置 Tests/SkillVariant.txt 读取失败");
            TArray<FString> Combined = Rows;
            Combined.Append(Extra);
            return BuildCatalog(Combined, Out, World);
        }
#endif
        return BuildCatalog(Rows, Out, World);
    }
}
