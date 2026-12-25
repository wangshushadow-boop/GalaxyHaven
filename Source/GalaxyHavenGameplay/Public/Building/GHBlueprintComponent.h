#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Building/GHBlueprintTypes.h"
#include "GHBlueprintComponent.generated.h"

// 私人设计与原址随控制器，公共世界状态仍只走建筑分页。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBlueprintComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBlueprintComponent();
    // 返回请求号，0 表示未提交。带现场成员时同时申请原址记录。
    int32 Register(const GH::Building::FBlueprintDesign& Design, const TArray<int32>& Ids = {}, int32 BaseId = 0,
        bool bRecordSite = true);
    // 仅登记改造草稿。确认前重查选中的原件、版本、支撑和库存。
    int32 RegisterRefit(const GH::Building::FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId);
    bool UploadActive(int32 Serial) const;
    void CancelUpload(int32 Serial);
    bool SiteTransferActive() const;
    int32 Completed() const { return Last; }
    GH::Building::EPlacement Result() const { return Status; }
    FGuid Handle() const { return Key; }
    const TArray<GH::Building::FBuildSite>& Sites() const { return Records; }
    void Forget(FGuid SiteId);
    FGuid LastSite;

    GH::Building::EPlacement PrepareRemount(const GH::Building::FConstructionPlan& Plan,
        TArray<GH::Building::FSiteUpdate>& Updates) const;
    void PublishRemount(TArray<GH::Building::FSiteUpdate>& Updates);

    // SiteId 为空时预览登记的设计，否则预览该原址，使用 SubmitBuild 确认。
    GH::Building::EPlacement Preview(FVector Eye, FVector Aim, int32 Turns, bool bMirror, bool bFree, int32 Lift,
        FGuid SiteId, GH::Building::FConstructionPlan& Out, FGHBuildRequest& Request,
        FVector EndAim = FVector::ZeroVector) const;
    GH::Building::EPlacement Decide(const FGHBuildRequest& Request, int32& PieceId);
private:
    UFUNCTION(Server, Reliable)
    void ServerPart(int32 Serial, int32 Total, uint32 Digest, int32 Offset, const TArray<uint8>& Bytes);
    UFUNCTION(Client, Reliable)
    void ClientUploadProgress(int32 Serial, int32 Offset);
    UFUNCTION(Server, Reliable)
    void ServerCancelUpload(int32 Serial);
    UFUNCTION(Client, Reliable)
    void ClientRegistered(int32 Serial, uint8 Code, FGuid Id);
    UFUNCTION(Client, Reliable)
    void ClientSite(FGuid Id, int32 Revision, int32 Total, uint32 Digest, int32 Offset, const TArray<uint8>& Bytes);
    UFUNCTION(Server, Reliable)
    void ServerSiteProgress(FGuid Id, int32 Revision, int32 Offset);
    UFUNCTION(Server, Reliable)
    void ServerForget(FGuid Id);

    struct FRefitSource
    {
        TArray<int32> Ids;
        int32 Base = 0;
        int32 Revision = 0;
        int32 Terrain = 0;
    };
    FRefitSource PendingRefit, Refit;
    int32 UploadDesign(const GH::Building::FBlueprintDesign& Design, const TArray<int32>& Ids,
        int32 BaseId, bool bRecordSite, bool bRefit);
    void SendUploadWindow();
    void ClearUpload();
    void SendSiteWindow();
    void FinishSite();
    void SaveSite(GH::Building::FBuildSite Site, const TArray<uint8>& Bytes);
    void Accept(int32 Serial, const TArray<uint8>& Bytes);
    static constexpr int32 MaxSites = 16;
    int32 Incoming = 0;
    int32 Size = 0;
    uint32 UploadDigest = 0;
    bool bWaitingRecord = false;
    bool bRecord = false;
    FTimerHandle UploadTimeout;
    FTimerHandle SiteTimeout;
    // 两端各自只持有一份上传和一份下载缓冲。等候下发的原址仅记录身份，轮到时取最新修订。
    int32 UploadOffset = 0;
    int32 SiteOffset = 0;
    TArray<FGuid> WaitingSites;
    FGuid ReceivingSite;
    int32 ReceivingRevision = 0;
    int32 ReceivingSize = 0;
    uint32 ReceivingDigest = 0;
    TArray<uint8> Download;
    double SiteDeadline = 0.;
    double Deadline = 0.;
    double Window = 0.;
    int32 Attempts = 0;
    TArray<uint8> Upload;
    GH::Building::FBlueprintDesign Waiting;
    int32 Next = 0;
    int32 Last = 0;
    GH::Building::EPlacement Status = GH::Building::EPlacement::Invalid;
    FGuid Key;
    GH::Building::FBlueprintDesign Current;
    TArray<GH::Building::FBuildSite> Records;
};
