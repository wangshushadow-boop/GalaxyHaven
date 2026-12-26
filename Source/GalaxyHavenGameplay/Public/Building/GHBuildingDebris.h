#pragma once

#include "CoreMinimal.h"
#include "Building/GHHomeBuilding.h"
#include "GameFramework/Actor.h"
#include "GHBuildingDebris.generated.h"

class AGHHomeScene;

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDebrisMember
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Id = 0;

    UPROPERTY()
    uint8 Kind = 0;

    UPROPERTY()
    uint8 Rotation = 0;

    UPROPERTY()
    int32 HostId = 0;

    UPROPERTY()
    int32 LinkId = 0;

    UPROPERTY()
    TArray<int32> ExtraSupports;

    UPROPERTY()
    FGHPartSpec Spec;

    UPROPERTY() FQuat Twist = FQuat::Identity;
    UPROPERTY() FVector SubCm = FVector::ZeroVector;

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    // 钻损通过方材增量同步，和动态组初始数据会合后再生成残件几何。
    FGHDrillShape Drill;

    // 构件局部原点相对于整组刚体的姿态，组合碰撞和客户端模型共用。
    UPROPERTY()
    FTransform Relative;

    GH::Building::FPiece Piece() const;
};

// 联机测试按目标保留权威接触峰值，避免后续碰撞覆盖先前记录。
USTRUCT()
struct FGHImpactTrace
{
    GENERATED_BODY()

    UPROPERTY()
    int32 TargetId = 0;

    UPROPERTY()
    int32 Revision = 0;

    UPROPERTY()
    double Impulse = 0;

    UPROPERTY()
    double Threshold = 0;

    UPROPERTY()
    bool bQueued = false;
};

// 构件明细随建筑版本分页传输，刚体只需标识本次脱落的组。
USTRUCT()
struct FGHDebrisRelease
{
    GENERATED_BODY()

    UPROPERTY() int32 GroupId = 0;
    UPROPERTY() int32 MemberCount = 0;
    UPROPERTY() int32 TerrainRevision = 0;
};

// 成员在释放时冻结，此后整组仅复制一个根刚体的运动。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHBuildingDebris : public AActor
{
    GENERATED_BODY()
public:
    AGHBuildingDebris();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void OnRep_ReplicatedMovement() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    int32 GetGroupId() const { return Release.GroupId; }
    const TArray<FGHDebrisMember>& GetMembers() const { return Members; }
    bool IsActiveGroup() const { return bActive; }
#if WITH_DEV_AUTOMATION_TESTS
    const FGHImpactTrace* FindImpactForTest(int32 TargetId) const
    {
        return ImpactTraces.FindByPredicate([TargetId](const auto& Trace) { return Trace.TargetId == TargetId; });
    }
#endif

private:
    friend class AGHGalaxyGameState;
    friend class AGHHomeScene;
    void Prepare(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<int32> Indices);
    void Reconcile(AGHHomeScene& Scene);
    UFUNCTION()
    void OnRep_Release();

    UPROPERTY(ReplicatedUsing=OnRep_Release)
    FGHDebrisRelease Release;

    TArray<FGHDebrisMember> Members;

    friend class UGHBuildingBox;
    UPROPERTY(Replicated)
    TArray<FGHImpactTrace> ImpactTraces;

    UFUNCTION()
    void OnDebrisHit(UPrimitiveComponent* Body, AActor* OtherActor, UPrimitiveComponent* OtherBody,
        FVector NormalImpulse, const FHitResult& Hit);
    bool TrySplit(double ImpactSpeed, FVector LocalPoint);

    static constexpr float MovingHz = 12.f;
    static constexpr float SleepingHz = 1.f;
    double PendingSpeed = 0.;
    FVector PendingPoint = FVector::ZeroVector;
    bool bActive = false;
};
