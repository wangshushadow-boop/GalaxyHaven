#include "Building/GHBlueprintComponent.h"
#include "Building/GHBlueprintLoadCheck.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBlueprintInternal.h"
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
    if (Bytes.Num() <= 16) return Reject(EPlacement::Invalid);
    FMemoryReader Reader(Bytes);
    Reader.Seek(Bytes.Num()-16);
    int32 Count = 0, Base = 0, Revision = 0, Terrain = 0;
    Reader << Count << Base << Revision << Terrain;
    if (Count < 0 || Count > 64 || (Count == 0) != (Base == 0)) return Reject(EPlacement::Invalid);
    const int32 Length = Bytes.Num()-16-Count*4;
    FBlueprintDesign Design;
    if (Length <= 0 || !DecodeBlueprint(TArray<uint8>(Bytes.GetData(),Length),Design))
        return Reject(EPlacement::Invalid);
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return Reject(EPlacement::Stale);
    FBlueprintCost Cost;
    for (const auto& Part : Design.Parts)
        if (Part.bStone && !Cost.AddWall(State->GetWallCatalog(), Part)) return Reject(EPlacement::Invalid);
    if (Count)
    {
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
        SaveSite(MoveTemp(Site));
    }
    Current = MoveTemp(Design);
    Key = FGuid::NewGuid();
    ClientRegistered(Serial,uint8(EPlacement::Ready),Key);
}

EPlacement UGHBlueprintComponent::Preview(FVector Eye, FVector Aim, int32 Turns, bool bMirror, bool bFree, int32 Lift,
    FGuid SiteId, FBlueprintPlan& Out, FGHBuildRequest& Request) const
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
        Request.Revision = State->GetBuildRevision();
        Request.TerrainRevision = State->GetTerrainRevision();
        Request.PlacementRevision = PlacementVersion(*GetWorld());
        Request.ExpectedFloor = Site->Built[0].Floor.GetLocation();
    }
    else
    {
        if (!Key.IsValid()) return EPlacement::Stale;
        if (Records.Num() >= MaxSites) return EPlacement::Limit;
        const auto Placement = Pawn->PreviewBuild(Eye, Aim, EPart::Foundation, Turns, Anchor, Request, bFree, Lift);
        if (Placement != EPlacement::Ready) return Placement;
        Request.Action = EGHBuildAction::Blueprint;
        Request.BlueprintId = Key;
        Request.bMirror = bMirror;
    }
    Request.InventoryRevision = Bag->GetSnapshot().Revision;
    const int32 Quarters = Request.TargetId ? Turns % 4 : 0;
    const auto Result = PlanBlueprint(*GetWorld(), State->GetWallCatalog(), State->GetHomePieces(), Current, Anchor,
        Quarters, Request.bMirror, Site, Out);
    if (Result != EPlacement::Ready) return Result;
    const auto Range = CheckReach(*Pawn, State->GetHomePieces(), Out.Built, Out.Added, Request.Eye, Site != nullptr);
    if (Range != EPlacement::Ready) return Range;
    Request.WallCatalogVersion = Out.Cost.Version;
    if (Out.Cost.Version)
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

    FBlueprintPlan Plan;
    FGHBuildRequest Actual;
    const auto Decision = Preview(Request.Eye, Request.Aim, Request.Turns, Request.bMirror,
        Request.bFreeGround, Request.LiftSteps, bRebuild ? Request.BlueprintId : FGuid(), Plan, Actual);
    if (Request.WallCatalogVersion != Actual.WallCatalogVersion &&
        (Decision == EPlacement::Ready || Decision == EPlacement::Shortage)) return EPlacement::Stale;
    if (Decision != EPlacement::Ready) return Decision;
    if (!Actual.Hit.Equals(Request.Hit,1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.))
        return EPlacement::Stale;
    Actual.Hit = Request.Hit;
    Actual.ExpectedFloor = Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual, &Request, 0)) return EPlacement::Invalid;

    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    CheckBlueprintLoad(*GetWorld(), State->GetHomePieces(), Plan.Added);
    FBuildSite Site;
    Site.Id = bRebuild ? Request.BlueprintId : FGuid::NewGuid();
    Site.Revision = Actual.SiteRevision + 1;
    Site.Built = MoveTemp(Plan.Built);
    const auto Charge = [&]()
    {
        FText Error;
        return !Plan.Cost.Version || Bag->ApplyMaterials(Plan.Cost.Changes, Actual.InventoryRevision, Error);
    };
    if (!State->GetHomeScene()->CommitBlueprint(Plan.Added, Charge)) return EPlacement::Stale;
    PieceId = Site.Built[0].Id;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blueprint committed root=%d added=%d kept=%d stone=%d rev=%d inventory=%d siteRev=%d"),
        PieceId, Plan.Added.Num(), Site.Built.Num()-Plan.Added.Num(), Plan.Cost.Required(GH::Inventory::Stone),
        State->GetBuildRevision(), Bag->GetSnapshot().Revision, Site.Revision);
    SaveSite(MoveTemp(Site));
    return EPlacement::Ready;
}
