#include "Galaxy/GHPlanetTravel.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Planet/GHPlanetCharacter.h"
#include "Home/GHHome.h"
#include "GameFramework/CharacterMovementComponent.h"

UGHPlanetTravel::UGHPlanetTravel()
{
    SetIsReplicatedByDefault(true);
}

void UGHPlanetTravel::Visit(const FString& Planet, EGHRoute Route)
{
    if (IsBoarding() || GetNetMode() != NM_Client || !GetDefault<UGHPlanetCatalog>()->Find(Planet)) return;
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    if (!Pawn || !Pawn->CanSendInput() || !State) return;
    Requester = FGHActorIntent(*Pawn);
    bWaiting = false;
    ReadyAt = 0.;
    Feedback = {};
    const auto& Chart = State->GetChart();
    if (Route == EGHRoute::Shuttle && !GetDefault<UGHPlanetCatalog>()->CanFly(Chart.Generation.PlanetId, Planet, Chart.HasTestHome()))
    {
        Feedback = INVTEXT("没有直达航班，请经中央主星中转。");
        return;
    }
    if (!AGHFieldStation::AtPort(*Pawn))
    {
        const auto& Local = State->Planet();
        const auto Terrain = Local.Terrain();
        const double Meters = Terrain ? FVector::Distance(Pawn->GetActorLocation(),
            Local.Frame().ToWorld(Terrain->Landmarks().Port)) * .01 : 0.;
        Feedback = FText::FromString(FString::Printf(TEXT("请靠近星港登船区，距星港 %.1f 米。"), Meters));
        return;
    }
    const auto* Homes = PC->FindComponentByClass<UGHHomeComponent>();
    if (!Homes) return;
    FGHFlightPlan Plan;
    Plan.Route = Route;
    Plan.Quantity = GH::Transit::Payload(PC->Inventory->GetSnapshot(), PC->Session->State());
    Plan.Material = PC->Session->State().Ship.Material;
    if (const auto* Site = Homes->Find(Chart.Generation.PlanetId)) Plan.FromRevision = Site->Revision;
    if (const auto* Site = Homes->Find(Planet)) Plan.ToRevision = Site->Revision;
    bWaiting = true;
    Feedback = INVTEXT("正在准备目标星球…");
    ServerVisit(Requester, Planet, Plan);
}

bool UGHPlanetTravel::IsBoarding() const
{
    return (bWaiting && Requester.Resolve(GetOwner())) || Queued.Player();
}

FText UGHPlanetTravel::Status() const
{
    if (!Requester.Resolve(GetOwner())) return {};
    if (ReadyAt <= 0.) return Feedback;
    const int32 Remaining = FMath::CeilToInt(ReadyAt - FPlatformTime::Seconds());
    return Remaining > 0 ? FText::Format(INVTEXT("请留在星港，{0} 秒后交接。"), Remaining) : INVTEXT("正在交接…");
}

void UGHPlanetTravel::ClientBoarding_Implementation(const FGHActorIntent& Intent, int32 Seconds)
{
    if (!bWaiting || Intent != Requester || !Intent.Resolve(GetOwner())) return;
    ReadyAt = FPlatformTime::Seconds() + Seconds;
}

void UGHPlanetTravel::ClientResult_Implementation(const FGHActorIntent& Intent, const FText& Message)
{
    if (!bWaiting || Intent != Requester || !Intent.Resolve(GetOwner())) return;
    bWaiting = false;
    ReadyAt = 0.;
    Feedback = Message;
}

void UGHPlanetTravel::ServerVisit_Implementation(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan)
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    if (!PC || IsBoarding() || !Intent.Resolve(PC)) return;
    if (GetNetMode() != NM_DedicatedServer || !PC->Session->IsBound() || !GetDefault<UGHPlanetCatalog>()->Find(Planet))
        return ClientResult(Intent, INVTEXT("目的地不可用"));
    ScheduleDeparture({Intent, *PC->Session}, Planet, Plan, 0);
}

