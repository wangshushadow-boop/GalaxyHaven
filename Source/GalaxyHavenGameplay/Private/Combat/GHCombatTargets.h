#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "GHCombatTargets.generated.h"

class IGHCombatTarget;

// 无物理碰撞体的对象也可参与判定。仅登记实现原生接口的对象，不持有它们的生命周期。
UCLASS()
class UGHCombatTargets final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    void Visit(TFunctionRef<void(AActor&, IGHCombatTarget&)> Callback);

private:
    FDelegateHandle Spawn;
    TArray<TWeakObjectPtr<AActor>> Actors;
    bool bVisiting = false;
    void Register(AActor* Actor);
};
