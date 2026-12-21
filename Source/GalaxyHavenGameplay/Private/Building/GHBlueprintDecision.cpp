#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBlueprintLoadCheck.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHAssemblyPartition.h"
#include "Building/GHAssemblyRepeat.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Serialization/MemoryReader.h"

using namespace GH::Building;

bool GH::Building::Blueprint::VisibleRoot(const FPiece& Root, const TArray<FPiece>& Added, bool bRebuild,
    TFunctionRef<bool(FVector)> Visible)
{
    const FVector Lift(0, 0, 8);
    if (Visible(Root.Floor.TransformPosition(Lift))) return true;
    if (!bRebuild) return false;
    // 仅原址允许改瞄地基边缘或缺件实体，墙洞不充当施工点。
    if (Root.Kind == EPart::Foundation)
        for (int32 Slot = 4; Slot < 8; ++Slot)
            if (Visible(Root.Floor.TransformPosition(Geometry::Pin(Slot) + Lift))) return true;
    for (const auto& Part : Added)
    {
        if (Part.FloorId != Root.Id || IsRoot(Part.Kind)) continue;
        const FTransform Pose = Part.Pose();
        for (const auto& Box : Part.CollisionBoxes())
            if (Visible(Pose.TransformPosition(Box.Center))) return true;
    }
    return false;
}

namespace
{
    EPlacement CheckReach(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts,
        const TArray<FPiece>& Built, const TArray<FPiece>& Added, FVector Eye, bool bRebuild = false)
    {
        const UWorld* World = Pawn.GetWorld();
        const double Range = FMath::Square(GH::Debug::Read(World, EGHParam::Reach));
        TSet<int32> Roots;
        for (const auto& P : Added)
        {
            if (FVector::DistSquared(Pawn.GetActorLocation(), P.Pose().GetLocation()) > Range)
                return EPlacement::TooFar;
            Roots.Add(P.FloorId);
        }
        // 原址允许朝向自己保留的结构施工。未选中的遮挡、残件、别人的建筑仍会挡住射线。
        FCollisionQueryParams Query(SCENE_QUERY_STAT(Blueprint), true, &Pawn);
        for (const auto& P : Parts)
        {
            if (!P.Fixed() || !P.Body.IsValid() || !Roots.Contains(P.FloorId) ||
                !Built.ContainsByPredicate([&](const FPiece& M){ return M.Id == P.Id; })) continue;
            Query.AddIgnoredComponent(P.Body.Get());
            for (USceneComponent* Child : P.Body->GetAttachChildren())
                if (const auto* Box = Cast<UGHBuildingBox>(Child)) Query.AddIgnoredComponent(Box);
        }
        const FVector From = Pawn.GetActorLocation() + Pawn.GetActorUpVector()*50.;
        // 无根组合没有新地基可供抽查。按成员的实体位置逐一复核射程与视线。
        if (!Built.ContainsByPredicate([](const FPiece& P){ return IsRoot(P.Kind); }))
        {
            for (const auto& P : Added)
            {
                const FTransform Pose = P.Pose();
                const auto Visible = [&](const Wall::FBoxPart& Box)
                {
                    const FVector To = Pose.TransformPosition(Box.Center);
                    return FVector::DistSquared(Pawn.GetActorLocation(),To) <= Range &&
                        !World->LineTraceTestByChannel(From, To, ECC_Visibility, Query) &&
                        (Eye.IsZero() || !World->LineTraceTestByChannel(Eye, To, ECC_Visibility, Query));
                };
                if (!P.CollisionBoxes().ContainsByPredicate(Visible)) return EPlacement::Blocked;
            }
        }
        for (const auto& P : Built)
        {
            if (!IsRoot(P.Kind) || !Roots.Contains(P.Id)) continue;
            if (!Blueprint::VisibleRoot(P, Added, bRebuild, [&](FVector To)
            {
                return (!bRebuild || FVector::DistSquared(Pawn.GetActorLocation(), To) <= Range) &&
                    !World->LineTraceTestByChannel(From, To, ECC_Visibility, Query) &&
                    (Eye.IsZero() || !World->LineTraceTestByChannel(Eye, To, ECC_Visibility, Query));
            })) return EPlacement::Blocked;
        }
        return EPlacement::Ready;
    }
}

