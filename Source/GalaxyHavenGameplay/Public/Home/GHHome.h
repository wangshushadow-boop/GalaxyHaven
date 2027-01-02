#pragma once

#include "Action/GHActorIntent.h"
#include "Components/ActorComponent.h"
#include "GHHome.generated.h"

UENUM()
enum class EGHHomeAccess : uint8 { None, Visitor, Builder };
UENUM()
enum class EGHHomeAction : uint8 { Rent, Buy, Renew, Release, Invite, Collaborate, Revoke, Recover };
enum class EGHHomeRight : uint8 { Visit, Build, Dismantle, Manage };

// 只把与本角色有关的权限和报价复制给本人。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHHomeView
{
    GENERATED_BODY()
    UPROPERTY() FString Id;
    UPROPERTY() FString TemplateId;
    UPROPERTY() FString Gate;
    UPROPERTY() FString Peer;
    UPROPERTY() FString Manifest;
    UPROPERTY() int64 Revision = 0;
    UPROPERTY() int64 Until = 0;
    UPROPERTY() int32 Rent = 0;
    UPROPERTY() int32 Price = 0;
    UPROPERTY() int32 Days = 0;
    UPROPERTY() EGHHomeAccess Access = EGHHomeAccess::None;
    UPROPERTY() bool bOwner = false;
    UPROPERTY() bool bExpired = false;
    UPROPERTY() bool bFrozen = false;
    UPROPERTY() bool bSealPending = false;
    UPROPERTY() bool bFree = true;
    UPROPERTY() bool bCanVisit = false;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHHomeComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHHomeComponent();
    UPROPERTY(ReplicatedUsing=OnRep_Homes) TArray<FGHHomeView> Homes;
    FSimpleMulticastDelegate OnHomesChanged;
    bool IsWaiting() const;
    FText Status() const;
    const FGHHomeView* Find(const FString& Id) const;
    void Request(const FGHActorIntent& Actor, const FString& Id, EGHHomeAction Action, const FString& TemplateId);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    void Refresh();
private:
    friend class FGHFarmAuthorityTest;
    FGHActorIntent Requester;
    FText Feedback;
    FText LastHomeReceipt;
    int32 LastRequest = 0;
    double Deadline = 0.;
    bool bHomePending = false;
    int32 BeginRequest(const FGHActorIntent& Actor);
    UFUNCTION()
    void OnRep_Homes() { OnHomesChanged.Broadcast(); }
    FText Resolve(const FGHActorAuthority& Authority, const FString& Id, EGHHomeAction Action,
        const FString& TemplateId, int64 Revision, int32 Journal);
    UFUNCTION(Server, Reliable)
    void ServerRequest(const FGHActorIntent& Actor, int32 Serial, const FString& Id, EGHHomeAction Action,
        const FString& TemplateId, int64 Revision, int32 Journal);
    UFUNCTION(Client, Reliable)
    void ClientResult(const FGHActorIntent& Actor, int32 Serial, const FText& Result);
};

namespace GH::Home
{
    GALAXYHAVENGAMEPLAY_API AGHPlanetCharacter* AuthorizedPlayer(const FGHActorAuthority& Author, EGHHomeRight Right);
    // 同一次同步结算可传入已采样的专服时间。跨帧或开星后必须重新核验。
    GALAXYHAVENGAMEPLAY_API bool Allowed(const AActor& Actor, EGHHomeRight Right, TOptional<int64> At = {});
}
