#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSkillCatalogTest, "GalaxyHaven.Skills.Catalog",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSkillCatalogTest::RunTest(const FString&)
{
    using namespace GH::Skills;
    FGHSkillCatalog Catalog;
    auto Rows = GetDefault<UGHSkillSettings>()->Entries;
    if (const FString Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Dash = Catalog.Find(DefaultDash);
    TestTrue(TEXT("默认疾步保留原规则"), Catalog.Version > 0 && Catalog.Entries.Num() == 1 && Dash &&
        Dash->LearnPrice == 10 && Dash->Cost == 25 && Dash->CooldownMs == 2000 &&
        Dash->DurationMs == 250 && Dash->Speed == 1600);
    const int32 BaseVersion = Catalog.Version;
    Rows.Add(TEXT("Skill|3091|On|Dash|轻步|7|4091|4092|200|1200.5"));
    Rows.Add(TEXT("Effect|4091|StaminaCost|15"));
    Rows.Add(TEXT("Effect|4092|Cooldown|3000"));
    Rows.Add(TEXT("Skill|3092|Off|Dash|停用|0|4091|4092|1|10000"));
    if (const FString Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const int32 Version = Catalog.Version;
    const auto* Light = Catalog.Find(3091);
    TestTrue(TEXT("按编号前向引用效果，停用条目不发布"), Version > 0 && Version != BaseVersion &&
        Catalog.Entries.Num() == 2 && !Catalog.Find(3092) && Light && Light->Cost == 15 &&
        Light->CooldownMs == 3000 && Light->LearnPrice == 7 && Light->DurationMs == 200 && Light->Speed == 1200.5);
    Rows.Swap(0, Rows.Num() - 1);
    TestTrue(TEXT("行顺序不影响版本"), BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version);

    const auto Invalid = [this, &Rows, &Catalog, Version](const TCHAR* Row, const TCHAR* Field)
    {
        auto Copy = Rows;
        const int32 Index = Copy.Add(Row);
        const FString Reason = BuildCatalog(Copy, Catalog);
        const auto* Prev = Catalog.Find(3091);
        TestTrue(*FString::Printf(TEXT("拒绝错误配置并保留已发布目录 %s"), Row),
            Reason.Contains(FString::Printf(TEXT("GHSkillSettings.Entries[%d] Id="), Index)) &&
            Reason.Contains(Field) && Catalog.Version == Version && Catalog.Entries.Num() == 2 && Prev && Prev->Cost == 15);
    };
    Invalid(TEXT("Effect|4091|StaminaCost|20"), TEXT("重复"));
    Invalid(TEXT("Effect|0|Cooldown|10"), TEXT("字段 Id"));
    Invalid(TEXT("Effect|2147483648|Cooldown|10"), TEXT("字段 Id"));
    Invalid(TEXT("Effect|4093|Other|20"), TEXT("Kind"));
    Invalid(TEXT("Effect|4093|StaminaCost|Dash.CooldownMs"), TEXT("Value"));
    Invalid(TEXT("Effect|4093|StaminaCost|10001"), TEXT("Value"));
    Invalid(TEXT("Effect|4093|Cooldown|0"), TEXT("Value"));
    Invalid(TEXT("Skill|3092|On|Dash|重复|0|4091|4092|1|1"), TEXT("重复"));
    Invalid(TEXT("Skill|16777217|On|Dash|测试|2|4091|4092|1|1"), TEXT("字段 Id"));
    Invalid(TEXT("Skill|3093|Yes|Dash|测试|2|4091|4092|1|1"), TEXT("Enabled"));
    Invalid(TEXT("Skill|3093|On|Jump|测试|2|4091|4092|1|1"), TEXT("Behavior"));
    Invalid(TEXT("Skill|3093|On|Dash|测试|Dash.Cost|4091|4092|1|1"), TEXT("LearnPrice"));
    Invalid(TEXT("Skill|3093|On|Dash|测试|1.5|4091|4092|1|1"), TEXT("LearnPrice"));
    Invalid(TEXT("Skill|3093|On|Dash|测试|2|4092|4091|1|1"), TEXT("CostId"));
    Invalid(TEXT("Skill|3093|Off|Dash|测试|2|4091|9999|1|1"), TEXT("CooldownId"));
    Invalid(TEXT("Skill|3093|On|Dash|测试|2|4091|4092|5001|1"), TEXT("DurationMs"));
    Invalid(TEXT("Skill|3093|On|Dash|测试|2|4091|4092|1|NaN"), TEXT("Speed"));

    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("世界调参表"), Store) && Catalog.Find(DefaultDash) && Catalog.Find(3091))
    {
        const auto Apply = [Store](EGHParam Key, double Value)
        {
            FGHDebugBatch Batch;
            Batch.Base = Store->Revision(Key);
            Batch.Changes.Emplace(Key, Value);
            return Store->Apply(Batch, false).Ok();
        };
        TestTrue(TEXT("F10 调整费用"), Apply(EGHParam::LearnPrice, 13));
        TestTrue(TEXT("费用变化更新目录版本"), Catalog.CaptureValues(World) &&
            Catalog.Version != Version && Catalog.Find(DefaultDash)->LearnPrice == 13);
        const int32 Changed = Catalog.Version;
        TestTrue(TEXT("F10 调整消耗"), Apply(EGHParam::DashCost, 37));
        TestTrue(TEXT("消耗变化更新目录版本，常量不受影响"), Catalog.CaptureValues(World) &&
            Catalog.Version != Changed && Catalog.Find(DefaultDash)->Cost == 37 &&
            Catalog.Find(3091)->Cost == 15 && Catalog.Find(3091)->LearnPrice == 7);
        TestFalse(TEXT("快照相同不重复发布"), Catalog.CaptureValues(World));
        TestTrue(TEXT("F10 调整冷却、时长和速度"), Apply(EGHParam::DashCooldownMs, 3456) &&
            Apply(EGHParam::DashDurationMs, 456) && Apply(EGHParam::DashSpeed, 1234.5) &&
            Catalog.CaptureValues(World) && Catalog.Find(DefaultDash)->CooldownMs == 3456 &&
            Catalog.Find(DefaultDash)->DurationMs == 456 && Catalog.Find(DefaultDash)->Speed == 1234.5 &&
            Catalog.Find(3091)->CooldownMs == 3000 && Catalog.Find(3091)->DurationMs == 200 &&
            Catalog.Find(3091)->Speed == 1200.5);
        TestTrue(TEXT("恢复原值后版本一致"), Catalog.CaptureValues(nullptr) && Catalog.Version == Version);
    }
    World->DestroyWorld(false);
    TArray<FString> Disabled = {TEXT("Effect|1|StaminaCost|0"), TEXT("Effect|2|Cooldown|1")};
    TestTrue(TEXT("缺少固定疾步时保留旧目录"), BuildCatalog(Disabled, Catalog).Contains(TEXT("Id=3001")) &&
        Catalog.Version == Version);
    Disabled.Add(TEXT("Skill|3001|Off|Dash|疾步|0|1|2|1|1"));
    TestTrue(TEXT("显式停用疾步后不可查找"), BuildCatalog(Disabled, Catalog).IsEmpty() && Catalog.Version > 0 &&
        Catalog.Entries.IsEmpty() && !Catalog.Find(DefaultDash));
    return true;
}
#endif
