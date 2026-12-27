#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"
#include "TimerManager.h"

void UGHWildlife::FailCost(const TCHAR* Reason)
{
    UE_LOG(LogTemp, Error, TEXT("WildCost ERROR mode=%s count=%d step=%d reason=%s"),
        *CostRun.Mode, CostRun.Count, CostRun.Step, Reason);
    StopCost();
}

// 正常结束、失败和场景销毁走同一清理入口。
void UGHWildlife::StopCost()
{
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    CostRun.Reset(*GetWorld());
}

void UGHWildlife::OnCostPostFlush()
{
    if (!Scene.IsValid() || !Scene->IsReady()) return FailCost(TEXT("采样场景已失效"));
    if (LivingPlayers().Num() != 2) return FailCost(TEXT("测量期间玩家数量或生命发生变化"));
    auto& World = *GetWorld();
    if (!CostRun.Net.IsMeasuring())
    {
        // 首次刷新只建立基线，排除场景初始化和预热流量。从这里重新计时，不继承预热帧的补步。
        TArray<TWeakObjectPtr<AGHWildBeast>> Subjects;
        Subjects.Reserve(Herd.Num());
        for (const auto& Walker : Herd) Subjects.Add(Walker.Beast);
        if (!CostRun.Net.Begin(World, MoveTemp(Subjects))) return FailCost(TEXT("无法建立网络采样基线"));
        World.GetTimerManager().SetTimer(Timer, this, &ThisClass::AdvanceCost, float(StepSeconds), true);
        return;
    }

    if (!CostRun.Net.RecordFlush(World)) return FailCost(TEXT("网络采样期间连接变化"));
    if (CostRun.Samples.Num() != CostRun.Steps) return;
    if (!CostRun.Net.Report(CostRun.Steps)) return FailCost(TEXT("网络采样不完整"));
    CostRun.WriteReport();
    StopCost();
}

void UGHWildlife::AdvanceCost()
{
    if (!Scene.IsValid() || !Scene->IsReady()) return FailCost(TEXT("采样场景已失效"));
    auto& World = *GetWorld();
    auto Players = LivingPlayers();
    if ((CostRun.Step || CostRun.Net.IsMeasuring()) && Players.Num() != 2)
        return FailCost(TEXT("测量期间玩家数量或生命发生变化"));
    if (!PrepareCostScene(Players)) return;
    if (CostRun.Step < CostRun.Warmup)
    {
        Advance();
        ++CostRun.Step;
        if (!CostRun.Count || CostRun.Step < CostRun.Warmup) return;
    }
    if (!CostRun.FlushHandle.IsValid())
    {
        World.GetTimerManager().ClearTimer(Timer);
        CostRun.FlushHandle = World.OnPostTickFlush().AddUObject(this, &ThisClass::OnCostPostFlush);
        return;
    }

    GH::AI::FWildCostStep Sample;
    {
        TGuardValue<GH::AI::FWildCostStep*> Measuring(Cost, &Sample);
        GH::AI::FWildCostTimer Clock(Cost, &GH::AI::FWildCostStep::Advance);
        Advance();
    }
    if (!CostRun.Count || Herd.Num() != CostRun.Count) return FailCost(TEXT("种群数量与采样条件不符"));
    for (const auto& Walker : Herd)
    {
        const auto* Beast = Walker.Beast.Get();
        if (!Beast || Beast->Health() <= 0) return FailCost(TEXT("采样种群丢失或死亡"));
        const auto State = Beast->Phase();
        if (State == EGHWildPhase::Chase || State == EGHWildPhase::Windup || State == EGHWildPhase::Recover)
            ++Sample.Chasing;
        // 只计算仍在等额度的个体，退避期间没有在途搜索。
        if (Walker.Navigation.Waiting()) ++Sample.Pending;
    }
    if (!CostRun.Net.SampleRelevance(World)) return FailCost(TEXT("采样连接、种群或玩家视点已失效"));
    CostRun.Samples.Add(Sample);
    ++CostRun.Step;
    // 慢帧可以补步多次，末步立即停表，等本帧 TickFlush 真正完成后再读累计字节数。
    if (CostRun.Samples.Num() == CostRun.Steps) World.GetTimerManager().ClearTimer(Timer);
}
#endif
