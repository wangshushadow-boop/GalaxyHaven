#include "Building/GHBlueprintComponent.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Building/GHBlueprintLayout.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Players/GHPlayerSession.h"
#include "TimerManager.h"
#include "Building/GHBlueprintTransfer.h"
#include "Serialization/MemoryWriter.h"

using namespace GH::Building;

namespace
{
    constexpr float UploadSeconds = 10.f;
    constexpr int32 MaxCachedDesigns = 8;
    constexpr SIZE_T CacheBudget = 8 * 1024 * 1024;
}

UGHBlueprintComponent::UGHBlueprintComponent()
{
    SetIsReplicatedByDefault(true);
}

int32 UGHBlueprintComponent::Register(const FBlueprintDesign& Design)
{
    return UploadDesign(Design,{},0);
}

int32 UGHBlueprintComponent::RegisterRefit(const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId)
{
    if (Ids.IsEmpty() || !Ids.Contains(BaseId)) return 0;
    return UploadDesign(Design,Ids,BaseId);
}

int32 UGHBlueprintComponent::UploadDesign(const FBlueprintDesign& Design, const TArray<int32>& Ids,
    int32 BaseId)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    FPersonalDesign Candidate;
    FBlueprintDesign Layout;
    if (GetOwner()->HasAuthority() || !State || !State->Planet().Structures().IsReady() || Next == MAX_int32 ||
        !Design.FitsConstruction() || Ids.Num() > Construction::MaxPieces ||
        !EncodeBlueprint(Design,Candidate.Encoded,&Layout)) return 0;
    if (Next > Last) CancelUpload(Next);

    // 只匹配设计本身。现场版本和选区不能缓存，也不能凭 CRC 认定两个设计相同。
    const int32 Found = Designs.IndexOfByPredicate([&](const auto& Entry){ return Entry.Encoded == Candidate.Encoded; });
    if (Found != INDEX_NONE)
    {
        Waiting = MoveTemp(Designs[Found]);
        Designs.RemoveAt(Found,1,EAllowShrinking::No);
    }
    else
    {
        Candidate.Layout = MakeShared<Blueprint::FLayout>(MoveTemp(Layout));
        Waiting = MoveTemp(Candidate);
    }
    PendingRefit = {Ids,BaseId,State->Planet().Structures().Revision(),State->Planet().Revision()};
    Key.Invalidate();
    ++Next;
    StartUpload();
    return Next;
}

void UGHBlueprintComponent::StartUpload()
{
    const bool bCached = Waiting.Id.IsValid();
    if (bCached) Upload.Reset();
    else Upload = MoveTemp(Waiting.Encoded);
    FMemoryWriter Writer(Upload,false,true);
    if (bCached) Writer << Waiting.Id;
    // 普通命中只发送专服签发的标识。改造每次都随包提交本次选区及版本。
    int32 Count = PendingRefit.Ids.Num();
    if (!bCached || Count)
    {
        for (int32 Id : PendingRefit.Ids) Writer << Id;
        uint8 RefitMode = uint8(Count != 0);
        Writer << Count << PendingRefit.Base << PendingRefit.Revision << PendingRefit.Terrain << RefitMode;
    }
    UploadOffset = 0;
    UploadDigest = FCrc::MemCrc32(Upload.GetData(),Upload.Num());
    SendUploadWindow();
}

void UGHBlueprintComponent::SendUploadWindow()
{
    Deadline = FPlatformTime::Seconds()+UploadSeconds;
    const int32 End = FMath::Min(Upload.Num(),UploadOffset+Blueprint::WindowBytes);
    while (UploadOffset < End)
    {
        const int32 Count = FMath::Min(Blueprint::PageBytes,End-UploadOffset);
        ServerPart(Next,Upload.Num(),UploadDigest,UploadOffset,TArray<uint8>(Upload.GetData()+UploadOffset,Count));
        UploadOffset += Count;
    }
}

void UGHBlueprintComponent::ClientUploadProgress_Implementation(int32 Serial, int32 Offset)
{
    if (Serial != Next || Serial <= Last) return;
    if (!Offset && Waiting.Id.IsValid())
    {
        // 零偏移只用于缓存缺失。原序号补传一次，沿用最初的现场版本。
        Waiting.Id.Invalidate();
        StartUpload();
    }
    else if (Offset == UploadOffset && Offset < Upload.Num()) SendUploadWindow();
}

bool UGHBlueprintComponent::UploadActive(int32 Serial) const
{
    return Serial == Next && Serial > Last && FPlatformTime::Seconds() <= Deadline;
}

void UGHBlueprintComponent::CancelUpload(int32 Serial)
{
    if (Serial != Next || Serial <= Last || GetOwner()->HasAuthority()) return;
    ServerCancelUpload(Serial);
    Last = Serial;
    Status = EPlacement::Stale;
    Waiting = {};
    PendingRefit = {};
    Upload.Empty();
}

