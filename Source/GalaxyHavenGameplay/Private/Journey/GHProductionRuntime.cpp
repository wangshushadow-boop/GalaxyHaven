#include "Journey/GHProductionRuntime.h"
#include "Journey/GHJourney.h"
#include "Journey/GHJourneyRules.h"
#include "Engine/World.h"
#include "TimerManager.h"

void FGHProductionRuntime::SetOperating(UGHJourney& Session, bool bRunning)
{
    const auto& J = Session.State();
    auto* Station = J.Order.FacilityId ? J.Mill.Get() : J.Camp.Get();
    if (IsValid(Station)) Station->SetOperating(Session, bRunning);
}

void FGHProductionRuntime::Commit(UGHJourney& Session)
{
    const auto& J = Session.State();
    const bool bStart = J.Order.Stage == EGHOrder::Running;
    if (bStart)
    {
        Session.GetWorld()->GetTimerManager().SetTimer(Timer,
            FTimerDelegate::CreateWeakLambda(&Session, [this, &Session] { Finish(Session); }),
            J.Order.DurationMs / 1000.f, false);
        SetOperating(Session, true);
    }
    // 完工只停机，取走成品或退料后才解除支撑占用。
    if (J.Order.FacilityId && IsValid(J.Mill)) J.Mill->SetInUse(bStart);
}

void FGHProductionRuntime::Stop(UGHJourney& Session)
{
    const auto& J = Session.State();
    if (J.Order.Stage == EGHOrder::Running)
    {
        Session.GetWorld()->GetTimerManager().ClearTimer(Timer);
        SetOperating(Session, false);
    }
    if (IsValid(J.Mill)) J.Mill->SetInUse(false);
}

void FGHProductionRuntime::Finish(UGHJourney& Session)
{
    auto& J = Session.Journal;
    auto& Order = J.Order;
    if (Order.Stage != EGHOrder::Running || J.Revision == MAX_int32) return;
    // 完工计时可能先于设施轮询到达，必须重新核对支撑。
    if (Order.FacilityId && (!IsValid(J.Mill) || !J.Mill->HasSupport()))
        return MillLost(Session);
    SetOperating(Session, false);
    Order.Stage = GH::Journey::FinishOrder(Order.Stage, true);
    ++J.Revision;
    UE_LOG(LogTemp, Display, TEXT("Journey ready owner=%s order=%d revision=%d definition=%d"),
        *Session.GetOwner()->GetName(), Order.Id, J.Revision, Order.DefinitionId);
    Session.GetOwner()->ForceNetUpdate();
}

void FGHProductionRuntime::MillLost(UGHJourney& Session)
{
    auto& J = Session.Journal;
    // 营地工单不受个人设施拆除影响。
    if (J.Order.FacilityId)
    {
        Stop(Session);
        J.Order.Stage = GH::Journey::FinishOrder(J.Order.Stage, false);
    }
    J.Mill = nullptr;
    if (J.Revision < MAX_int32) ++J.Revision;
    J.FacilityChanged = J.Revision;
    Session.GetOwner()->ForceNetUpdate();
}
