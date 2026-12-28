#pragma once

#include "CoreMinimal.h"
#include "Combat/GHArrowEffect.h"
#include "Combat/GHTrainingRules.h"
#include "GameFramework/Actor.h"
#include "GHArrow.generated.h"

class AGHPlanetCharacter;
class AGHBeast;

namespace GH::Archery
{
    // 结算弹药和推进箭体前，确认射线及目标球心可能经过的区域。
    bool EnsureShot(const UWorld& World, FVector Start, FVector Direction, double Length, double Radius);
    // 瞄准预览按当前营地目标查询，不提交伤害。
    GALAXYHAVENGAMEPLAY_API AGHBeast* Trace(const AGHPlanetCharacter& Shooter, FVector Start,
        FVector Direction, double Length, double Radius, double& Distance);
    // 专服实际射击先结算更早的燃烧和毒伤。回调后由调用方复核本次射击仍有效。
    GALAXYHAVENGAMEPLAY_API AGHBeast* TraceShot(FGHArrowSource Source, const FGHTrainingEncounter& Training, FVector Start,
        FVector Direction, double Length, double Radius, double& Distance, FHitResult& Surface);
}

// 专服推进直线箭，客户端从初始快照外推。命中或到达射程后仅复制终点，不逐帧传坐标。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHArrow : public AActor
{
    GENERATED_BODY()
public:
    AGHArrow();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHArrow&);
    static FOnAppeared Appeared;
    bool Stopped() const { return StopAt >= 0.f; }
    float Distance() const { return Travel; }

private:
    friend class UGHRangedComponent;
    UPROPERTY(Replicated) FVector_NetQuantize10 Origin = FVector::ZeroVector;
    UPROPERTY(Replicated) FVector_NetQuantizeNormal Direction = FVector::ForwardVector;
    UPROPERTY(Replicated) float Speed = 0;
    UPROPERTY(Replicated) float Range = 0;
    UPROPERTY(Replicated) double Fired = 0.;
    UPROPERTY(ReplicatedUsing=OnRep_Stop) float StopAt = -1.f;
    UFUNCTION() void OnRep_Stop();

    int32 ShotId = 0;
    FGHArrowSource Source;
    FGHTrainingEncounter Training;
    FGHArrowEffect Effect;
    int32 Power = 0;
    bool bFullDraw = false;
    bool bTracing = false;
    float Radius = 0;
    float StaySeconds = 0;
    float Travel = 0;
};