void UGHBlueprintComponent::ClearUpload()
{
    GetWorld()->GetTimerManager().ClearTimer(UploadTimeout);
    Upload.Empty();
    Size = 0;
    bRequestFull = false;
}

void UGHBlueprintComponent::ServerCancelUpload_Implementation(int32 Serial)
{
    if (Serial == Incoming) ClearUpload();
}

void UGHBlueprintComponent::ServerPart_Implementation(int32 Serial, int32 Total, uint32 Digest, int32 Offset,
    const TArray<uint8>& Bytes)
{
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (GetNetMode() != NM_DedicatedServer || !Session || !Session->IsBound()) return;
    if (!GH::Planet::CanBuild(*GetWorld()) || !GH::Home::Allowed(*GetOwner(), EGHHomeRight::Build))
        return ClientRegistered(Serial, uint8(EPlacement::Blocked), FGuid());
    const double Now = FPlatformTime::Seconds();
    if (Now-Window >= 1.) { Window = Now; Attempts = 0; }
    if (Offset == 0 && (Serial > Incoming || (Serial == Incoming && bRequestFull)))
    {
        Incoming = Serial;
        ClearUpload();
        Key.Invalidate();
        Size = Total;
        UploadDigest = Digest;
        Deadline = Now + UploadSeconds;
        ++Attempts;
    }
    if (Serial < Incoming || (Serial == Incoming && !Size)) return;
    if (Serial != Incoming || Serial <= 0 || Size != Total || UploadDigest != Digest ||
        Now > Deadline || Attempts > 8)
    {
        if (Serial == Incoming) ClearUpload();
        ClientRegistered(Serial,uint8(EPlacement::Limit),FGuid());
        return;
    }
    const int32 Before = Upload.Num();
    const auto Result = Blueprint::AppendPage(Upload, Blueprint::MaxUpload, Total, Digest, Offset, Bytes);
    if (Result == Blueprint::ETransfer::Invalid)
    {
        ClearUpload();
        ClientRegistered(Serial,uint8(EPlacement::Invalid),FGuid());
        return;
    }
    if (Result == Blueprint::ETransfer::Complete)
    {
        TArray<uint8> Payload = MoveTemp(Upload);
        ClearUpload();
        Accept(Serial,Payload);
        return;
    }
    // 只给前进的连续页续期。重复页不推进窗口，也不能无限占用上传缓冲。
    if (Upload.Num() == Before) return;
    Deadline = Now+UploadSeconds;
    GetWorld()->GetTimerManager().SetTimer(UploadTimeout, FTimerDelegate::CreateWeakLambda(this,[this,Serial]
    {
        if (Incoming != Serial || !Size) return;
        ClearUpload();
        ClientRegistered(Serial,uint8(EPlacement::Stale),FGuid());
    }), UploadSeconds, false);
    if (Upload.Num() % Blueprint::WindowBytes == 0) ClientUploadProgress(Serial,Upload.Num());
}

void UGHBlueprintComponent::ClientRegistered_Implementation(int32 Serial,uint8 Code,FGuid Id)
{
    if (Serial != Next || Serial <= Last) return;
    Last = Serial;
    Status = EPlacement(Code);
    if (Status == EPlacement::Ready)
    {
        if (!Waiting.Id.IsValid())
        {
            Upload.SetNum(Upload.Num()-Blueprint::FooterBytes-PendingRefit.Ids.Num()*int32(sizeof(int32)));
            Waiting.Encoded = MoveTemp(Upload);
        }
        PublishDesign(MoveTemp(Waiting),Id);
        Refit = MoveTemp(PendingRefit);
    }
    Upload.Empty();
    Waiting = {};
    PendingRefit = {};
}

void UGHBlueprintComponent::PublishDesign(FPersonalDesign&& Entry, FGuid Id)
{
    // 最近用过的设计排在末尾。单份超过预算时只保留当前设计，切换后立即释放。
    const auto Footprint = [](const FPersonalDesign& D)
    {
        return D.Encoded.GetAllocatedSize()+D.Layout->Bytes+D.Layout->SpatialBytes();
    };
    SIZE_T Used = Footprint(Entry);
    int32 First = Designs.Num();
    while (First > 0 && Designs.Num()-First+1 < MaxCachedDesigns)
    {
        const SIZE_T Bytes = Footprint(Designs[First-1]);
        if (Used+Bytes > CacheBudget) break;
        Used += Bytes;
        --First;
    }
    if (First) Designs.RemoveAt(0,First,EAllowShrinking::No);
    Used -= Entry.Layout->SpatialBytes();
    Entry.Layout->SpatialBudget = Used < CacheBudget ? CacheBudget-Used : 0;
    if (Entry.Layout->SpatialBytes() > Entry.Layout->SpatialBudget) Entry.Layout->Nearby.Reset();
    Entry.Id = Key = Id;
    Designs.Add(MoveTemp(Entry));
}