void UGHBlueprintComponent::Accept(int32 Serial, const TArray<uint8>& Bytes)
{
    const auto Reject = [&](EPlacement Error){ ClientRegistered(Serial,uint8(Error),FGuid()); };
    if (Bytes.Num() <= 17 || Bytes.Num() > Blueprint::MaxUpload) return Reject(EPlacement::Invalid);
    FMemoryReader Reader(Bytes);
    Reader.Seek(Bytes.Num()-17);
    int32 Count = 0, Base = 0, Revision = 0, Terrain = 0;
    uint8 Record = 0;
    Reader << Count << Base << Revision << Terrain << Record;
    if (Reader.IsError() || Record > 1 || Count < 0 || Count > MaxDesignParts || (Count == 0) != (Base == 0))
        return Reject(EPlacement::Invalid);
    const int32 Length = Bytes.Num()-17-Count*4;
    FBlueprintDesign Design;
    if (Length <= 0 || !DecodeBlueprint(TArray<uint8>(Bytes.GetData(),Length),Design))
        return Reject(EPlacement::Invalid);
    if (!Record && Design.Parts.Num() > Construction::MaxPieces) return Reject(EPlacement::Limit);
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return Reject(EPlacement::Stale);
    FConstructionCost Cost;
    for (const auto& Part : Design.Parts)
    {
        if (Part.bStone && !Cost.AddWall(State->GetWallCatalog(), Part)) return Reject(EPlacement::Invalid);
        if (Part.Kind == EPart::Module && !Cost.AddModule(Part.Spec)) return Reject(EPlacement::Invalid);
    }
    if (Count)
    {
        if (Count != Design.Parts.Num()) return Reject(EPlacement::Invalid);
        auto* PC = Cast<APlayerController>(GetOwner());
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Pawn || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            State->GetBuildRevision()!=Revision || State->GetTerrainRevision()!=Terrain)
            return Reject(EPlacement::Stale);
        Reader.Seek(Length);
        TArray<int32> Ids;
        for (int32 I=0; I<Count; ++I) Reader << Ids.AddDefaulted_GetRef();
        FBuildSite Site;
        FBlueprintDesign Actual;
        TArray<uint8> Encoded;
        if (CaptureBlueprint(State->GetHomePieces(),Ids,Base,Actual,Site.Built)!=EPlacement::Ready ||
            !EncodeBlueprint(Actual,Encoded) || Encoded.Num()!=Length ||
            FMemory::Memcmp(Encoded.GetData(),Bytes.GetData(),Length)) return Reject(EPlacement::Conflict);
        const auto Reach = CheckReach(*Pawn, State->GetHomePieces(), Site.Built, Site.Built, FVector::ZeroVector);
        if (Reach != EPlacement::Ready) return Reject(Reach);
        // 只接收从真实原件重算出的形状，重复记录同一组成员不占新名额。
        const auto* Known = Records.FindByPredicate([&](const FBuildSite& Previous)
        {
            if (Previous.Built.Num()!=Count) return false;
            for (const FPiece& Member : Site.Built)
                if (!Previous.Built.ContainsByPredicate([&](const FPiece& Old)
                    { return Member.Id == Old.Id && Blueprint::SameMember(Member, Old); })) return false;
            return true;
        });
        if (Known) Site = *Known;
        else
        {
            if (Records.Num() >= MaxSites) return Reject(EPlacement::Limit);
            Site.Id = FGuid::NewGuid();
        }
        TArray<uint8> SiteBytes;
        if (!Blueprint::PrepareSite(Site,SiteBytes)) return Reject(EPlacement::Limit);
        SaveSite(MoveTemp(Site), SiteBytes);
    }
    bRecord = Record != 0;
    Current = MoveTemp(Design);
    Key = FGuid::NewGuid();
    ClientRegistered(Serial,uint8(EPlacement::Ready),Key);
}

