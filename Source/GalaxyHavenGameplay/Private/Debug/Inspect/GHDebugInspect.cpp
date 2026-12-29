#include "Debug/GHDebugInspect.h"
#include "Debug/GHDebug.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/App.h"
#include "Planet/GHPlanetMovement.h"

GH::Debug::FSample GH::Debug::Sample(const APlayerController& Player)
{
    FSample State;
    if (!Enabled() || !Player.IsLocalController() || !Player.GetWorld()) return State;
    State.Time = Player.GetWorld()->GetTimeSeconds();
    State.FrameMs = 1000. * FApp::GetDeltaTime();
    if (const auto* OwnerState = Player.GetPlayerState<APlayerState>())
        State.PingMs = OwnerState->GetPingInMilliseconds();
    if (const auto* Connection = Player.GetNetConnection())
    {
        State.InBytesPerSecond = Connection->InBytesPerSecond;
        State.OutBytesPerSecond = Connection->OutBytesPerSecond;
    }
    const auto* Pawn = Player.GetPawn<AGHPlanetCharacter>();
    if (!IsValid(Pawn) || !Pawn->IsLocallyControlled()) return State;
    const auto* Movement = CastChecked<UGHPlanetMovement>(Pawn->GetCharacterMovement());
    State.MovementRevision = Movement->Rules().Revision;
    State.Corrections = Movement->Corrections;
    State.PeakErrorCm = Movement->PeakErrorCm;
    State.Location = Pawn->GetActorLocation();
    State.Speed = Pawn->GetVelocity().Size();
    State.SpeedLimit = Movement->GetMaxSpeed();
    State.Health = Pawn->Health();
    State.Stamina = Pawn->Stamina();
    State.Life = Pawn->Actions().Life();
    State.ActionSerial = Pawn->Actions().AuthorityFrame().Serial;
    const auto Travel = Pawn->GetTraversal(&State.Phase);
    if (Travel == EGHTraversal::Climb) State.Motion = TEXT("攀爬");
    else if (Travel != EGHTraversal::None)
        State.Motion = Travel == EGHTraversal::Roll ? TEXT("翻滚") : TEXT("滑铲");
    else if (Pawn->Mount().IsMounted()) State.Motion = TEXT("骑乘");
    else if (const auto Action = Pawn->Actions().Current(&State.Phase); Action != EGHMotion::Idle)
        State.Motion = StaticEnum<EGHMotion>()->GetNameStringByValue(int64(Action));
    else if (Movement->IsFalling()) State.Motion = TEXT("空中");
    else if (Pawn->bIsCrouched) State.Motion = TEXT("蹲伏");
    else if (Movement->bAiming) State.Motion = TEXT("瞄准");
    else if (State.Speed < 1.) State.Motion = TEXT("静止");
    else State.Motion = Movement->bSprinting ? TEXT("快跑") : TEXT("行走");
    return State;
}
