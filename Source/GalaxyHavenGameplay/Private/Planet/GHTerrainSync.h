#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/GHMaterials.h"
#include "GHTerrainSync.generated.h"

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
    UPROPERTY() int32 Offset = 0;
    UPROPERTY() int32 Total = 0;
    UPROPERTY() TArray<FGHTerrainSample> Samples;

    // 末页附上这批移除的树木和对应修订的岩块摘要。刚体姿态仍走 Actor 复制。
    UPROPERTY() TArray<int32> RemovedTrees;
    UPROPERTY() int32 RockCount = 0;
    UPROPERTY() uint32 RockHash = 0;
};

// 收齐同一版本的全部采样后才替换碰撞。缺页或基线不符时丢弃暂存并请求当前快照。
namespace GH::Planet
{
    struct FTerrainInbox
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        int32 Total = 0;
        TMap<FIntVector, float> Values;
        TMap<FIntVector, Inventory::EResource> Fills;

        bool Append(const FGHTerrainPage& Page, int32 Current);
    };
}

UCLASS()
class UGHTerrainSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHTerrainSync();
    void BeginSync(FSimpleDelegate WhenCurrent);
    bool Confirmed(int32 Revision) const;
    bool CollisionReady(int32 Revision) const;

private:
    void Queue(const TSet<FIntVector>& Points, TConstArrayView<int32> RemovedTrees);
    void SendNext();
    void SendPage();

    UFUNCTION(Client, Reliable)
    void ClientSamples(uint32 Sequence, const FGHTerrainPage& Page);
    UFUNCTION(Server, Reliable)
    void ServerApplied(uint32 Sequence, int32 AppliedRevision, bool bRejected);
    UFUNCTION(Client, Reliable)
    void ClientSyncFailed();

    // 专服只冻结一笔在途数据。后续施工合并点坐标，发送时读取最终值。
    FSimpleDelegate OnCurrent;
    TSet<FIntVector> Pending;
    TArray<int32> PendingTrees, OutgoingTrees;
    TArray<FGHTerrainSample> Outgoing;
    int32 Offset = 0;
    int32 Sending = INDEX_NONE;
    bool bRetried = false;

    GH::Planet::FTerrainInbox Inbox;
    int32 Applied = INDEX_NONE;
    int32 RockCount = 0;
    uint32 RockHash = 0;
    uint32 PageSequence = 0;
};
