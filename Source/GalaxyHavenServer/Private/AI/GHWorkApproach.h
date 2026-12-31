#pragma once

#include "AI/GHWorkBoard.h"
#include "Components/ActorComponent.h"
#include "GHWorkApproach.generated.h"

class APawn;
class UGHJourney;
struct FGHJourneyRequest;

// 只存在于专服的临时农工身上。行走时不占工位、不持有库存，离场不影响已提交的生产。
UCLASS(Transient)
class UGHWorkApproach final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHWorkApproach();
    static bool Start(const FWorkTicket& Ticket, UGHJourney& Journey, const FGHJourneyRequest& Request);
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UFUNCTION() void OnEmployerChanged(APawn* OldPawn, APawn* NewPawn);
    FWorkTicket Ticket;
    TWeakObjectPtr<UGHJourney> Recipient;
    int32 RequestId = 0;
    FVector Origin = FVector::ZeroVector;
    float Elapsed = 0.f;
};
