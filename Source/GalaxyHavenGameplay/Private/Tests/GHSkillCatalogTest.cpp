#include "Abilities/GHSkillCatalog.h"
#include "Data/GHProgressionRows.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Players/GHProgressPlans.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSkillCatalogTest, "GalaxyHaven.Skills.Catalog",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSkillCatalogTest::RunTest(const FString&)
{
    using namespace GH::Skills;
    FGHSkillCatalog Catalog;
    FSkillRows Rows;
    if (const auto Error = Rows.Read(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (const FString Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Dash = Catalog.Find(DefaultDash);
    TestTrue(TEXT("默认疾步保留原规则"), Catalog.Version > 0 && Dash && Dash->Supports(EGHAction::Dash) &&
        Dash->LearnPrice == 10 && Dash->Cost == 25 && Dash->CooldownMs == 2000 &&
        Dash->DurationMs == 250 && Dash->Speed == 1600);
    FGHSkillBook Student;
    FGHWallet Wallet;
    Wallet.Balance = 9;
    TestTrue(TEXT("学费不足不扣款也不授予"), GH::Players::Learn(Student, Wallet, Dash, {}) == EGHResult::Funds &&
        Wallet.Balance == 9 && !Student.Knows(DefaultDash));
    Wallet.Balance = 10;
    TestTrue(TEXT("余额刚好够用，重复学习不再扣款"), GH::Players::Learn(Student, Wallet, Dash, {}) == EGHResult::Success &&
        Student.Knows(DefaultDash) && GH::Players::Learn(Student, Wallet, Dash, {}) == EGHResult::Already && !Wallet.Balance);
    const int32 BaseVersion = Catalog.Version;
    const int32 Expected = Catalog.Entries.Num() + 2; // 保留轻步和被动技能。
    const int32 SkillCount = Rows.Skills.Num(), EffectCount = Rows.Effects.Num();
    if (const auto Error = Rows.Read(true); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("默认表和变体合并"), Rows.Skills.Num() == SkillCount + 3 &&
        Rows.Effects.Num() == EffectCount + 3)) return false;
    // 让下方的异常输入始终修改指定样例，新增正式行不改变测试对象。
    const auto Place = [](auto& Lines, int32 Id, int32 At)
    {
        const int32 Index = Lines.IndexOfByPredicate([Id](const auto& Row) { return Row.Id == Id; });
        if (Index == INDEX_NONE || !Lines.IsValidIndex(At)) return false;
        Lines.Swap(At, Index);
        return true;
    };
    if (!TestTrue(TEXT("定位疾步和测试变体"), Place(Rows.Skills, DefaultDash, 0) &&
        Place(Rows.Skills, 3091, 1) && Place(Rows.Skills, 3092, 2) && Place(Rows.Skills, 3093, 3) &&
        Place(Rows.Effects, 4091, 2) && Place(Rows.Effects, 4092, 3))) return false;
    Rows.Skills[1].Speed = TEXT("1200.5");
    Rows.Skills[2].Enabled = TEXT("Off");
    if (const FString Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const int32 Version = Catalog.Version;
    const auto* Light = Catalog.Find(3091);
    const auto* Passive = Catalog.Find(3093);
    TestTrue(TEXT("被动技能不使用疾步效果参数"), Passive && Passive->Behavior == EGHSkillBehavior::Passive &&
        Passive->Supports(EGHAction::Learn) && !Passive->Supports(EGHAction::Dash) &&
        Passive->LearnPrice == 3 && !Passive->DurationMs && !Passive->Speed &&
        !Passive->Cost && !Passive->CooldownMs);
    TestTrue(TEXT("按编号前向引用效果，停用条目不发布"), Version > 0 && Version != BaseVersion &&
        Catalog.Entries.Num() == Expected && !Catalog.Find(3092) && Light && Light->Cost == 15 &&
        Light->CooldownMs == 3000 && Light->LearnPrice == 7 && Light->DurationMs == 200 && Light->Speed == 1200.5);
    FGHSkillBook Quick;
    for (int32 Id : {3093, 3092, 3005, 3004}) Quick.RecordLearning(Id);
    TestTrue(TEXT("只轮换本人已学且仍可用的位移，跳过下架和被动技能"),
        Quick.SelectDash(Catalog, 0) == Catalog.Find(3004) &&
        Quick.SelectDash(Catalog, 3004, true) == Catalog.Find(3005) &&
        Quick.SelectDash(Catalog, 3005, true) == Catalog.Find(3004) &&
        Quick.SelectDash(Catalog, 3092) == Catalog.Find(3004));
    Quick.RecordLearning(DefaultDash);
    TestTrue(TEXT("可切回默认疾步"), Quick.SelectDash(Catalog, 3005, true) == Catalog.Find(DefaultDash));
    Rows.Skills[1].Comment = TEXT("只改技能说明");
    Rows.Effects[0].Comment = TEXT("只改效果说明");
    TestTrue(TEXT("备注不影响技能目录版本"), BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version);
    Rows.Skills.Swap(0, 2);
    Rows.Effects.Swap(0, 1);
    TestTrue(TEXT("行顺序不影响版本"), BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version);

    const auto Invalid = [this, &Rows, &Catalog, Version, Expected](const TCHAR* Field, auto Mutate)
    {
        auto Bad = Rows;
        Mutate(Bad);
        const FString Reason = BuildCatalog(Bad, Catalog);
        const auto* Prev = Catalog.Find(3091);
        TestTrue(*FString::Printf(TEXT("拒绝错误配置并保留已发布目录 %s"), Field),
            Reason.Contains(TEXT(".csv Id=")) && Reason.Contains(Field) && Catalog.Version == Version &&
            Catalog.Entries.Num() == Expected && Prev && Prev->Cost == 15);
    };
    Invalid(TEXT("重复"), [](auto& Bad){ Bad.Effects[2].Id = Bad.Effects[1].Id; });
    Invalid(TEXT("字段 Id"), [](auto& Bad){ Bad.Effects[2].Id = 0; });
    Invalid(TEXT("字段 Id"), [](auto& Bad){ Bad.Effects[2].Id = MIN_int32; });
    Invalid(TEXT("Kind"), [](auto& Bad){ Bad.Effects[2].Kind = TEXT("Other"); });
    Invalid(TEXT("Value"), [](auto& Bad){ Bad.Effects[2].Value = TEXT("Dash.CooldownMs"); });
    Invalid(TEXT("Value"), [](auto& Bad){ Bad.Effects[2].Value = TEXT("10001"); });
    Invalid(TEXT("Value"), [](auto& Bad){ Bad.Effects[3].Value = TEXT("0"); });
    Invalid(TEXT("重复"), [](auto& Bad){ Bad.Skills[1].Id = Bad.Skills[0].Id; });
    Invalid(TEXT("重复"), [](auto& Bad){ Bad.Skills[1].Id = Bad.Effects[0].Id; });
    Invalid(TEXT("字段 Id"), [](auto& Bad){ Bad.Skills[1].Id = 16777217; });
    Invalid(TEXT("Enabled"), [](auto& Bad){ Bad.Skills[1].Enabled = TEXT("Yes"); });
    Invalid(TEXT("Behavior"), [](auto& Bad){ Bad.Skills[1].Behavior = TEXT("Jump"); });
    Invalid(TEXT("Behavior"), [](auto& Bad){ Bad.Skills[3].bFromFixture = false; });
    Invalid(TEXT("TestPassive"), [](auto& Bad){ Bad.Skills[3].CostId = 4091; });
    Invalid(TEXT("RequiredQuest"), [](auto& Bad){ Bad.Skills[1].RequiredQuest = -1; });
    Invalid(TEXT("LearnPrice"), [](auto& Bad){ Bad.Skills[1].LearnPrice = TEXT("Dash.Cost"); });
    Invalid(TEXT("LearnPrice"), [](auto& Bad){ Bad.Skills[1].LearnPrice = TEXT("1.5"); });
    Invalid(TEXT("CostId"), [](auto& Bad){ Bad.Skills[1].CostId = 4092; });
    Invalid(TEXT("CooldownId"), [](auto& Bad){ Bad.Skills[0].CooldownId = 9999; });
    Invalid(TEXT("DurationMs"), [](auto& Bad){ Bad.Skills[1].DurationMs = TEXT("5001"); });
    Invalid(TEXT("Speed"), [](auto& Bad){ Bad.Skills[1].Speed = TEXT("NaN"); });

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
    auto Disabled = Rows;
    Disabled.Skills.Reset();
    TestTrue(TEXT("缺少固定疾步时保留旧目录"), BuildCatalog(Disabled, Catalog).Contains(TEXT("Id=3001")) &&
        Catalog.Version == Version);
    Disabled.Skills.Add_GetRef(Rows.Skills[2]).Enabled = TEXT("Off");
    TestTrue(TEXT("显式停用疾步后不可查找"), BuildCatalog(Disabled, Catalog).IsEmpty() && Catalog.Version > 0 &&
        Catalog.Entries.IsEmpty() && !Catalog.Find(DefaultDash));
    return true;
}
#endif
