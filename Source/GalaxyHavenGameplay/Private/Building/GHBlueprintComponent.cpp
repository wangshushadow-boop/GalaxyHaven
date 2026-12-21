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
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    TArray<uint8> Bytes;
    if (GetOwner()->HasAuthority() || !State || !State->IsBuildingReady() || Next == MAX_int32 ||
        (!bRecordSite && Design.Parts.Num() > Construction::MaxPieces) ||
        Ids.Num() > MaxDesignParts || (Ids.IsEmpty() != (BaseId == 0)) || (!Ids.IsEmpty() && Ids.Num() != Design.Parts.Num()) ||
        !EncodeBlueprint(Design,Bytes)) return 0;

    // 尾部附带现场选择。没有选择时仅登记本机设计，不会获得原址权限。
    FMemoryWriter Writer(Bytes,false,true);
    int32 Revision = State->GetBuildRevision();
    int32 Terrain = State->GetTerrainRevision();
    for (int32 Id : Ids) Writer << Id;
    int32 Count = Ids.Num();
    uint8 Record = bRecordSite;
    Writer << Count << BaseId << Revision << Terrain << Record;
    if (Writer.IsError() || Bytes.Num() > Blueprint::MaxUpload) return 0;
    const uint32 Digest = FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());
    ++Next;
    bWaitingRecord = bRecordSite;
    Waiting = Design;
    Key.Invalidate();
    for (int32 Offset=0; Offset<Bytes.Num(); Offset+=Blueprint::PageBytes)
    {
        const TArray<uint8> Page(Bytes.GetData()+Offset,FMath::Min(Blueprint::PageBytes,Bytes.Num()-Offset));
        ServerPart(Next,Bytes.Num(),Digest,Offset,Page);
    }
    return Next;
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
        Upload.Empty();
        Size = Total;
        UploadDigest = Digest;
        Deadline = Now + UploadSeconds;
        ++Attempts;
    }
    if (Serial < Incoming || (Serial == Incoming && !Size)) return;
    if (Serial != Incoming || Serial <= 0 || Size != Total || UploadDigest != Digest ||
        Now > Deadline || Attempts > 8)
    {
        if (Serial == Incoming) { Upload.Empty(); Size = 0; }
        ClientRegistered(Serial,uint8(EPlacement::Limit),FGuid());
        return;
    }
    const bool bFirst = Upload.IsEmpty();
    const auto Result = Blueprint::AppendPage(Upload, Blueprint::MaxUpload, Total, Digest, Offset, Bytes);
    if (Result == Blueprint::ETransfer::Invalid)
    {
        Size = 0;
        ClientRegistered(Serial,uint8(EPlacement::Invalid),FGuid());
        return;
    }
    if (bFirst && Result == Blueprint::ETransfer::More)
    {
        // 即使发送端停在首包也回收暂存。新一轮上传不受旧计时器影响。
        FTimerHandle Timeout;
        GetWorld()->GetTimerManager().SetTimer(Timeout, FTimerDelegate::CreateWeakLambda(this, [this, Serial]
        {
            if (Incoming != Serial || !Size) return;
            Upload.Empty();
            Size = 0;
            ClientRegistered(Serial, uint8(EPlacement::Stale), FGuid());
        }), UploadSeconds, false);
    }
    if (Result == Blueprint::ETransfer::Complete)
    {
        Size = 0;
        Accept(Serial,Upload);
        Upload.Empty();
    }
}

void UGHBlueprintComponent::ClientRegistered_Implementation(int32 Serial,uint8 Code,FGuid Id)
{
    if (Serial != Next || Serial <= Last) return;
    Last = Serial;
    Status = EPlacement(Code);
    Key = Id;
    if (Status == EPlacement::Ready)
    {
        Current = MoveTemp(Waiting);
        bRecord = bWaitingRecord;
    }
    Waiting = {};
}

void UGHBlueprintComponent::SaveSite(FBuildSite Site, const TArray<uint8>& Bytes)
{
    LastSite = Site.Id;
    const uint32 Digest = FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());
    for (int32 Offset = 0; Offset < Bytes.Num(); Offset += Blueprint::PageBytes)
    {
        const TArray<uint8> Page(Bytes.GetData()+Offset,FMath::Min(Blueprint::PageBytes,Bytes.Num()-Offset));
        ClientSite(Site.Id,Site.Revision,Bytes.Num(),Digest,Offset,Page);
    }
    StoreSite(Records, MoveTemp(Site));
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
    if (!Offset && (Download.IsEmpty() || ReceivingSite != Id || ReceivingRevision != Revision))
    {
        Download.Empty();
        ReceivingSite = Id;
        ReceivingRevision = Revision;
        ReceivingSize = Total;
        ReceivingDigest = Digest;
    }
    if (ReceivingSite != Id || ReceivingRevision != Revision || Total != ReceivingSize || Digest != ReceivingDigest)
        return;
    if (Blueprint::AppendPage(Download,Blueprint::MaxSiteBytes,Total,Digest,Offset,Bytes) != Blueprint::ETransfer::Complete)
        return;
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
    if (Records.RemoveAll([&](const FBuildSite& S){ return S.Id==Id; })) ClientSite(Id,0,0,0,0,{});
}
