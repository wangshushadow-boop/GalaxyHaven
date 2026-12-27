#include "AI/GHWildBrain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHBeastAI.h"
#include "Misc/AutomationTest.h"
#include "StateTree.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildTacticTreeTest, "GalaxyHaven.Server.WildTacticTree",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWildTacticTreeTest::RunTest(const FString&)
{
    const FString TrainingPath = FString(GH::Combat::TrainingTree) + TEXT(".ST_TrainingBeast");
    const auto* Training = LoadObject<UStateTree>(nullptr, *TrainingPath);
    if (!TestTrue(TEXT("训练兽树可运行"), Training && Training->IsReadyToRun())) return false;
    TestFalse(TEXT("训练兽树不能作为野兽策略"), UGHWildBrain::Supports(Training));
    TestFalse(TEXT("拒绝缺失的战术树"), UGHWildBrain::Supports(nullptr));

    auto* First = NewObject<UGHWildBrain>();
    auto* Second = NewObject<UGHWildBrain>();
    if (!TestTrue(TEXT("两个实例均可加载战术树"), First->Initialize() && Second->Initialize())) return false;

    using C = EGHWildChoice;
    FGHWildChoiceInput A{EGHMonsterBrain::CautiousHunter, .8f, true, true};
    FGHWildChoiceInput B{EGHMonsterBrain::CautiousHunter, .2f, true, true};
    const auto Chose = [](UGHWildBrain& Brain, const FGHWildChoiceInput& Input, C Expected)
    {
        const auto Result = Brain.Choose(Input);
        return Result && *Result == Expected;
    };
    TestTrue(TEXT("八成生命选择追击"), Chose(*First, A, C::Pursue));
    TestTrue(TEXT("两成生命选择撤退"), Chose(*Second, B, C::Withdraw));
    TestTrue(TEXT("另一实例的选择不改变原实例输出"), Chose(*First, A, C::Pursue));
    A.Health01 = .5f;
    TestTrue(TEXT("效用相等时追击优先"), Chose(*First, A, C::Pursue));

    B.bCanWithdraw = false;
    TestTrue(TEXT("低生命无退路时追击"), Chose(*Second, B, C::Pursue));
    B.bCanPursue = false;
    TestFalse(TEXT("无合法选项不复用上次结果"), Second->Choose(B).IsSet());
    B.bCanWithdraw = true;
    B.Health01 = 1.f;
    TestTrue(TEXT("唯一可用的撤退分支即使零分也能进入"), Chose(*Second, B, C::Withdraw));
    B.Health01 = 1.01f;
    TestFalse(TEXT("拒绝超出范围的生命比例"), Second->Choose(B).IsSet());
    A.Brain = EGHMonsterBrain::Hunter;
    TestFalse(TEXT("固定追击策略不使用谨慎狼效用树"), First->Choose(A).IsSet());
    return true;
}
#endif