EPlacement UGHBlueprintComponent::Preview(FVector Eye, FVector Aim, int32 Turns, bool bMirror, bool bFree, int32 Lift,
    FGuid SiteId, FConstructionPlan& Out, FGHBuildRequest& Request, FVector EndAim) const
{
    Out = {};
    Request = {};
    auto* PC = Cast<APlayerController>(GetOwner());
    const auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Pawn || !Bag || !State || !State->IsBuildingReady() ||
        !State->GetHomeScene() || !State->GetHomeScene()->IsReady()) return EPlacement::Stale;

    FPiece Anchor;
    const FBuildSite* Site = nullptr;
    if (SiteId.IsValid())
    {
        Site = Records.FindByPredicate([&](const FBuildSite& S){ return S.Id == SiteId; });
        if (!Site || Site->Built.IsEmpty()) return EPlacement::Stale;
        if (Site->Revision == MAX_int32) return EPlacement::Limit;
        Request.Aim = FVector::UpVector;
        Request.Action = EGHBuildAction::Rebuild;
        Request.BlueprintId = SiteId;
        Request.SiteRevision = Site->Revision;
        CapturePlacementVersions(Request, *State, *GetWorld());
        Request.ExpectedFloor = Site->Built[0].Floor.GetLocation();
    }
    else
    {
        if (!Key.IsValid() || Current.Parts.IsEmpty()) return EPlacement::Stale;
        if (bRecord && Records.Num() >= MaxSites) return EPlacement::Limit;
        if (Current.Parts[0].Kind == EPart::Foundation)
        {
            const auto Placement = Pawn->PreviewBuild(Eye, Aim, EPart::Foundation, Turns, Anchor, Request, bFree, Lift);
            if (Placement != EPlacement::Ready) return Placement;
        }
        else
        {
            if (Turns < 0 || Turns >= 24 || !Aim.IsNormalized()) return EPlacement::Invalid;
            FHitResult Hit;
            const auto Ray = PlacementFromTrace(Pawn->TraceSite(Eye,Aim,Hit));
            if (Ray != EPlacement::Ready) return Ray;
            const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            if (Hit.bStartPenetrating || !Box || !State->GetHomePieces().IsValidIndex(Box->PieceIndex))
                return EPlacement::NeedSupport;
            const FPiece& Host = State->GetHomePieces()[Box->PieceIndex];
            if (!Host.Fixed() || !Host.Owns(Box)) return EPlacement::Stale;
            Anchor = Host;
            Request.Eye = Eye;
            Request.Aim = Aim;
            Request.TargetId = Host.Id;
            Request.Hit = Hit.ImpactPoint;
            Request.ExpectedFloor = Host.Floor.GetLocation();
            Request.Turns = uint8(Turns % 4);
            CapturePlacementVersions(Request,*State,*GetWorld());
        }
        Request.Action = EGHBuildAction::Blueprint;
        Request.BlueprintId = Key;
        Request.bMirror = bMirror;
    }
    Request.InventoryRevision = Bag->GetSnapshot().Revision;
    const int32 Quarters = Request.TargetId ? Turns % 4 : 0;
    // 起点、终点同视角复算，重复仅展开已登记的本地设计，不接受客户端传入成员或总价。
    FBlueprintDesign Row;
    const auto* Design = &Current;
    if (!EndAim.IsZero())
    {
        if (Site || EndAim.ContainsNaN() || !EndAim.IsNormalized()) return EPlacement::Invalid;
        const auto Repeat = Blueprint::RepeatAssembly(Current, Anchor, Quarters, bMirror, Eye, Aim,
            EndAim, Request.EndOffset, Row);
        if (Repeat != EPlacement::Ready) return Repeat;
        Request.EndAim = EndAim;
        Design = &Row;
    }
    const bool bPartition = (Site ? Site->Built.Num() : Design->Parts.Num()) > Construction::MaxPieces;
    TFunction<bool(const FPiece&)> Accessible;
    bool bBlocked = false;
    if (bPartition)
    {
        const FVector From = Pawn->GetActorLocation() + Pawn->GetActorUpVector()*50.;
        const double ReachSq = FMath::Square(GH::Debug::Read(GetWorld(), EGHParam::Reach));
        // 已确认的分区在本次仍是遮挡，不得穿过另一间房的墙施工。
        Accessible = [&,From,ReachSq](const FPiece& P)
        {
            const FTransform Pose = P.Pose();
            if (FVector::DistSquared(Pawn->GetActorLocation(),Pose.GetLocation()) > ReachSq) return false;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(AssemblyPartition), true, Pawn);
            const auto Visible = [&](FVector To)
            {
                return FVector::DistSquared(Pawn->GetActorLocation(),To) <= ReachSq &&
                    !GetWorld()->LineTraceTestByChannel(From, To, ECC_Visibility, Query) &&
                    (Site || !GetWorld()->LineTraceTestByChannel(Request.Eye, To, ECC_Visibility, Query));
            };
            if (IsRoot(P.Kind) && Visible(P.Floor.TransformPosition(FVector(0,0,8)))) return true;
            for (const auto& Box : P.CollisionBoxes())
                if (Visible(Pose.TransformPosition(Box.Center))) return true;
            bBlocked = true;
            return false;
        };
    }
    const auto Result = PlanBlueprint(*GetWorld(), State->GetWallCatalog(), State->GetHomePieces(), *Design, Anchor,
        Quarters, Request.bMirror, Site, Out, MoveTemp(Accessible));
    if (Result != EPlacement::Ready) return bBlocked && Result == EPlacement::TooFar ? EPlacement::Blocked : Result;
    if (bPartition) Request.PartitionDigest = Blueprint::PartitionDigest(Out);
    else
    {
        const auto Range = CheckReach(*Pawn, State->GetHomePieces(), Out.Built, Out.Added, Request.Eye, Site != nullptr);
        if (Range != EPlacement::Ready) return Range;
    }
    Request.WallCatalogVersion = Out.Cost.Version;
    if (Out.Cost.HasCharge())
    {
        auto Snapshot = Bag->GetSnapshot();
        if (!Snapshot.PlanMaterials(Out.Cost.Changes)) return EPlacement::Shortage;
    }
    return EPlacement::Ready;
}

