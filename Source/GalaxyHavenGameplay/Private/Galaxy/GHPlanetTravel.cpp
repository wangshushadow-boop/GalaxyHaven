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
    if (bWaiting || GetNetMode() != NM_Client || !GetDefault<UGHPlanetCatalog>()->Find(Planet)) return;
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!PC || !PC->GetPawn() || !State) return;
    const auto& Chart = State->GetChart();
    if (Route == EGHRoute::Shuttle && !GetDefault<UGHPlanetCatalog>()->CanFly(Chart.Generation.PlanetId, Planet, Chart.HasTestHome()))
    {
        Feedback = INVTEXT("没有直达航班，请经中央主星中转。");
        return;
    }
    if (!AGHFieldStation::AtPort(*PC->GetPawn()))
    {
        const auto& Local = State->Planet();
        const auto Terrain = Local.Terrain();
        const double Meters = Terrain ? FVector::Distance(PC->GetPawn()->GetActorLocation(),
            Local.Frame().ToWorld(Terrain->Landmarks().Port)) * .01 : 0.;
        Feedback = FText::FromString(FString::Printf(TEXT("请靠近星港登船区，距星港 %.1f 米。"), Meters));
        return;
    }
    const auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
    const auto* Homes = PC->FindComponentByClass<UGHHomeComponent>();
    const auto* Inventory = PC->FindComponentByClass<UGHInventoryComponent>();
    if (!Session || !Homes || !Inventory) return;
    FGHFlightPlan Plan;
    Plan.Route = Route;
    Plan.Quantity = GH::Transit::Payload(Inventory->GetSnapshot(), Session->State());
    Plan.Material = Session->State().Ship.Material;
    if (const auto* Site = Homes->Find(Chart.Generation.PlanetId)) Plan.FromRevision = Site->Revision;
    if (const auto* Site = Homes->Find(Planet)) Plan.ToRevision = Site->Revision;
    bWaiting = true;
    Feedback = INVTEXT("正在准备目标星球…");
    ServerVisit(Planet, Plan);
}

FText UGHPlanetTravel::Status() const
{
    if (ReadyAt <= 0.) return Feedback;
    const int32 Remaining = FMath::CeilToInt(ReadyAt - FPlatformTime::Seconds());
    return Remaining > 0 ? FText::Format(INVTEXT("请留在星港，{0} 秒后交接。"), Remaining) : INVTEXT("正在交接…");
}

void UGHPlanetTravel::ClientBoarding_Implementation(int32 Seconds)
{
    ReadyAt = FPlatformTime::Seconds() + Seconds;
}

void UGHPlanetTravel::ClientResult_Implementation(const FText& Message)
{
    bWaiting = false;
    ReadyAt = 0.;
    Feedback = Message;
}

void UGHPlanetTravel::ServerVisit_Implementation(const FString& Planet, const FGHFlightPlan& Plan)
{
    if (bLaunching) return;
    if (GetNetMode() != NM_DedicatedServer || !GetDefault<UGHPlanetCatalog>()->Find(Planet))
        return ClientResult(INVTEXT("目的地不可用"));
    // 不在网络分发或世界遍历期间增加引擎世界上下文。
    bLaunching = true;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Planet, Plan](float)
    {
        Depart(Planet, Plan, false);
        return false;
    }));
}

bool UGHPlanetTravel::AtPort(bool bRequireGround) const
{
    const auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    const auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    return Pawn && Pawn->GetController() == PC && PC->Session->IsBound() && !PC->bWriteFailed &&
        Pawn->Health() > 0 && !Pawn->IsPiloting() && !Pawn->AntiGravity().Active() &&
        (!bRequireGround || Pawn->GetCharacterMovement()->IsMovingOnGround()) &&
        Pawn->Actions().Allows(EGHMotion::Interact) && AGHFieldStation::AtPort(*Pawn);
}

void UGHPlanetTravel::Depart(const FString& Planet, const FGHFlightPlan& Plan, bool bReady)
{
    bLaunching = false;
    auto* PC = Cast<AGHInventoryPlayerController>(GetOwner());
    auto* Host = PC ? FGHGalaxyHost::For(*PC->GetWorld()) : nullptr;
    auto* Slot = Host ? Host->Players.Find(PC->PlayerSlot) : nullptr;
    if (!Slot || Slot->Online.Get() != PC || Slot->Flight.Id.IsValid() || !GH::Players::IsLoopback(PC->GetNetConnection()) ||
        Host->Worlds.FindRef(Slot->Current).Get() != GetWorld() || !AtPort(Plan.Route != EGHRoute::Shuttle))
        return ClientResult(INVTEXT("请先降落并在星港登船区出发。"));
    const auto Fare = Host->CheckFlight(PC->PlayerSlot, Slot->Current, Planet, Plan,
        PC->Inventory->GetSnapshot(), PC->Session->State());
    if (!Fare.Valid()) return ClientResult(INVTEXT("航线不可用，请检查通行权、货量、燃料和余额。"));
    if (!bReady && Fare.Seconds > 0)
    {
        bLaunching = true;
        ClientBoarding(Fare.Seconds);
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Planet, Plan](float)
        {
            Depart(Planet, Plan, true);
            return false;
        }), float(Fare.Seconds));
        return;
    }
    const auto* Target = Host->Open(Planet);
    if (!Target) return ClientResult(INVTEXT("目标星球未就绪，请稍后重试。"));
    if (const auto Error = Slot->CheckArrival(*Target, Planet, PC->Inventory->GetSnapshot(), PC->Session->State());
        !Error.IsEmpty()) return ClientResult(FText::FromString(Error));
    PC->Transfer(Planet, FGHGalaxyHost::ListeningPort(*Target), Plan);
}
