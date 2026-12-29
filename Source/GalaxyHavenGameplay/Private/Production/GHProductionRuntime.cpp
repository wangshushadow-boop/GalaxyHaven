#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"
#include "Inventory/GHInventoryComponent.h"
#include "Production/GHProductionPlans.h"
#include "Engine/World.h"
#include "TimerManager.h"

void UGHPlayerSession::CommitOrder(FGHProductionOrder&& Order)
{
    Journal.Order = MoveTemp(Order);
    ++Journal.Revision;
    StartProduction();
}

void UGHPlayerSession::InstallMill(AGHFieldStation& Mill)
{
    Journal.Mill = &Mill;
    Journal.FacilityChanged = ++Journal.Revision;
}

void UGHPlayerSession::SetOperating(bool bRunning)
{
    const auto& J = Journal;
    auto* Station = J.Order.FacilityId ? J.Mill.Get() : J.Camp.Get();
    if (IsValid(Station)) Station->SetOperating(*this, J.Order.Id, bRunning);
}

void UGHPlayerSession::RestoreProduction(TWeakObjectPtr<AGHFieldStation> SavedMill,
    float RemainingSeconds)
{
    if (auto* Bag = GetOwner()->FindComponentByClass<UGHInventoryComponent>())
        Bag->DeliveryCheck.BindWeakLambda(this, [this](const FGHInventorySnapshot& Next)
        {
            return GH::Production::CanDeliver(Journal.Order, Next);
        });
    auto& J = Journal;
    J.Mill = SavedMill.Get();
    // 弱引用过期表示离线期间失厂。已退料或待领的快照不再重复判定。
    if (!SavedMill.IsExplicitlyNull() && (!J.Mill || !J.Mill->HasSupport())) MillLost();
    StartProduction(RemainingSeconds);
}

void UGHPlayerSession::StartProduction(TOptional<float> RemainingSeconds)
{
    auto& J = Journal;
    const bool bRunning = J.Order.Stage == EGHOrder::Running;
    if (IsValid(J.Mill))
    {
        // 暂停释放台面，重连后待领成品也要恢复保护。
        J.Mill->BindOperator(*this, J.Order.FacilityId && (bRunning || J.Order.Stage == EGHOrder::Ready));
    }
    if (!bRunning) return;
    const float Seconds = RemainingSeconds.Get(J.Order.DurationMs / 1000.f);
    J.Order.EndTime = GetWorld()->GetTimeSeconds() + Seconds;
    if (Seconds <= 0.f) return FinishProduction();
    GetWorld()->GetTimerManager().SetTimer(ProductionTimer,
        FTimerDelegate::CreateWeakLambda(this, [this, Id = J.Order.Id]
        {
            if (IsBound() && Journal.Order.Id == Id) FinishProduction();
        }), Seconds, false);
    SetOperating(true);
}

float UGHPlayerSession::StopProduction()
{
    auto& J = Journal;
    float Remaining = 0.f;
    if (J.Order.Stage == EGHOrder::Running)
    {
        auto& Timers = GetWorld()->GetTimerManager();
        Remaining = FMath::Max(0.f, Timers.GetTimerRemaining(ProductionTimer));
        Timers.ClearTimer(ProductionTimer);
        SetOperating(false);
    }
    if (IsValid(J.Mill)) J.Mill->ReleaseOperator(*this);
    J.Order.EndTime = 0.;
    return Remaining;
}

void UGHPlayerSession::FinishProduction()
{
    auto& J = Journal;
    auto& Order = J.Order;
    if (Order.Stage != EGHOrder::Running || J.Revision == MAX_int32) return;
    // 完工计时可能先于设施轮询到达，必须重新核对支撑。
    if (Order.FacilityId && (!IsValid(J.Mill) || !J.Mill->HasSupport()))
        return MillLost();
    SetOperating(false);
    Order.Stage = GH::Production::FinishOrder(Order.Stage, true);
    ++J.Revision;
    UE_LOG(LogTemp, Display, TEXT("Journey ready owner=%s order=%d revision=%d definition=%d"),
        *GetOwner()->GetName(), Order.Id, J.Revision, Order.DefinitionId);
    GetOwner()->ForceNetUpdate();
}

void UGHPlayerSession::OnFacilityRemoved(const AGHFieldStation& Station)
{
    // 同一设施定义的其他实例、未提交的安装和已经解除的绑定都不能触发失厂。
    if (Journal.Mill == &Station) MillLost();
}

void UGHPlayerSession::MillLost()
{
    auto& J = Journal;
    // 营地工单不受个人设施拆除影响。
    if (J.Order.FacilityId)
    {
        StopProduction();
        J.Order.Stage = GH::Production::FinishOrder(J.Order.Stage, false);
    }
    J.Mill = nullptr;
    if (J.Revision < MAX_int32) ++J.Revision;
    J.FacilityChanged = J.Revision;
    GetOwner()->ForceNetUpdate();
}
