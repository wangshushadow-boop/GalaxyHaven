#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Building/GHBuildingState.h"
#include "Planet/GHTerrainSync.h"
#include "GHBuildingSync.generated.h"

class AGHHomeScene;

struct FGHBuildingPage
{
    int32 Base = INDEX_NONE;
    int32 Revision = 0;
    int32 Offset = 0;
    int32 Total = 0;

    // 长路径、接点表独占连续多页。Offset 指向尚未收齐的构件。
    int32 WordOffset = 0;
    int32 WordTotal = 0;

    // 同一件可跨页，逐页核对本页接面、姿态、路径和断口字段。
    uint32 ContactCRC = 0;

    // 长记录每片携带整件断面摘要，防止不同断口的首尾片被拼接。
    uint32 FaceCRC = 0;

    TArray<FGHPlacedPart> Records;
};

namespace GH::Building
{
    constexpr int32 PageSize = 64;
    constexpr int32 PageWords = 2048;
    // 按成员和可变字段预算分页，构造分片后恢复原始字表。
    void FillBuildingPage(FGHBuildingPage& Page, TArrayView<FGHPlacedPart> Outgoing,
        int32 Limit, int32& Offset, int32& WordOffset);
    // 历史越窗后不再引用旧件的字段。
    int32 NextBase(int32 Confirmed, int32 Latest, int32 Capacity);
    enum class EPage { More, Complete, Invalid };
    struct FInbox
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        int32 Total = 0;
        TArray<FGHPlacedPart> Records;
        TArray<int32> Path, Supports, Broken;
        TArray<FGHBrokenFace> Faces;
        int32 PartId = 0;
        int32 WordTotal = 0;
        uint32 ContactStamp = 0;
        uint32 FaceCRC = 0;
        TOptional<uint32> CoverageCRC;

        EPage Append(const FGHBuildingPage& Page);
    };

    // 收到一页不代表已安装整版。连接按回执确认，只有装入新版才重新核对碰撞。
    enum class EReceive { Waiting, Rejected, Ignored, Applied };
    struct FPageResult
    {
        EReceive Status;
        int32 AppliedRevision;
    };

#if WITH_DEV_AUTOMATION_TESTS
    void TraceBuildingState(TConstArrayView<FGHPlacedPart> Parts, int32 Revision);
#endif

    enum class EAck { More, Complete, Snapshot, Failed };
    struct FDelivery
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        bool bRetriedSnapshot = false;

        EAck Confirm(int32 AppliedRevision, bool bMore, bool bRejected);
    };
}

// 一条连接同时只传一批。世界修订、覆盖代次及刚体清单与分页一起冻结。
UCLASS()
class UGHBuildingSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBuildingSync();
    DECLARE_DELEGATE_OneParam(FOnInitialPage, uint32);
    FOnInitialPage OnInitialPage;
    void BeginSync();
    void StopSync();
    virtual void TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick) override;

    bool Ready() const { return bReady && !bStopped; }
    uint32 ReadyBatch() const { return Ready() ? Installed : 0; }
    int32 BuildingRevision() const { return AcceptedBuilding; }
    int32 TerrainRevision() const { return AcceptedTerrain; }
    const TSet<int32>& ConfirmedGroups() const { return Active.Groups; }
    const TArray<uint32>& ConfirmedRocks() const { return Active.Rocks; }
    const TSet<FIntVector>& ConfirmedKeys() const { return Active.Keys; }
    bool Covers(FIntVector Key) const { return Active.Keys.Contains(Key); }
    bool Covers(const FBox& Bounds, double MarginCm = 0.) const;
    bool WantsDebris(int32 Id) const;
    bool WantsRock(uint32 Hash) const;

    // 预览只提交射线。远端目标必须由专服重新命中，组合范围由复算的方案决定。
    bool AimAt(FVector Eye, FVector Direction, FVector Hit);
    bool RequireTarget(const FBox& Bounds);
    bool CanEdit(int32 Terrain, int32 Building, uint32 CoverageGeneration) const;
    uint32 Generation() const { return Ready() ? Active.Generation : 0; }
#if WITH_DEV_AUTOMATION_TESTS
    friend class FGHHomeSceneTest;
    bool InFlight() const { return Outgoing.IsValid(); }
#endif

private:
    void SendNext();
    void SendPage();
    void CheckScene();

    UFUNCTION(Server, Unreliable)
    void ServerAim(FVector Eye, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Client, Reliable)
    void ClientPage(uint32 InSequence, bool bFirst, bool bLast, const FGHTerrainPage& Terrain,
        int32 BuildingBase, const TArray<uint8>& Packet);
    UFUNCTION(Server, Reliable)
    void ServerAck(uint32 InSequence, int32 AppliedRevision, bool bRejected);
    UFUNCTION(Server, Reliable)
    void ServerReady(uint32 Batch);

    bool bStopped = false;
    bool bReady = false;
    uint32 Sequence = 0;
    uint32 Installed = 0;
    TWeakObjectPtr<AGHHomeScene> BoundScene;
    GH::Planet::FCoverage Active;
    double NextAim = 0.;

    // 专服只在整批确认后推进下一次差量的基线。
    GH::Planet::FCoverage Target;
    TSet<int32> Known;
    int32 AcceptedTerrain = INDEX_NONE;
    int32 AcceptedBuilding = INDEX_NONE;
    GH::Building::FDelivery Delivery;
    TSharedPtr<const GH::Building::FBuildingBatch> Outgoing;
    FGHTerrainPage Ground;
    int32 Offset = 0;
    int32 PacketIndex = 0;
    TMap<FIntVector, double> Targets;

    // 客户端保留上一次回执。重复页不再触发安装。
    int32 Acknowledged = INDEX_NONE;
    bool bRejectedPage = false;
    GH::Planet::FTerrainInbox TerrainInbox;
    GH::Building::FInbox Inbox;
};
