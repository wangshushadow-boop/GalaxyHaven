#include "Production/GHProductionRuntime.h"
#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Home/GHHome.h"
#include "Production/GHOrderRules.h"
#include "Quest/GHQuestPlans.h"
#include "Engine/World.h"
#include "TimerManager.h"

bool FGHWorkplace::Selectable() const
{
    return !bLost || GH::Production::CanCollectOrder(Order.Stage);
}

void FGHProductionState::AddAway(const FGHWorkplace& Place)
{
    if (Place.Id && !Place.bLost) ++AwayFacilities;
    if (!GH::Production::IsOrderIdle(Place.Order.Stage)) Away.Add(Place.Order);
}

const FGHWorkplace* FGHProductionState::Owned(const AGHFieldStation& Station) const
{
    return Places.FindByPredicate([&](const auto& P){ return P.Station == &Station; });
}

void UGHPlayerSession::EnterCamp(AGHFieldStation& Camp)
{
    if (!bBound || !GetOwner()->HasAuthority() || Journal.Camp == &Camp || !Journal.CanAdvance()) return;
    const auto& Order = Journal.Production.Places[0].Order;
    if (Order.Stage == EGHOrder::Running)
    {
        if (IsValid(Journal.Camp)) Journal.Camp->SetOperating(*this, Order.Id, false);
        Camp.SetOperating(*this, Order.Id, true);
    }
    Journal.Camp = &Camp;
    Journal.FacilityChanged = ++Journal.Revision;
}

void UGHPlayerSession::CommitOrder(int32 PlaceId, FGHProductionOrder&& Order)
{
    auto* Place = Journal.Production.Find(PlaceId);
    check(Place);
    ++Journal.Revision;
    if (Order.Stage == EGHOrder::Running)
        Order.DurationMs = GH::Production::WorkDurationMs(Order.DurationMs, Journal.Quest);
    // 仅领取成品的同一次库存提交推进制造委托。开工、完工通知、退料和读档均不计。
    if (Place->Order.Stage == EGHOrder::Ready && Order.Stage == EGHOrder::Collected)
        for (int32 Item = 0; Item < Order.Outputs.Num(); ++Item)
            if (Order.Outputs[Item] > 0 && GH::Quests::CreditCraft(Journal.Quest, uint8(Item), Order.Outputs[Item]))
                Journal.QuestChanged = Journal.Revision;
    Place->Order = MoveTemp(Order);
    Work.Start(*this, *Place);
}

void UGHPlayerSession::InstallMill(AGHFieldStation& Mill)
{
    auto& Places = Journal.Production.Places;
    Places.RemoveAll([](const auto& P){ return !P.Selectable(); });
    auto& Place = Places.AddDefaulted_GetRef();
    Place.Station = &Mill;
    Mill.WorkplaceId = Place.Id = Journal.FacilityChanged = ++Journal.Revision;
}

void UGHPlayerSession::OnFacilityRemoved(const AGHFieldStation& Station)
{
    for (auto& Place : Journal.Production.Places)
        if (Place.Station == &Station) return Work.Lost(*this, Place);
}

void FGHProductionRuntime::SetOperating(UGHPlayerSession& Session, const FGHWorkplace& Place, bool bRunning)
{
    auto* Station = Place.Id ? Place.Station.Get() : Session.State().Camp.Get();
    if (IsValid(Station)) Station->SetOperating(Session, Place.Order.Id, bRunning);
}

void FGHProductionRuntime::Restore(UGHPlayerSession& Session, const TMap<int32, FGHPausedWork>& Saved)
{
    auto& Journal = Session.Journal;
    for (auto& Place : Journal.Production.Places)
    {
        if (Place.bLost) continue;
        if (!Place.Id && !Journal.Camp && Place.Order.Stage == EGHOrder::Running)
            Journal.Camp = AGHFieldStation::StationAt(*Session.GetWorld(), EGHStationSite::Service);
        const auto Info = Saved.FindRef(Place.Id);
        Place.Station = Info.Station.Get();
        if (Place.Id && (!Place.Station || !Place.Station->HasSupport())) Lost(Session, Place);
        else Start(Session, Place, Info.Remaining);
    }
}

