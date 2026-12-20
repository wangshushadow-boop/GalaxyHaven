#include "Building/GHBlueprintComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

using namespace GH::Building;

namespace
{
    constexpr int32 PageBytes = 4096;
    constexpr int32 MaxBytes = 32768;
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

    // 只从专服下发给对应控制器。原址只需建成时的身份、形状和位姿。
    bool ArchiveSite(FArchive& Ar, FBuildSite& Site)
    {
        int32 Count = Site.Built.Num();
        Ar << Count;
        if (Count < 1 || Count > 64 || Ar.IsError()) return false;
        if (Ar.IsLoading()) Site.Built.SetNum(Count);
        for (auto& P : Site.Built)
        {
            uint8 Kind = uint8(P.Kind);
            Ar << P.Id << P.FloorId << Kind << P.Floor << P.FoundationDepth << P.bSnappedRoot << P.Slot << P.Level << P.Rotation
               << P.HostId << P.Offset << P.WallId << P.bStone << P.bDoorFrame << P.bLeftStairs << P.Surface << P.WallDefinitionId;
            if (Ar.IsError() || Kind > uint8(EPart::Decor) || !ValidSurface(P.Surface, P.bStone) ||
                (P.bStone ? P.WallDefinitionId <= 0 : P.WallDefinitionId != 0)) return false;
            P.Kind = EPart(Kind);
            bool bMask = !P.Cells.IsEmpty();
            Ar << bMask;
            if (bMask)
            {
                if (Ar.IsLoading()) P.Cells.SetNumZeroed(Wall::Count);
                if (P.Cells.Num() != Wall::Count) return false;
                for (int32 I=0; I<Wall::Count; I+=8)
                {
                    uint8 Data = 0;
                    const int32 Limit = FMath::Min(Wall::Count-I,8);
                    if (Ar.IsSaving())
                        for (int32 B=0; B<Limit; ++B) Data |= P.Cells[I+B]<<B;
                    Ar << Data;
                    if (Ar.IsLoading())
                        for (int32 B=0; B<Limit; ++B) P.Cells[I+B] = (Data>>B)&1;
                }
            }
        }
        return !Ar.IsError();
    }
}

UGHBlueprintComponent::UGHBlueprintComponent()
{
    SetIsReplicatedByDefault(true);
}

int32 UGHBlueprintComponent::Register(const FBlueprintDesign& Design, const TArray<int32>& Ids, int32 BaseId)
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    TArray<uint8> Bytes;
    if (GetOwner()->HasAuthority() || !State || !State->IsBuildingReady() || Next == MAX_int32 ||
        Ids.Num() > 64 || (!Ids.IsEmpty() && Ids.Num() != Design.Parts.Num()) ||
        !EncodeBlueprint(Design,Bytes)) return 0;

    // 尾部附带现场选择。没有选择时仅登记本机设计，不会获得原址权限。
    FMemoryWriter Writer(Bytes,false,true);
    int32 Revision = State->GetBuildRevision();
    int32 Terrain = State->GetTerrainRevision();
    for (int32 Id : Ids) Writer << Id;
    int32 Count = Ids.Num();
    Writer << Count << BaseId << Revision << Terrain;
    if (Writer.IsError() || Bytes.Num() > MaxBytes) return 0;
    ++Next;
    Waiting = Design;
    Key.Invalidate();
    for (int32 Offset=0; Offset<Bytes.Num(); Offset+=PageBytes)
    {
        const TArray<uint8> Page(Bytes.GetData()+Offset,FMath::Min(PageBytes,Bytes.Num()-Offset));
        ServerPart(Next,Bytes.Num(),Offset,Page);
    }
    return Next;
}

void UGHBlueprintComponent::ServerPart_Implementation(int32 Serial, int32 Total, int32 Offset,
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
        Deadline = Now + UploadSeconds;
        ++Attempts;
    }
    if (Serial != Incoming || Serial <= 0 || Total <= 0 || Total > MaxBytes || Size != Total ||
        Offset < 0 || Offset > Total || Bytes.IsEmpty() || Bytes.Num() > PageBytes ||
        Bytes.Num() > Total-Offset || Now > Deadline || Attempts > 8 || Offset > Upload.Num())
    {
        if (Serial == Incoming) { Upload.Empty(); Size = 0; }
        ClientRegistered(Serial,uint8(EPlacement::Limit),FGuid());
        return;
    }
    if (Offset < Upload.Num())
    {
        if (Offset+Bytes.Num() <= Upload.Num() && !FMemory::Memcmp(Upload.GetData()+Offset,Bytes.GetData(),Bytes.Num())) return;
        Size = 0;
        Upload.Empty();
        ClientRegistered(Serial,uint8(EPlacement::Invalid),FGuid());
        return;
    }
    Upload.Append(Bytes);
    if (!Offset && Upload.Num() < Total)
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
    if (Upload.Num() == Total)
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
    if (Status == EPlacement::Ready) Current = MoveTemp(Waiting);
    Waiting = {};
}

void UGHBlueprintComponent::SaveSite(FBuildSite Site)
{
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    for (auto& P : Site.Built)
    {
        P.Body.Reset();
        P.Motion.Reset();
        P.BrokenSupports.Reset();
        P.JointDamageA = P.JointDamageB = 0;
    }
    const bool bOk = ArchiveSite(Writer,Site);
    check(bOk && Bytes.Num() <= MaxBytes);
    LastSite = Site.Id;
    ClientSite(Site.Id,Site.Revision,Bytes);
    StoreSite(Records, MoveTemp(Site));
}

void UGHBlueprintComponent::ClientSite_Implementation(FGuid Id, int32 Revision, const TArray<uint8>& Bytes)
{
    const auto Matches = [&](const FBuildSite& R){ return R.Id==Id; };
    if (!Revision) { Records.RemoveAll(Matches); return; }
    FBuildSite Site;
    Site.Id = Id;
    Site.Revision = Revision;
    FMemoryReader Reader(Bytes);
    if (!ArchiveSite(Reader,Site) || Reader.Tell()!=Bytes.Num()) return;
    LastSite = Id;
    StoreSite(Records, MoveTemp(Site));
}

void UGHBlueprintComponent::Forget(FGuid Id)
{
    if (Id.IsValid()) ServerForget(Id);
}

void UGHBlueprintComponent::ServerForget_Implementation(FGuid Id)
{
    if (Records.RemoveAll([&](const FBuildSite& S){ return S.Id==Id; })) ClientSite(Id,0,{});
}
