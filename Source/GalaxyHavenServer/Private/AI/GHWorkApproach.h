#pragma once

#include "AI/GHWorkBoard.h"
#include "AI/GHWorkRoute.h"
#include "Components/ActorComponent.h"
#include "GHWorkApproach.generated.h"

class APawn;

// 到站交回工人，中断时交回空指针。派发方决定是否让工人走回原处。
DECLARE_DELEGATE_RetVal_TwoParams(bool, FGHApproachFinished, const FWorkTicket&, AGHPlanetCharacter*);

UCLASS(Transient)
class UGHWorkApproach final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHWorkApproach();
    static UGHWorkApproach* Start(const FWorkTicket& Ticket, const GH::AI::FWorkRoute& Path);
    FGHApproachFinished OnFinished;
#if WITH_DEV_AUTOMATION_TESTS
    TFunction<void(const GH::AI::FWorkRoute&, FVector, double)> ObserveStep;
#endif
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UFUNCTION() void OnEmployerChanged(APawn* OldPawn, APawn* NewPawn);
    bool Finish(AGHPlanetCharacter* Arrived);
    FWorkTicket Ticket;
    GH::AI::FWorkRoute Route;
    bool bReturning = false;
    float Elapsed = 0.f;
};
