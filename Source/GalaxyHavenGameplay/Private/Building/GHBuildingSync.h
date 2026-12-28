#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Building/GHBuildingState.h"
#include "GHBuildingSync.generated.h"

class UGHTerrainSync;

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
    // 客户端每次确认后只接下一笔，超出历史范围时重新固定快照基线。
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

// 每个连接只冻结一批数据。先确认本批地形，再发建筑，期间产生的改动留给下一批。
UCLASS()
class UGHBuildingSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBuildingSync();
    void BeginSync(UGHTerrainSync& Terrain);
    void StopSync();
    // 专服确认末页已回执。区域碰撞与最终落地由玩家控制器另行核对。
    bool Confirmed(int32 Building, int32 Terrain) const;
    virtual void TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
    void SendNext();
    void SendPage();
    void CheckScene();

    UFUNCTION(Client, Reliable)
    void ClientPage(uint32 InSequence, int32 TerrainRevision, int32 Base, int32 Revision, const TArray<uint8>& Packet);

    UFUNCTION(Server, Reliable)
    void ServerAck(uint32 InSequence, int32 AppliedRevision, bool bRejected);

    UFUNCTION(Client, Reliable)
    void ClientSyncFailed(int32 InRevision);

    bool bStopped = false;
    TWeakObjectPtr<UGHTerrainSync> TerrainSync;
    TWeakObjectPtr<UGHBuildingState> BoundStructures;
    int32 RequiredTerrain = INDEX_NONE;
    int32 AcceptedTerrain = INDEX_NONE;
    int32 AcceptedBuilding = INDEX_NONE;
    TSharedPtr<const GH::Building::FBuildingBatch> Outgoing;
    GH::Building::FDelivery Delivery;
    int32 PacketIndex = 0;
    uint32 Sequence = 0;

    GH::Building::FInbox Inbox;
};
