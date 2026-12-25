#include "Building/GHBlueprintComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "Building/GHBlueprintTransfer.h"
#include "Serialization/MemoryWriter.h"

using namespace GH::Building;

namespace
{
    constexpr float UploadSeconds = 10.f;

    // 列表按登记顺序排列。同版本再次采集置顶，补建升版保留原顺序。
    void StoreSite(TArray<FBuildSite>& Records, FBuildSite Site)
    {
        const int32 Index = Records.IndexOfByPredicate([&](const FBuildSite& R){ return R.Id == Site.Id; });
        if (Index != INDEX_NONE)
        {
            if (Records[Index].Revision > Site.Revision) return;
            if (Records[Index].Revision < Site.Revision)
            {
                Records[Index] = MoveTemp(Site);
                return;
            }
            Records.RemoveAt(Index);
        }
        Records.Add(MoveTemp(Site));
    }

}

UGHBlueprintComponent::UGHBlueprintComponent()
{
    SetIsReplicatedByDefault(true);
}

int32 UGHBlueprintComponent::Register(const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId, bool bRecordSite)
{
    return UploadDesign(Design,Ids,BaseId,bRecordSite,false);
}

int32 UGHBlueprintComponent::RegisterRefit(const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId)
{
    if (Ids.IsEmpty() || !Ids.Contains(BaseId)) return 0;
    return UploadDesign(Design,Ids,BaseId,false,true);
}

int32 UGHBlueprintComponent::UploadDesign(const FBlueprintDesign& Design, const TArray<int32>& Ids,
    int32 BaseId, bool bRecordSite, bool bRefit)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    TArray<uint8> Bytes;
    if (GetOwner()->HasAuthority() || !State || !State->IsBuildingReady() || Next == MAX_int32 ||
        Ids.Num() > MaxDesignParts || (Ids.IsEmpty() != (BaseId == 0)) || (!bRefit && !Ids.IsEmpty() && Ids.Num() != Design.Parts.Num()) ||
        !EncodeBlueprint(Design,Bytes)) return 0;

    if (!bRefit && Design.Parts.Num() > Construction::MaxPieces) bRecordSite = true;

    // 尾部附带现场选择。没有选择时仅登记本机设计，不会获得原址权限。
    FMemoryWriter Writer(Bytes,false,true);
    int32 Revision = State->GetBuildRevision();
    int32 Terrain = State->GetTerrainRevision();
    for (int32 Id : Ids) Writer << Id;
    int32 Count = Ids.Num();
    uint8 Record = bRefit ? 2 : uint8(bRecordSite);
    Writer << Count << BaseId << Revision << Terrain << Record;
    if (Writer.IsError() || Bytes.Num() > Blueprint::MaxUpload) return 0;
    if (Next > Last) CancelUpload(Next);
    Upload = MoveTemp(Bytes);
    UploadOffset = 0;
    UploadDigest = FCrc::MemCrc32(Upload.GetData(),Upload.Num());
    ++Next;
    PendingRefit = bRefit ? FRefitSource{Ids,BaseId,Revision,Terrain} : FRefitSource{};
    bWaitingRecord = bRecordSite;
    Waiting = Design;
    Key.Invalidate();
    SendUploadWindow();
    return Next;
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
    if (Serial == Next && Serial > Last && Offset == UploadOffset && Offset < Upload.Num())
        SendUploadWindow();
}

bool UGHBlueprintComponent::UploadActive(int32 Serial) const
{
    return Serial == Next && Serial > Last && FPlatformTime::Seconds() <= Deadline;
}

bool UGHBlueprintComponent::SiteTransferActive() const
{
    return !Download.IsEmpty() && FPlatformTime::Seconds() <= SiteDeadline;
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
}

void UGHBlueprintComponent::ServerCancelUpload_Implementation(int32 Serial)
{
    if (Serial == Incoming) ClearUpload();
}