// 开星必须离开网络分发和世界遍历。旧回调只能结束自己的等待。
void UGHPlanetTravel::Queue(const FGHActorAuthority& Authority, int32 Seconds, TFunction<void(const FGHActorAuthority&)> Execute)
{
    Queued = Authority;
    if (Seconds) ClientBoarding(Authority.Actor, Seconds);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
        [this, Authority, Execute = MoveTemp(Execute)](float)
        {
            if (Queued != Authority) return false;
            Queued = {};
            if (Authority.Player()) Execute(Authority);
            else ClientResult(Authority.Actor, INVTEXT("角色已变化，请重新办理。"));
            return false;
        }), float(Seconds));
}

void UGHPlanetTravel::ScheduleDeparture(const FGHActorAuthority& Authority, const FString& Planet,
    const FGHFlightPlan& Plan, int32 Seconds)
{
    Queue(Authority, Seconds, [this, Planet, Plan, Seconds](const FGHActorAuthority& Original)
    {
        Depart(Original, Planet, Plan, Seconds > 0);
    });
}

bool UGHPlanetTravel::AtPort(const FGHActorAuthority& Authority, bool bRequireGround) const
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Pawn = PC ? PC->ResolveOperator(Authority) : nullptr;
    return Pawn && !Pawn->IsPiloting() && !Pawn->AntiGravity().Active() &&
        (!bRequireGround || Pawn->GetCharacterMovement()->IsMovingOnGround()) &&
        Pawn->Actions().Allows(EGHMotion::Interact) && AGHFieldStation::AtPort(*Pawn);
}

void UGHPlanetTravel::Depart(const FGHActorAuthority& Authority, const FString& Planet, const FGHFlightPlan& Plan, bool bReady)
{
    const auto& Intent = Authority.Actor;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC && GetWorld() ? FGHGalaxyHost::For(*GetWorld()) : nullptr;
    if (!Host) return ClientResult(Intent, INVTEXT("星港不可用。"));
    const int32 Id = PC->AuthenticatedSlot();
    const auto Origin = [&]() -> const FGHPlayerSlot*
    {
        const auto* Slot = Host->Players.Find(Id);
        if (!Slot || Slot->Online.Get() != PC || Slot->Flight.Id.IsValid() || !IsValid(PC) ||
            PC->AuthenticatedSlot() != Id || !GH::Players::IsLoopback(PC->GetNetConnection()) ||
            Host->Worlds.FindRef(Slot->Current).Get() != GetWorld() || !AtPort(Authority, Plan.Route != EGHRoute::Shuttle))
            return nullptr;
        return Slot;
    };
    const auto Quote = [&](const FGHPlayerSlot& Slot)
    {
        return Host->CheckFlight(Id, Slot.Current, Planet, Plan, PC->Inventory->GetSnapshot(), PC->Session->State());
    };
    const auto* Slot = Origin();
    if (!Slot) return ClientResult(Intent, INVTEXT("请先降落并在星港登船区出发。"));
    const auto Fare = Quote(*Slot);
    if (!Fare.Valid()) return ClientResult(Intent, INVTEXT("航线不可用，请检查通行权、货量、燃料和余额。"));
    if (!bReady && Fare.Seconds > 0) return ScheduleDeparture(Authority, Planet, Plan, Fare.Seconds);

    const auto* Target = Host->Open(Planet);
    Slot = Origin();
    if (!Target || Host->Worlds.FindRef(Planet).Get() != Target || !Slot || !Quote(*Slot).Valid())
        return ClientResult(Intent, INVTEXT("航班已变化或目标星球未就绪，请重试。"));
    if (const auto Error = Slot->CheckArrival(*Target, Planet, PC->Inventory->GetSnapshot(), PC->Session->State());
        !Error.IsEmpty()) return ClientResult(Intent, FText::FromString(Error));
    if (Authority.Player()) PC->Handoff.Transfer(Planet, FGHGalaxyHost::ListeningPort(*Target), Plan);
}
