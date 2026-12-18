#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "GHPlanetMovement.generated.h"

// 每个预测、重放及服务端移动步都根据当前位置更新球形重力。
UCLASS()
class UGHPlanetMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()
public:
    bool bSprinting = false;
    virtual float GetMaxSpeed() const override;
    virtual void SetBase(FMovementBaseInterfaceData* Base, FName Bone, bool bNotifyActor) override;
    virtual void PerformMovement(float DeltaSeconds) override;
    virtual void UpdateFromCompressedFlags(uint8 Flags) override;
    virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
};
