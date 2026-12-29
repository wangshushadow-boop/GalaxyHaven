#pragma once

#include "CoreMinimal.h"
#include "Building/GHHomeBuilding.h"
#include "GameFramework/Actor.h"
#include "Planet/GHContactMotion.h"
#include "GHBuildingDebris.generated.h"

class AGHHomeScene;
namespace GH::Building { struct FImpact; }

// 本地快照不引用会扩容的构件数组。钻损随建筑增量更新，姿态相对组刚体保持不变。
struct FGHDebrisMember : GH::Building::FPartGeometry
{
    int32 Id = 0;
    FTransform Relative;
};

// 构件明细随建筑版本分页传输，刚体只需标识本次脱落的组。
USTRUCT()
struct FGHDebrisRelease
{
    GENERATED_BODY()

    UPROPERTY() int32 GroupId = 0;
    UPROPERTY() int32 MemberCount = 0;
    UPROPERTY() int32 LastMemberId = 0;
    UPROPERTY() int32 BuildRevision = 0;
    UPROPERTY() int32 TerrainRevision = 0;
    UPROPERTY() bool bFromFire = false;
};

// 成员在释放时冻结，此后整组仅复制一个根刚体的运动。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHBuildingDebris : public AActor
{
    GENERATED_BODY()
public:
    AGHBuildingDebris();
    virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void OnRep_ReplicatedMovement() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    int32 GetGroupId() const { return Release.GroupId; }
    const TArray<FGHDebrisMember>& GetMembers() const { return Members; }
    bool IsActiveGroup() const { return bActive; }
    bool IsWaitingForTerrain() const { return Motion.Held.IsSet(); }
    bool FromFire() const { return Release.bFromFire; }

private:
    friend class UGHBuildingState;
    friend class AGHHomeScene;
    void Prepare(const GH::Building::FPiece& Root, int32 Count, bool bFromFire);
    void InheritMotion(FVector Center, FVector Velocity, FVector Spin);
    void ApplyReleaseImpulse(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<GH::Building::FImpact> Impacts,
        const FVector* BlastCenter);
    void Reconcile(AGHHomeScene& Scene);
    void Deactivate(AGHHomeScene& Scene);
    UFUNCTION()
    void OnRep_Release();

    UPROPERTY(ReplicatedUsing=OnRep_Release)
    FGHDebrisRelease Release;

    TArray<FGHDebrisMember> Members;
    GH::Planet::FContactMotion Motion;

    UFUNCTION()
    void OnDebrisHit(UPrimitiveComponent* Body, AActor* OtherActor, UPrimitiveComponent* OtherBody,
        FVector NormalImpulse, const FHitResult& Hit);

    static constexpr float MovingHz = 12.f;
    static constexpr float SleepingHz = 1.f;
    double PendingSpeed = 0.;
    FVector PendingPoint = FVector::ZeroVector;
    bool bActive = false;
};