EPlacement UGHBlueprintComponent::Decide(const FGHBuildRequest& Request, int32& PieceId)
{
    const bool bRebuild = Request.Action == EGHBuildAction::Rebuild;
    if (!GetOwner()->HasAuthority() || (!bRebuild && Request.Action != EGHBuildAction::Blueprint) ||
        (!bRebuild && Request.SiteRevision) || !Request.BlueprintId.IsValid()) return EPlacement::Invalid;
    auto* Bag = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    if (!Bag || Request.InventoryRevision != Bag->GetSnapshot().Revision ||
        (!bRebuild && (Request.BlueprintId != Key || Size))) return EPlacement::Stale;
    if (bRebuild && !Records.ContainsByPredicate([&](const FBuildSite& S)
        { return S.Id == Request.BlueprintId && S.Revision == Request.SiteRevision; })) return EPlacement::Stale;

    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    const auto Decision = Preview(Request.Eye, Request.Aim, Request.Turns, Request.bMirror,
        Request.bFreeGround, Request.LiftSteps, bRebuild ? Request.BlueprintId : FGuid(), Plan, Actual, Request.EndAim);
    if (Request.WallCatalogVersion != Actual.WallCatalogVersion &&
        (Decision == EPlacement::Ready || Decision == EPlacement::Shortage)) return EPlacement::Stale;
    if (Decision != EPlacement::Ready) return Decision;
    if (Request.PartitionDigest != Actual.PartitionDigest || !Actual.Hit.Equals(Request.Hit,1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.))
        return EPlacement::Stale;
    Actual.Hit = Request.Hit;
    Actual.ExpectedFloor = Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual, &Request, 0)) return EPlacement::Invalid;

    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    CheckBlueprintLoad(*GetWorld(), State->GetHomePieces(), Plan.Added);
    if (Plan.Built.IsEmpty()) return EPlacement::Invalid;
    const int32 FirstAdded = Plan.Added[0].Id;
    const bool bSave = bRebuild || bRecord;
    FBuildSite Site;
    TArray<uint8> SiteBytes;
    Site.Built = MoveTemp(Plan.Built);
    if (bSave)
    {
        Site.Id = bRebuild ? Request.BlueprintId : FGuid::NewGuid();
        Site.Revision = Actual.SiteRevision + 1;
        if (!Blueprint::PrepareSite(Site,SiteBytes)) return EPlacement::Limit;
    }
    const auto Charge = [&]()
    {
        FText Error;
        return !Plan.Cost.HasCharge() || Bag->ApplyMaterials(Plan.Cost.Changes, Actual.InventoryRevision, Error);
    };
    if (!State->GetHomeScene()->CommitConstruction(Plan.Added, Charge)) return EPlacement::Stale;
    PieceId = Site.Built[0].Id > 0 ? Site.Built[0].Id : FirstAdded;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blueprint committed root=%d added=%d kept=%d stone=%d rev=%d inventory=%d siteRev=%d"),
        PieceId, Plan.Added.Num(), Site.Built.Num()-Plan.Added.Num()-Plan.Deferred, Plan.Cost.Required(GH::Inventory::Stone),
        State->GetBuildRevision(), Bag->GetSnapshot().Revision, bSave ? Site.Revision : 0);
    if (bSave) SaveSite(MoveTemp(Site), SiteBytes);
    else LastSite.Invalidate();
    return EPlacement::Ready;
}
