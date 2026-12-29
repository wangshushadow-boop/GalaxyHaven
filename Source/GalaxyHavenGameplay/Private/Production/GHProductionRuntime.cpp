#include "Production/GHProductionRuntime.h"
#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"
#include "Production/GHProductionPlans.h"
#include "Engine/World.h"
#include "TimerManager.h"

void FGHProductionRuntime::SetOperating(UGHPlayerSession& Session, bool bRunning)
{
    const auto& J = Session.State();
    auto* Station = J.Order.FacilityId ? J.Mill.Get() : J.Camp.Get();
    if (IsValid(Station)) Station->SetOperating(Session, J.Order.Id, bRunning);
}

void FGHProductionRuntime::Restore(UGHPlayerSession& Session, TWeakObjectPtr<AGHFieldStation> SavedMill,
    float RemainingSeconds)
{
    auto& J = Session.Journal;
    J.Mill = SavedMill.Get();
    // 弱引用过期表示离线期间失厂。已退料或待领的快照不再重复判定。
    if (!SavedMill.IsExplicitlyNull() && (!J.Mill || !J.Mill->HasSupport())) MillLost(Session);
    Commit(Session, RemainingSeconds);
}

void FGHProductionRuntime::Commit(UGHPlayerSession& Session, TOptional<float> RemainingSeconds)
{
    auto& J = Session.Journal;
    const bool bRunning = J.Order.Stage == EGHOrder::Running;
    if (IsValid(J.Mill))
    {
        J.Mill->Operator = &Session;
        // 暂停释放台面，重连后待领成品也要恢复保护。
        if (J.Order.FacilityId) J.Mill->SetInUse(bRunning || J.Order.Stage == EGHOrder::Ready);
    }
    if (!bRunning) return;
    const float Seconds = RemainingSeconds.Get(J.Order.DurationMs / 1000.f);
    J.Order.EndTime = Session.GetWorld()->GetTimeSeconds() + Seconds;
    if (Seconds <= 0.f) return Finish(Session);
    Session.GetWorld()->GetTimerManager().SetTimer(Timer,
        FTimerDelegate::CreateWeakLambda(&Session, [this, &Session, Id = J.Order.Id]
        {
            if (Session.IsBound() && Session.State().Order.Id == Id) Finish(Session);
        }), Seconds, false);
    SetOperating(Session, true);
}

float FGHProductionRuntime::Stop(UGHPlayerSession& Session)
{
    auto& J = Session.Journal;
    float Remaining = 0.f;
    if (J.Order.Stage == EGHOrder::Running)
    {
        auto& Timers = Session.GetWorld()->GetTimerManager();
        Remaining = FMath::Max(0.f, Timers.GetTimerRemaining(Timer));
        Timers.ClearTimer(Timer);
        SetOperating(Session, false);
    }
    if (IsValid(J.Mill) && J.Mill->Operator.HasSameIndexAndSerialNumber(TWeakObjectPtr<UGHPlayerSession>(&Session)))
    {
        J.Mill->SetInUse(false);
        J.Mill->Operator.Reset();
    }
    J.Order.EndTime = 0.;
    return Remaining;
}

void FGHProductionRuntime::Finish(UGHPlayerSession& Session)
{
    auto& J = Session.Journal;
    auto& Order = J.Order;
    if (Order.Stage != EGHOrder::Running || J.Revision == MAX_int32) return;
    // 完工计时可能先于设施轮询到达，必须重新核对支撑。
    if (Order.FacilityId && (!IsValid(J.Mill) || !J.Mill->HasSupport()))
        return MillLost(Session);
    SetOperating(Session, false);
    Order.Stage = GH::Production::FinishOrder(Order.Stage, true);
    ++J.Revision;
    UE_LOG(LogTemp, Display, TEXT("Journey ready owner=%s order=%d revision=%d definition=%d"),
        *Session.GetOwner()->GetName(), Order.Id, J.Revision, Order.DefinitionId);
    Session.GetOwner()->ForceNetUpdate();
}

void FGHProductionRuntime::OnFacilityRemoved(UGHPlayerSession& Session, const AGHFieldStation& Station)
{
    // 同一设施定义的其他实例、未提交的安装和已经解除的绑定都不能触发失厂。
    if (Session.State().Mill == &Station) Session.Production.MillLost(Session);
}

void FGHProductionRuntime::MillLost(UGHPlayerSession& Session)
{
    auto& J = Session.Journal;
    // 营地工单不受个人设施拆除影响。
    if (J.Order.FacilityId)
    {
        Stop(Session);
        J.Order.Stage = GH::Production::FinishOrder(J.Order.Stage, false);
    }
    J.Mill = nullptr;
    if (J.Revision < MAX_int32) ++J.Revision;
    J.FacilityChanged = J.Revision;
    Session.GetOwner()->ForceNetUpdate();
}
