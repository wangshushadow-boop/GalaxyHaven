#pragma once

#include "AI/GHWorkBoard.h"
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
    static UGHWorkApproach* Start(const FWorkTicket& Ticket);
    FGHApproachFinished OnFinished;
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UFUNCTION() void OnEmployerChanged(APawn* OldPawn, APawn* NewPawn);
    bool Finish(AGHPlanetCharacter* Arrived);
    FWorkTicket Ticket;
    bool bReturning = false;
    FVector Origin = FVector::ZeroVector;
    float Elapsed = 0.f;
};
