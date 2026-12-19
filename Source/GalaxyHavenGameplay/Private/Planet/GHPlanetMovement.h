#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "GHPlanetMovement.generated.h"

struct FGHTravelStep
{
    EGHTraversal Action = EGHTraversal::None;
    FVector Direction = FVector::ZeroVector;
    float Elapsed = 0;
    float Cooldown = 0;
    static float Duration(EGHTraversal Type) { return Type == EGHTraversal::Slide ? .62f : .46f; }
};

// 每个预测、重放及服务端移动步都根据当前位置更新球形重力。
UCLASS()
class UGHPlanetMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    bool bSprinting = false;
    bool bAiming = false;
    bool bRoll = false;
    FGHTravelStep Step;
    virtual FRotator ComputeOrientToMovementRotation(const FRotator& Current, float Delta, FRotator& DeltaRot) const override;
    virtual void CalcVelocity(float Delta, float Friction, bool bFluid, float Braking) override;
    virtual bool ClientUpdatePositionAfterServerUpdate() override;
    virtual float GetMaxSpeed() const override;
    virtual bool CanCrouchInCurrentState() const override;
    virtual bool CanAttemptJump() const override;
    virtual void SetBase(FMovementBaseInterfaceData* Base, FName Bone, bool bNotifyActor) override;
    virtual void PerformMovement(float DeltaSeconds) override;
    virtual void UpdateFromCompressedFlags(uint8 Flags) override;
    virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
};
