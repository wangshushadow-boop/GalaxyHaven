#pragma once

#include "Components/ActorComponent.h"
#include "GHRegionPresence.generated.h"

class AGameStateBase;
class UGHPlanetInstance;

enum class EGHRegionState : uint8 { Activated, Deactivated, Restored };

// 固定物件按世界包围盒订阅本星球。任一覆盖块仍在使用，物件就不离场。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHRegionPresence : public UActorComponent
{
    GENERATED_BODY()
public:
    DECLARE_DELEGATE_OneParam(FChanged, EGHRegionState);
    void Watch(const FBox& Bounds, FChanged OnChanged);
    bool IsPresent() const { return Active.Get(false); }
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class UGHPlanetInstance;
    void Bind(AGameStateBase* State, FBox Bounds);
    void Unbind();
    void Refresh();

    TWeakObjectPtr<UGHPlanetInstance> Planet;
    TArray<FIntVector, TInlineAllocator<8>> Keys;
    FChanged Changed;
    TOptional<bool> Active;
    bool bVisited = false;
};
