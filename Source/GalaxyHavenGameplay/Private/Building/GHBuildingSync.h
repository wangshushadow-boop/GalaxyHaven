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

// 每个玩家只有一个包在途。快照传完后从共享的最近版本中逐笔追平。
UCLASS()
class UGHBuildingSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBuildingSync();
    void BeginSync(UGHTerrainSync& Terrain, FSimpleDelegate WhenReady);
    virtual void TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
    void SendNext();
    void SendPage();
    void CheckScene();
    void TryLand();

    UFUNCTION(Client, Reliable)
    void ClientPage(uint32 InSequence, int32 Base, int32 Revision, const TArray<uint8>& Packet);

    UFUNCTION(Server, Reliable)
    void ServerAck(uint32 InSequence, int32 AppliedRevision, bool bRejected);

    UFUNCTION(Client, Reliable)
    void ClientSyncFailed(int32 InRevision);

    UFUNCTION(Server, Reliable)
    void ServerSceneReady(int32 Build, int32 Terrain);

    FSimpleDelegate OnCaughtUp;
    bool bFailed = false;
    TSharedPtr<const GH::Building::FBuildingBatch> Outgoing;
    GH::Building::FDelivery Delivery;
    int32 PacketIndex = 0;
    uint32 Sequence = 0;

    GH::Building::FInbox Inbox;
    int32 ConfirmedBuild = INDEX_NONE;
    int32 ConfirmedTerrain = INDEX_NONE;
};
