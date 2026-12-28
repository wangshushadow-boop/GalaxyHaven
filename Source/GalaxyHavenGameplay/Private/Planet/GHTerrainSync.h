#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/GHMaterials.h"
#include "GHTerrainSync.generated.h"

class AGHHomeScene;
class UGHHomeState;

USTRUCT()
struct FGHTerrainSample
{
    GENERATED_BODY()

    UPROPERTY() FIntVector Point = FIntVector::ZeroValue;
    UPROPERTY() float Density = 0;
    UPROPERTY() uint8 FillMaterial = GH::Inventory::ResourceCount;
};

USTRUCT()
struct FGHTerrainPage
{
    GENERATED_BODY()

    UPROPERTY() int32 Base = INDEX_NONE;
    UPROPERTY() int32 Revision = INDEX_NONE;
    UPROPERTY() int32 Building = 0;
    UPROPERTY() int32 Offset = 0;
    UPROPERTY() int32 Total = 0;
    UPROPERTY() TArray<FGHTerrainSample> Samples;

    // 末页附上这批移除的树木和对应修订的岩块摘要。刚体姿态仍走 Actor 复制。
    UPROPERTY() TArray<int32> RemovedTrees;
    UPROPERTY() int32 RockCount = 0;
    UPROPERTY() uint32 RockHash = 0;
};

// 收齐地形后先暂存，所配对的建筑完整到达时在同一个游戏线程调用中提交。
namespace GH::Planet
{
    struct FTerrainInbox
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        int32 Building = INDEX_NONE;
        int32 Total = 0;
        TMap<FIntVector, float> Values;
        TMap<FIntVector, Inventory::EResource> Fills;
        TArray<int32> RemovedTrees;
        int32 RockCount = 0;
        uint32 RockHash = 0;

        bool Append(const FGHTerrainPage& Page, int32 Current);
    };
}

UCLASS()
class UGHTerrainSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHTerrainSync();
    void BeginSync(FSimpleDelegate Schedule);
    void StopSync();
    bool CanSend(const UGHHomeState& Home) const;
    void SendNext(int32 Building);
    void RequestSnapshot();
    bool Confirmed(int32 Revision) const;
    bool ReadyFor(const UGHHomeState& Home, int32 Terrain, int32 Building) const;
    bool InstallReceived(UGHHomeState& Home);
    bool CollisionReady(int32 Revision) const;

private:
    void Queue(const TSet<FIntVector>& Points, TConstArrayView<int32> RemovedTrees);
    void SendPage();

    UFUNCTION(Client, Reliable)
    void ClientSamples(uint32 Sequence, const FGHTerrainPage& Page);
    UFUNCTION(Server, Reliable)
    void ServerApplied(uint32 Sequence, int32 AppliedRevision, bool bRejected);
    UFUNCTION(Client, Reliable)
    void ClientSyncFailed();

    // 专服只冻结一笔在途数据。后续施工合并点坐标，发送时读取最终值。
    FSimpleDelegate OnPending;
    TWeakObjectPtr<AGHHomeScene> BoundScene;
    int32 QueuedRevision = INDEX_NONE;
    TSet<FIntVector> Pending;
    TArray<int32> PendingTrees, OutgoingTrees;
    TArray<FGHTerrainSample> Outgoing;
    int32 Offset = 0;
    int32 Sending = INDEX_NONE;
    int32 RequiredBuilding = INDEX_NONE;
    bool bRetried = false;
    bool bStopped = false;

    GH::Planet::FTerrainInbox Inbox;
    int32 Applied = INDEX_NONE;
    int32 RockCount = 0;
    uint32 RockHash = 0;
    uint32 PageSequence = 0;
};
