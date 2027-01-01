#pragma once

#include "Components/ActorComponent.h"
#include "Building/GHWinch.h"
#include "GHWinchComponent.generated.h"

class AGHGalaxyGameState;
struct FGHBuildRequest;
namespace GH::Building { struct FImpact; }

// 绞盘随角色复制挂点和收绳状态，家园场景在物理步统一处理拉力和撞击。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHWinchComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHWinchComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    const FGHWinchState& State() const { return Winch; }
    int32 GetPoints(FVector& A, FVector& B) const;
    GH::Building::EPlacement Preview(FVector Eye, FVector Aim, FGHBuildRequest& Request,
        FGHWinchPoint* Point = nullptr, double* Length = nullptr, bool bCommit = false) const;
    void Release(const TCHAR* Reason);

private:
    friend class FGHBuildAuthority;
    friend class AGHHomeScene;
    void Attach(AGHGalaxyGameState& WorldState, const FGHWinchPoint& Point, double Length);
    void ToggleReel() { Winch.bReeling = !Winch.bReeling; Publish(); }
    void RefreshAnchors(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<int32> Changed,
        const TMap<int32,int32>* FragmentSources);
    bool Step(const AGHGalaxyGameState& WorldState, double Seconds, int32 Budget, TArray<GH::Building::FImpact>& Batch);
    void Publish();
    UPROPERTY(Replicated)
    FGHWinchState Winch;
    double CableLength = 0;
};
