#include "Combat/GHBeastAI.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"

bool UGHBeastSchema::IsStructAllowed(const UScriptStruct* Type) const
{
    return Type == FGHBeastTask::StaticStruct() || Type == FGHBeastCondition::StaticStruct();
}

bool FGHBeastCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
    const auto* Beast = CastChecked<AGHTrainingBeast>(NotNullGet(Context.GetOwner()));
    switch (Context.GetInstanceData(*this).Signal)
    {
    case EGHBeastSignal::Downed: return Beast->Health() == 0;
    case EGHBeastSignal::Sighted: return Beast->Focus.IsValid();
    case EGHBeastSignal::LostSight: return !Beast->Focus.IsValid();
    case EGHBeastSignal::Provoked: return !Beast->Targets.IsEmpty();
    case EGHBeastSignal::Disengaged: return Beast->Targets.IsEmpty();
    case EGHBeastSignal::Escaped: return Beast->Warned.IsEmpty();
    }
    return false;
}

EStateTreeRunStatus FGHBeastTask::EnterState(FStateTreeExecutionContext& Context,
    const FStateTreeTransitionResult&) const
{
    auto* Beast = CastChecked<AGHTrainingBeast>(NotNullGet(Context.GetOwner()));
    auto& Data = Context.GetInstanceData(*this);
    Data.Elapsed = 0.f;
    Data.ActiveDuration = Duration;
    // 编译后的任务由全体训练兽共享。只在进入阶段时读取覆盖值并保存在实例中。
    if (Phase == EGHBeastPhase::Down)
    {
        const auto* Monster = Beast->Definition();
        if (!Monster) return EStateTreeRunStatus::Failed;
        Data.ActiveDuration = float(Monster->RespawnMs / 1000.);
    }
    else if (GH::Debug::Tuned(Beast->GetWorld()))
    {
        EGHParam Key = EGHParam::Count;
        switch (Phase)
        {
        case EGHBeastPhase::Windup: Key = EGHParam::TrainWindup; break;
        case EGHBeastPhase::Strike: Key = EGHParam::TrainStrike; break;
        case EGHBeastPhase::Recover: Key = EGHParam::TrainRecover; break;
        default: break;
        }
        auto* Store = Beast->GetWorld()->GetSubsystem<UGHDebugTuning>();
        if (Store && Key != EGHParam::Count && Store->Customized(Key))
            Data.ActiveDuration = float(Store->Get(Key) / 1000.);
    }
    Beast->CurrentPhase = Phase;
    // 反击绑定预警开始时的参与者。预警后加入战斗的玩家有下一轮完整的闪避时间。
    if (Phase == EGHBeastPhase::Windup) Beast->StartWarning();
    if (Phase == EGHBeastPhase::Strike) Beast->Retaliate();
    if (Phase == EGHBeastPhase::Down)
    {
        Beast->Focus.Reset();
        Beast->Warned.Reset();
        Beast->Warning.Reset();
    }
    Beast->ForceNetUpdate();
    return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FGHBeastTask::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
    auto* Beast = CastChecked<AGHTrainingBeast>(NotNullGet(Context.GetOwner()));
    // 调试提前刷新已更换生命代次，倒地阶段只需退出。
    if (Phase == EGHBeastPhase::Down && Beast->Health() > 0) return EStateTreeRunStatus::Succeeded;
    if (Phase != EGHBeastPhase::Down)
    {
        // 倒地由存活父状态抢占，不能在本帧触发攻击完成事件。
        if (!Beast->Health()) return EStateTreeRunStatus::Running;
        Beast->SensePlayers();
    }
    auto& Data = Context.GetInstanceData(*this);
    Data.Elapsed += DeltaTime;
    if (Data.ActiveDuration <= 0.f || Data.Elapsed < Data.ActiveDuration) return EStateTreeRunStatus::Running;
    if (Phase == EGHBeastPhase::Down)
    {
        Beast->Respawn();
        if (!Beast->Health()) return EStateTreeRunStatus::Running;
    }
    return EStateTreeRunStatus::Succeeded;
}
