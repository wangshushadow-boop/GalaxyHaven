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
    uint8 Slot = 0;

    UPROPERTY()
    int32 Level = 0;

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

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    UPROPERTY()
    FIntPoint Offset = FIntPoint::ZeroValue;

    UPROPERTY()
    double FoundationDepth = 0;

    UPROPERTY()
    int32 WallId = 0;

    UPROPERTY()
    uint64 WallCover = 0;

    UPROPERTY()
    bool bStone = false;

    UPROPERTY()
    EGHWallSurface Surface = EGHWallSurface::Stone;

    UPROPERTY()
    int32 WallDefinitionId = 0;

    UPROPERTY()
    bool bLeftStairs = false;

    UPROPERTY()
    bool bDoorFrame = false;

    // 格表随建造版本分块传输。两条复制通道会合时，从已确认片段恢复。
    UPROPERTY(NotReplicated)
    TArray<uint8> Cells;
    TArray<FGHWallDamage> WallDamage;
    uint64 WallCoverCuts = 0;
    FGHDrillShape Drill;

    // 构件局部原点相对于整组刚体的姿态，组合碰撞和客户端模型共用。
    UPROPERTY()
    FTransform Relative;

    GH::Building::FPiece Piece() const;
};

// 联机测试按目标保留权威接触峰值，避免后续撞到地基时覆盖短墙记录。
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
    int32 GetGroupId() const { return Members.IsEmpty() ? 0 : Members[0].Id; }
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
    void OnRep_Members();

    UPROPERTY(ReplicatedUsing=OnRep_Members)
    TArray<FGHDebrisMember> Members;

    UPROPERTY(ReplicatedUsing=OnRep_Members)
    int32 ReleaseTerrainRevision = 0;

    friend class UGHBuildingBox;
    UPROPERTY(Replicated)
    TArray<FGHImpactTrace> ImpactTraces;

    bool bActive = false;
};
