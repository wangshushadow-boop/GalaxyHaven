#include "Action/GHActions.h"
#include "Action/GHActionRules.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Journey/GHJourney.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"

DEFINE_LOG_CATEGORY(LogGHMelee);

UGHJourney* GH::Actions::Journal(AGHPlanetCharacter& Pawn)
{
    auto* Controller = Pawn.GetController();
    return Controller ? Controller->FindComponentByClass<UGHJourney>() : nullptr;
}

UGHActions::UGHActions()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGHActions::BeginPlay()
{
    Super::BeginPlay();
    if (!GetOwner()->HasAuthority()) return;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* System = Pawn->GetAbilitySystemComponent();
    System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(),float(GH::Debug::Read(GetWorld(),EGHParam::HealthLimit)));
    System->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(),float(GH::Debug::Read(GetWorld(),EGHParam::StaminaLimit)));
}

void UGHActions::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHActions, Authoritative);
    DOREPLIFETIME(UGHActions, LifeId);
    DOREPLIFETIME(UGHActions, Counter);
}

int64 UGHActions::Now() const
{
    const auto* Game = GetWorld()->GetGameState();
    return FMath::Max<int64>(0, FMath::FloorToInt64(1000. * (Game ?
        Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds())));
}

const FGHActionFrame& UGHActions::Visible() const
{
    if (PredictionId) return Predicted;
    return Confirmed.Serial > Authoritative.Serial ? Confirmed : Authoritative;
}

bool UGHActions::HasMeleeWork() const
{
    return Active.Instance || GH::Actions::PendingPress(Authoritative) || Authoritative.bGuardQueued;
}

void UGHActions::RefreshTickEnabled()
{
    SetComponentTickEnabled(GetOwner()->HasAuthority() ? Swing.Serial || HasMeleeWork() : Buffered.Move != EGHMotion::Idle);
}

void UGHActions::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta,Type,Tick);
    if (GetOwner()->HasAuthority())
    {
        if (Swing.Serial) AdvanceSwing();
        if (HasMeleeWork()) TickMelee();
    }
    else TickBuffer();
}

void UGHActions::Clear()
{
    ClearBuffer();
    PredictionId = 0;
    if (GetOwner()->HasAuthority() && (Authoritative.Motion != EGHMotion::Idle ||
        GH::Actions::PendingPress(Authoritative))) Commit(EGHMotion::Idle);
}

void AGHPlanetCharacter::CancelActions()
{
    EndArrowEffects();
    ++ArrowSession;
    GH::Combat::ClearRiposte(*this);
    Actions().Clear();
    Mount().ForceDismount();
    Hands().StopUse();
    auto* Movement = CastChecked<UGHPlanetMovement>(GetCharacterMovement());
    Movement->Step = {};
    Movement->bRoll = false;
    Movement->bClimbJump = false;
    StopJumping();
    Traversal = {};
}
