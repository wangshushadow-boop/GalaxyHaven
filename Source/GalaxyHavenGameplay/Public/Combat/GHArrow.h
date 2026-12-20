#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GHArrow.generated.h"

class AGHPlanetCharacter;
class AGHBeast;

namespace GH::Archery
{
    // 在整条线段上取第一个有效接触点。客户端用于校正肩后视差，专服独立逐段结算。
    GALAXYHAVENGAMEPLAY_API AGHBeast* Trace(const AGHPlanetCharacter& Shooter, FVector Start,
        FVector Direction, double Length, double Radius, double& Distance, FHitResult* Surface = nullptr);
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
    friend class UGHEquipmentComponent;
    UPROPERTY(Replicated) FVector_NetQuantize10 Origin = FVector::ZeroVector;
    UPROPERTY(Replicated) FVector_NetQuantizeNormal Direction = FVector::ForwardVector;
    UPROPERTY(Replicated) float Speed = 0;
    UPROPERTY(Replicated) float Range = 0;
    UPROPERTY(Replicated) double Fired = 0.;
    UPROPERTY(ReplicatedUsing=OnRep_Stop) float StopAt = -1.f;
    UFUNCTION() void OnRep_Stop();

    int32 ShotId = 0;
    int32 ShooterLife = 0;
    int32 Power = 0;
    bool bFullDraw = false;
    float Radius = 0;
    float StaySeconds = 0;
    float Travel = 0;
};
