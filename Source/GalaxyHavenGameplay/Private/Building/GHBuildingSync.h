#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GHBuildingSync.generated.h"

USTRUCT()
struct FGHBuildingPage
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    int32 Base = INDEX_NONE;

    UPROPERTY()
    int32 Revision = 0;

    UPROPERTY()
    int32 Offset = 0;

    UPROPERTY()
    int32 Total = 0;

    UPROPERTY()
    TArray<FGHPlacedPart> Records;
};

namespace GH::Building
{
    constexpr int32 PageSize = 64;
    // 客户端每次确认后只接下一笔，超出历史范围时重新固定快照基线。
    int32 NextBase(int32 Confirmed, int32 Latest, int32 Capacity);
    enum class EPage { More, Complete, Invalid };
    struct FInbox
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        int32 Total = 0;
        TArray<FGHPlacedPart> Records;

        EPage Append(const FGHBuildingPage& Page);
    };

    enum class EAck { More, Complete, Snapshot, Failed };
    struct FDelivery
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        bool bRetriedSnapshot = false;

        EAck Confirm(int32 AppliedRevision, bool bMore, bool bRejected);
    };
}

// 每个玩家只有一页在途。先冻结快照，传完后从共享的最近版本中逐笔追平。
UCLASS()
class UGHBuildingSync : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBuildingSync();
    void BeginSync(FSimpleDelegate WhenReady);
    virtual void TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
    void SendNext();
    void SendPage();
    void CheckScene();

    UFUNCTION(Client, Reliable)
    void ClientPage(const FGHBuildingPage& Page);

    UFUNCTION(Server, Reliable)
    void ServerAck(uint32 InSequence, int32 AppliedRevision, bool bRejected);

    UFUNCTION(Client, Reliable)
    void ClientSyncFailed(int32 InRevision);

    UFUNCTION(Server, Reliable)
    void ServerSceneReady(int32 Build, int32 Terrain);

    FSimpleDelegate OnCaughtUp;
    TArray<FGHPlacedPart> Outgoing;
    GH::Building::FDelivery Delivery;
    int32 Offset = 0;
    uint32 Sequence = 0;
    bool bSending = false;

    GH::Building::FInbox Inbox;
    int32 ConfirmedBuild = INDEX_NONE;
    int32 ConfirmedTerrain = INDEX_NONE;
};
