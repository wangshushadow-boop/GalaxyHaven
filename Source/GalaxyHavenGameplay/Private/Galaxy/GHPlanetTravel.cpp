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
    Pending = {};
    ReadyAt = 0.;
    const auto& Chart = State->GetChart();
    if (Route == EGHRoute::Shuttle && !GetDefault<UGHPlanetCatalog>()->CanFly(Chart.Generation.PlanetId, Planet, Chart.HasTestHome()))
    {
        Feedback = INVTEXT("没有直达航班，请经中央主星中转。");
        Result = EGHResult::Success;
        return;
    }
    if (!AGHFieldStation::AtPort(*Pawn))
    {
        const auto& Local = State->Planet();
        const auto Terrain = Local.Terrain();
        const double Meters = Terrain ? FVector::Distance(Pawn->GetActorLocation(),
            Local.Frame().ToWorld(Terrain->Landmarks().Port)) * .01 : 0.;
        Feedback = FText::FromString(FString::Printf(TEXT("请靠近星港登船区，距星港 %.1f 米。"), Meters));
        Result = EGHResult::Success;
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
    Pending = FGHActorIntent(*Pawn);
    Feedback = INVTEXT("正在准备目标星球…");
    Result = EGHResult::Success;
    ServerVisit(Pending, Planet, Plan);
}

FText UGHPlanetTravel::Status() const
{
    if (Pending.Control && !IsBoarding()) return {};
    if (ReadyAt <= 0.) return Feedback;
    const int32 Remaining = FMath::CeilToInt(ReadyAt - FPlatformTime::Seconds());
    return Remaining > 0 ? FText::Format(INVTEXT("请留在星港，{0} 秒后交接。"), Remaining) : INVTEXT("正在交接…");
}

void UGHPlanetTravel::ClientBoarding_Implementation(const FGHActorIntent& Intent, int32 Seconds)
{
    if (Intent != Pending || !IsBoarding()) return;
    ReadyAt = FPlatformTime::Seconds() + Seconds;
}

void UGHPlanetTravel::ClientResult_Implementation(const FGHActorIntent& Intent, const FText& Message, EGHResult InResult)
{
    if (Intent != Pending || !IsBoarding()) return;
    Pending = {};
    ReadyAt = 0.;
    Feedback = Message;
    Result = InResult;
}

void UGHPlanetTravel::ServerVisit_Implementation(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan)
{
    if (IsBoarding() || !Intent.Resolve(GetOwner())) return;
    if (GetNetMode() != NM_DedicatedServer || !GetDefault<UGHPlanetCatalog>()->Find(Planet))
        return ClientResult(Intent, INVTEXT("目的地不可用"));
    ScheduleDeparture(Intent, Planet, Plan, 0);
}

// 开星必须离开网络分发和世界遍历，候船结束后仍走相同的权威复核。
void UGHPlanetTravel::ScheduleDeparture(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan, int32 Seconds)
{
    Pending = Intent;
    if (Seconds) ClientBoarding(Intent, Seconds);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Intent, Planet, Plan, Seconds](float)
    {
        if (Pending == Intent) Depart(Intent, Planet, Plan, Seconds > 0);
        return false;
    }), float(Seconds));
}

bool UGHPlanetTravel::AtPort(const FGHActorIntent& Intent, bool bRequireGround) const
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Pawn = PC ? PC->ResolveOperator(Intent) : nullptr;
    return Pawn && !Pawn->IsPiloting() && !Pawn->AntiGravity().Active() &&
        (!bRequireGround || Pawn->GetCharacterMovement()->IsMovingOnGround()) &&
        Pawn->Actions().Allows(EGHMotion::Interact) && AGHFieldStation::AtPort(*Pawn);
}

void UGHPlanetTravel::Depart(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan, bool bReady)
{
    if (!Intent.Resolve(GetOwner())) return;
    Pending = {};
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC ? FGHGalaxyHost::For(*PC->GetWorld()) : nullptr;
    auto* Slot = Host ? Host->Players.Find(PC->AuthenticatedSlot()) : nullptr;
    if (!Slot || Slot->Online.Get() != PC || Slot->Flight.Id.IsValid() || !GH::Players::IsLoopback(PC->GetNetConnection()) ||
        Host->Worlds.FindRef(Slot->Current).Get() != GetWorld() || !AtPort(Intent, Plan.Route != EGHRoute::Shuttle))
        return ClientResult(Intent, INVTEXT("请先降落并在星港登船区出发。"));
    const auto Fare = Host->CheckFlight(PC->AuthenticatedSlot(), Slot->Current, Planet, Plan,
        PC->Inventory->GetSnapshot(), PC->Session->State());
    if (!Fare.Valid()) return ClientResult(Intent, INVTEXT("航线不可用，请检查通行权、货量、燃料和余额。"));
    if (!bReady && Fare.Seconds > 0) return ScheduleDeparture(Intent, Planet, Plan, Fare.Seconds);
    const auto* Target = Host->Open(Planet);
    if (!Intent.Resolve(PC)) return;
    if (!Target) return ClientResult(Intent, INVTEXT("目标星球未就绪，请稍后重试。"));
    if (const auto Error = Slot->CheckArrival(*Target, Planet, PC->Inventory->GetSnapshot(), PC->Session->State());
        !Error.IsEmpty()) return ClientResult(Intent, FText::FromString(Error));
    if (Intent.Resolve(PC)) PC->Handoff.Transfer(Planet, FGHGalaxyHost::ListeningPort(*Target), Plan);
}