void UGHBlueprintComponent::ServerPart_Implementation(int32 Serial, int32 Total, uint32 Digest, int32 Offset,
    const TArray<uint8>& Bytes)
{
    if (GetNetMode() != NM_DedicatedServer) return;
    const double Now = FPlatformTime::Seconds();
    if (Now-Window >= 1.) { Window = Now; Attempts = 0; }
    if (Offset == 0 && Serial > Incoming)
    {
        Incoming = Serial;
        ClearUpload();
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
    Upload.Empty();
    Status = EPlacement(Code);
    Key = Id;
    if (Status == EPlacement::Ready)
    {
        Current = MoveTemp(Waiting);
        Refit = MoveTemp(PendingRefit);
        bRecord = bWaitingRecord;
    }
    Waiting = {};
    PendingRefit = {};
}

void UGHBlueprintComponent::SaveSite(FBuildSite Site, const TArray<uint8>& Bytes)
{
    LastSite = Site.Id;
    if (Download.IsEmpty())
    {
        Download = Bytes;
        ReceivingSite = Site.Id;
        ReceivingRevision = Site.Revision;
        SendSiteWindow();
    }
    else WaitingSites.AddUnique(Site.Id);
    StoreSite(Records,MoveTemp(Site));
}

void UGHBlueprintComponent::SendSiteWindow()
{
    if (!SiteOffset) ReceivingDigest = FCrc::MemCrc32(Download.GetData(),Download.Num());
    const int32 End = FMath::Min(Download.Num(),SiteOffset+Blueprint::WindowBytes);
    while (SiteOffset < End)
    {
        const int32 Count = FMath::Min(Blueprint::PageBytes,End-SiteOffset);
        ClientSite(ReceivingSite,ReceivingRevision,Download.Num(),ReceivingDigest,SiteOffset,
            TArray<uint8>(Download.GetData()+SiteOffset,Count));
        SiteOffset += Count;
    }
    GetWorld()->GetTimerManager().SetTimer(SiteTimeout,this,&UGHBlueprintComponent::FinishSite,UploadSeconds,false);
}

void UGHBlueprintComponent::ServerSiteProgress_Implementation(FGuid Id, int32 Revision, int32 Offset)
{
    if (Download.IsEmpty() || ReceivingSite != Id || ReceivingRevision != Revision || SiteOffset != Offset) return;
    if (SiteOffset == Download.Num()) FinishSite();
    else SendSiteWindow();
}

void UGHBlueprintComponent::FinishSite()
{
    GetWorld()->GetTimerManager().ClearTimer(SiteTimeout);
    Download.Empty();
    SiteOffset = 0;
    ReceivingSite.Invalidate();
    while (!WaitingSites.IsEmpty())
    {
        const auto Id = WaitingSites[0];
        WaitingSites.RemoveAt(0);
        auto* Site = Records.FindByPredicate([&](const FBuildSite& S) { return S.Id == Id; });
        if (!Site || !Blueprint::EncodeSite(*Site,Download)) continue;
        ReceivingSite = Id;
        ReceivingRevision = Site->Revision;
        SendSiteWindow();
        break;
    }
}

void UGHBlueprintComponent::ClientSite_Implementation(FGuid Id, int32 Revision, int32 Total, uint32 Digest,
    int32 Offset, const TArray<uint8>& Bytes)
{
    const auto Matches = [&](const FBuildSite& R){ return R.Id==Id; };
    if (!Revision)
    {
        Records.RemoveAll(Matches);
        if (ReceivingSite == Id) Download.Empty();
        if (LastSite == Id) LastSite.Invalidate();
        return;
    }
    if (!Offset)
    {
        Download.Empty();
        ReceivingSite = Id;
        ReceivingRevision = Revision;
        ReceivingSize = Total;
        ReceivingDigest = Digest;
    }
    if (ReceivingSite != Id || ReceivingRevision != Revision || Total != ReceivingSize || Digest != ReceivingDigest)
        return;
    const int32 Before = Download.Num();
    const auto Page = Blueprint::AppendPage(Download,Blueprint::MaxSiteBytes,Total,Digest,Offset,Bytes);
    if (Page == Blueprint::ETransfer::Invalid || Download.Num() == Before) return;
    if (Page == Blueprint::ETransfer::More)
    {
        SiteDeadline = FPlatformTime::Seconds()+UploadSeconds;
        if (Download.Num() % Blueprint::WindowBytes == 0) ServerSiteProgress(Id,Revision,Download.Num());
        return;
    }
    ServerSiteProgress(Id,Revision,Total);
    FBuildSite Site;
    Site.Id = Id;
    Site.Revision = Revision;
    const bool bValid = Blueprint::DecodeSite(Site, Download);
    Download.Empty();
    if (!bValid || (Records.Num() >= MaxSites && !Records.ContainsByPredicate(Matches))) return;
    LastSite = Id;
    StoreSite(Records, MoveTemp(Site));
}

void UGHBlueprintComponent::Forget(FGuid Id)
{
    if (Id.IsValid()) ServerForget(Id);
}

void UGHBlueprintComponent::ServerForget_Implementation(FGuid Id)
{
    if (!Records.RemoveAll([&](const FBuildSite& S){ return S.Id==Id; })) return;
    WaitingSites.Remove(Id);
    ClientSite(Id,0,0,0,0,{});
    if (ReceivingSite == Id) FinishSite();
}