void FGHProductionRuntime::Start(UGHPlayerSession& Session, FGHWorkplace& Place, TOptional<float> Remaining)
{
    auto& Order = Place.Order;
    const bool bRunning = Order.Stage == EGHOrder::Running;
    if (IsValid(Place.Station))
        Place.Station->BindOperator(Session, bRunning || Order.Stage == EGHOrder::Ready);
    if (!bRunning) return;
    const float Seconds = Remaining.Get(Order.DurationMs / 1000.f);
    Order.EndTime = Session.GetWorld()->GetTimeSeconds() + Seconds;
    if (Seconds <= 0.f) return Finish(Session, Place.Id, Order.Id);
    Session.GetWorld()->GetTimerManager().SetTimer(Timers.FindOrAdd(Place.Id),
        FTimerDelegate::CreateWeakLambda(&Session, [this, &Session, Id = Place.Id, Job = Order.Id]
        {
            if (Session.IsBound()) Finish(Session, Id, Job);
        }), Seconds, false);
    SetOperating(Session, Place, true);
}

void FGHProductionRuntime::Stop(UGHPlayerSession& Session, FGHWorkplace& Place)
{
    FTimerHandle Handle;
    if (Timers.RemoveAndCopyValue(Place.Id, Handle))
        Session.GetWorld()->GetTimerManager().ClearTimer(Handle);
    SetOperating(Session, Place, false);
    Place.Order.EndTime = 0.;
}

void FGHProductionRuntime::Pause(UGHPlayerSession& Session, TMap<int32, FGHPausedWork>* Saved)
{
    if (Saved) Saved->Reset();
    for (auto& Place : Session.Journal.Production.Places)
    {
        if (Place.bLost) continue;
        if (Saved)
        {
            auto& Info = Saved->Add(Place.Id);
            Info.Station = Place.Station.Get();
            if (const auto* Handle = Timers.Find(Place.Id))
                Info.Remaining = FMath::Max(0.f, Session.GetWorld()->GetTimerManager().GetTimerRemaining(*Handle));
        }
        Stop(Session, Place);
        if (IsValid(Place.Station)) Place.Station->ReleaseOperator(Session);
        Place.Station = nullptr;
    }
}

void FGHProductionRuntime::Finish(UGHPlayerSession& Session, int32 PlaceId, int32 OrderId)
{
    auto& J = Session.Journal;
    auto* Place = J.Production.Find(PlaceId);
    if (!Place || Place->Order.Id != OrderId || Place->Order.Stage != EGHOrder::Running || J.Revision == MAX_int32) return;
    // 完工计时可能先于设施轮询到达，必须重新核对支撑。
    if (PlaceId && (!IsValid(Place->Station) || !Place->Station->HasSupport()))
        return Lost(Session, *Place);
    Stop(Session, *Place);
    auto& Order = Place->Order;
    // 租约可能在返航检查前到期。家园公共工位和私人设施都只能在原星且仍有管理权时完工。
    bool bAvailable = true;
    if (!Order.HomeId.IsEmpty())
    {
        const auto* State = Session.GetWorld()->GetGameState<AGHGalaxyGameState>();
        bAvailable = State && State->GetChart().Generation.PlanetId == Order.HomeId &&
            GH::Home::Allowed(*Session.GetOwner(), EGHHomeRight::Manage);
    }
    Order.Stage = GH::Production::FinishOrder(Order.Stage, bAvailable);
    ++J.Revision;
    UE_LOG(LogTemp, Display, TEXT("Journey %s owner=%s order=%d revision=%d definition=%d place=%d"),
        bAvailable ? TEXT("ready") : TEXT("refund"), *Session.GetOwner()->GetName(),
        Order.Id, J.Revision, Order.DefinitionId, PlaceId);
    Session.GetOwner()->ForceNetUpdate();
}

void FGHProductionRuntime::Lost(UGHPlayerSession& Session, FGHWorkplace& Place)
{
    if (!Place.Id || Place.bLost) return;
    Stop(Session, Place);
    if (IsValid(Place.Station)) Place.Station->ReleaseOperator(Session);
    Place.Order.Stage = GH::Production::FinishOrder(Place.Order.Stage, false);
    Place.Station = nullptr;
    Place.bLost = true;
    auto& J = Session.Journal;
    if (J.Revision < MAX_int32) ++J.Revision;
    J.FacilityChanged = J.Revision;
    Session.GetOwner()->ForceNetUpdate();
}
