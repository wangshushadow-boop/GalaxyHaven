#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Building/GHBlueprintTypes.h"
#include "GHBlueprintComponent.generated.h"

struct FGHActorIntent;
struct FGHStockPayment;
namespace GH::Building::Blueprint { struct FLayout; }

// 缓存归当前控制器。只有最近一次经专服确认的设计和现场选区可用于施工。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBlueprintComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHBlueprintComponent();
    int32 Register(const GH::Building::FBlueprintDesign& Design);
    // 仅登记改造草稿。确认前重查选中的原件、版本、支撑和库存。
    int32 RegisterRefit(const GH::Building::FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId);
    bool UploadActive(int32 Serial) const;
    void CancelUpload(int32 Serial);
    int32 Completed() const { return Last; }
    GH::Building::EPlacement Result() const { return Status; }
    FGuid Handle() const { return Key; }
    GH::Building::EPlacement Preview(FVector Eye, FVector Aim, int32 Turns, bool bMirror,
        GH::Building::FConstructionPlan& Out, FGHBuildRequest& Request,
        FGHDragRay Drag = {}, FGHGrip Grip = {},
        FQuat Twist = FQuat::Identity,
        EGHBuildPattern Pattern = EGHBuildPattern::Plane, int32 Layers = 1,
        int32 PreviousTarget = 0, FGHStockPayment* Payment = nullptr, const FQuat* Heading = nullptr) const;
    GH::Building::EPlacement Decide(const FGHActorIntent& Builder, const FGHBuildRequest& Request, int32& PieceId);
private:
    UFUNCTION(Server, Reliable)
    void ServerPart(int32 Serial, int32 Total, uint32 Digest, int32 Offset, const TArray<uint8>& Bytes);
    UFUNCTION(Client, Reliable)
    void ClientUploadProgress(int32 Serial, int32 Offset);
    UFUNCTION(Server, Reliable)
    void ServerCancelUpload(int32 Serial);
    UFUNCTION(Client, Reliable)
    void ClientRegistered(int32 Serial, uint8 Code, FGuid Id);
    struct FRefitSource
    {
        TArray<int32> Ids;
        int32 Base = 0;
        int32 Revision = 0;
        int32 Terrain = 0;
    };
    FRefitSource PendingRefit, Refit;
    int32 UploadDesign(const GH::Building::FBlueprintDesign& Design, const TArray<int32>& Ids,
        int32 BaseId);
    struct FPersonalDesign
    {
        FGuid Id;
        TSharedPtr<GH::Building::Blueprint::FLayout> Layout;
        TArray<uint8> Encoded; // 仅客户端保留，用于逐字节匹配和缓存失效后的补传。
    };
    void PublishDesign(FPersonalDesign&& Entry, FGuid Id);
    void StartUpload();
    void SendUploadWindow();
    void ClearUpload();
    void Accept(int32 Serial, const TArray<uint8>& Bytes);
    int32 Incoming = 0;
    int32 Size = 0;
    uint32 UploadDigest = 0;
    FTimerHandle UploadTimeout;
    int32 UploadOffset = 0;
    double Deadline = 0.;
    double Window = 0.;
    int32 Attempts = 0;
    TArray<uint8> Upload;
    bool bRequestFull = false;
    FPersonalDesign Waiting;
    TArray<FPersonalDesign> Designs;
    int32 Next = 0;
    int32 Last = 0;
    GH::Building::EPlacement Status = GH::Building::EPlacement::Invalid;
    FGuid Key;
};
