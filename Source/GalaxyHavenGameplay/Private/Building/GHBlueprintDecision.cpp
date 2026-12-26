#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHConstruction.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Serialization/MemoryReader.h"

using namespace GH::Building;

void UGHBlueprintComponent::Accept(int32 Serial,const TArray<uint8>& Bytes)
{
    const auto Reject = [&](EPlacement Error){ ClientRegistered(Serial,uint8(Error),FGuid()); };
    if (Bytes.Num() < Blueprint::HandleBytes || Bytes.Num() > Blueprint::MaxUpload)
        return Reject(EPlacement::Invalid);
    FMemoryReader Reader(Bytes);
    int32 Count=0, Base=0, Revision=0, Terrain=0;
    int32 Length = Bytes.Num();
    if (Length != Blueprint::HandleBytes)
    {
        uint8 Mode=0;
        Reader.Seek(Length-Blueprint::FooterBytes);
        Reader << Count << Base << Revision << Terrain << Mode;
        if (Reader.IsError() || Mode>1 || Count<0 || Count>Construction::MaxPieces ||
            (Count==0)!=(Base==0) || (Mode==0)!=(Count==0)) return Reject(EPlacement::Invalid);
        Length -= Blueprint::FooterBytes + Count*int32(sizeof(int32));
    }
    int32 Cached = INDEX_NONE;
    FPersonalDesign Entry;
    if (Length == Blueprint::HandleBytes)
    {
        // 只认本控制器已经验证过的设计。旧句柄从不直接授权施工。
        FGuid Id;
        Reader.Seek(0);
        Reader << Id;
        if (Reader.IsError() || !Id.IsValid()) return Reject(EPlacement::Invalid);
        Cached = Designs.IndexOfByPredicate([&](const FPersonalDesign& D){ return D.Id==Id; });
        if (Cached == INDEX_NONE)
        {
            bRequestFull = true;
            ClientUploadProgress(Serial,0);
            return;
        }
    }
    else
    {
        if (Length<=0 || !DecodeBlueprint(TArray<uint8>(Bytes.GetData(),Length),Entry.Layout))
            return Reject(EPlacement::Invalid);
        if (Entry.Layout.Parts.Num()>Construction::MaxPieces) return Reject(EPlacement::Limit);
    }
    FRefitSource Source;
    if (Count)
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->GetBuildRevision()!=Revision || State->GetTerrainRevision()!=Terrain)
            return Reject(EPlacement::Stale);
        Reader.Seek(Length);
        Source = {{},Base,Revision,Terrain};
        for (int32 I=0; I<Count; ++I) Reader << Source.Ids.AddDefaulted_GetRef();
        FBlueprintDesign Actual;
        TArray<FPiece> Original;
        const auto Check = CaptureBlueprint(State->GetHomePieces(),Source.Ids,Base,Actual,Original);
        if (Check!=EPlacement::Ready) return Reject(Check);
    }
    if (Cached != INDEX_NONE)
    {
        Entry = MoveTemp(Designs[Cached]);
        Designs.RemoveAt(Cached,1,EAllowShrinking::No);
    }
    Refit = MoveTemp(Source);
    PublishDesign(MoveTemp(Entry),FGuid::NewGuid());
    ClientRegistered(Serial,uint8(EPlacement::Ready),Key);
}

namespace
{
    // 整组复制以外接尺寸作步幅。选区只算位置，不拥有另一套放置或扣款逻辑。
    EPlacement Offsets(const FBlueprintDesign& Design,const FPiece& Anchor,const FHitResult& Hit,
        FGHBuildRequest& R,TArray<FVector>& Result,const FBuildArea& Area)
    {
        if (R.EndAim.IsZero()) { Result.Add(FVector::ZeroVector); return EPlacement::Ready; }
        if (!R.EndAim.IsNormalized() || R.Pattern==EGHBuildPattern::Span) return EPlacement::Invalid;
        FBox Bounds(ForceInit);
        for (const auto& P : Design.Parts)
            Bounds += Module::SolidBounds(P).ShiftBy(P.Pose().GetLocation());
        const auto Size = Bounds.GetSize();
        // 在重力坐标系中按接触面的主轴展开，岩壁也能沿竖直方向拖建。
        const auto Normal = Anchor.Floor.InverseTransformVectorNoScale(Hit.ImpactNormal).GetAbs();
        const int32 W = Normal.Z>Normal.X && Normal.Z>Normal.Y ? 2 : Normal.X>Normal.Y ? 0 : 1;
        const int32 U = W==0 ? 1 : 0, V = W==2 ? 1 : 2;
        const auto Start = Anchor.Floor.InverseTransformVectorNoScale(R.Eye-R.Hit);
        const auto Dir = Anchor.Floor.InverseTransformVectorNoScale(R.EndAim);
        if (FMath::Abs(Dir[W])<.00001 || Size.GetMin()<=0.) return EPlacement::Miss;
        const double T = -Start[W]/Dir[W];
        if (T<=0.) return EPlacement::Miss;
        if (T>Area.TraceLengthCm()) return EPlacement::TooFar;
        const auto Delta = Start+Dir*T;
        if (FMath::Abs(Delta[U])>Size[U]*Construction::MaxPieces ||
            FMath::Abs(Delta[V])>Size[V]*Construction::MaxPieces) return EPlacement::Limit;
        auto& End = R.EndOffset;
        End = FIntPoint(FMath::RoundToInt32(Delta[U]/Size[U]),FMath::RoundToInt32(Delta[V]/Size[V]));
        if (R.Pattern == EGHBuildPattern::Line)
        {
            if (FMath::Abs(End.X)>=FMath::Abs(End.Y)) End.Y=0;
            else End.X=0;
        }
        const int32 X = FMath::Abs(End.X)+1, Y = FMath::Abs(End.Y)+1;
        if (int64(X)*Y*R.Layers*Design.Parts.Num()>Construction::MaxPieces) return EPlacement::Limit;
        for (int32 K=0; K<R.Layers; ++K)
        for (int32 J=0; J<Y; ++J)
        for (int32 I=0; I<X; ++I)
        {
            FVector Offset = FVector::ZeroVector;
            Offset[U]=FMath::Sign(End.X)*I*Size[U];
            Offset[V]=FMath::Sign(End.Y)*J*Size[V];
            Offset[W]=(Dir[W]<0 ? K : -K)*Size[W];
            Result.Add(Offset);
        }
        return EPlacement::Ready;
    }
}

EPlacement UGHBlueprintComponent::Preview(FVector Eye,FVector Aim,int32 Turns,bool bMirror,
    FConstructionPlan& Out,FGHBuildRequest& R,FVector EndAim,FIntPoint FaceOffset,
    FQuat Twist,bool bFreeAlign,EGHBuildPattern Pattern,int32 Layers) const
{
    Out = {};
    R = {};
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Pawn || !Bag || !State || !State->IsBuildingReady() || !Key.IsValid() || Designs.IsEmpty())
        return EPlacement::Stale;
    const auto& Current = Designs.Last().Layout;
    R.FaceOffset = FaceOffset;
    if (!R.ValidOffset() || Turns<0 || Turns>=24 || Twist.ContainsNaN() || !Twist.IsNormalized() ||
        Layers<1 || Layers>Construction::MaxSide || Pattern>EGHBuildPattern::Volume ||
        (Layers!=1 && Pattern!=EGHBuildPattern::Volume)) return EPlacement::Invalid;
    R.Action=EGHBuildAction::Blueprint;
    R.BlueprintId=Key;
    R.InventoryRevision=Bag->GetSnapshot().Revision;
    CapturePlacementVersions(R,*State,*GetWorld());
    const auto& Parts = State->GetHomePieces();
    const auto Area = Pawn->GetBuildArea();
    if (Refit.Ids.Num())
    {
        if (Refit.Revision!=R.Revision || Refit.Terrain!=R.TerrainRevision) return EPlacement::Stale;
        R.Aim=FVector::UpVector;
        R.TargetId=Refit.Base;
        const auto PlacementResult = Blueprint::PlanRefit(*GetWorld(),Parts,Current,Refit.Ids,Refit.Base,
            Refit.Revision,Bag->GetSnapshot().Stock,Out);
        if (PlacementResult!=EPlacement::Ready) return PlacementResult;
        // 现场改组会撤下或移动已有构件，源件及改动后的构件都必须在施工区内。
        const TSet<int32> Selected(Refit.Ids);
        const auto TooFar = [&](const FPiece& P)
        {
            return !Area.Contains(P.Pose().GetLocation());
        };
        for (const auto& P : Parts)
            if (Selected.Contains(P.Id) && TooFar(P)) return EPlacement::TooFar;
        if (Out.Added.ContainsByPredicate(TooFar) || Out.Updated.ContainsByPredicate(TooFar))
            return EPlacement::TooFar;
        auto Check = Bag->GetSnapshot();
        return !Out.Cost.HasCharge() || Check.PlanConstruction(Out.Cost) ? EPlacement::Ready : EPlacement::Shortage;
    }

    FHitResult Hit;
    // 每组只检查放置接点。展开后的零件由 PlanBlueprint 检查碰撞和支撑。
    const auto Ray = Pawn->TracePlacement(Eye,Aim,Hit,bFreeAlign);
    if (Ray!=EPlacement::Ready && (!Hit.bBlockingHit || PC->HasAuthority())) return Ray;
    R.Eye=Eye;
    R.Aim=Aim;
    R.EndAim=EndAim;
    R.Hit=Hit.ImpactPoint;
    R.Turns=uint8(Turns);
    R.Twist=Twist;
    R.bFreeAlign=bFreeAlign;
    R.Pattern=Pattern;
    R.Layers=Layers;
    R.bMirror=bMirror;
    FBlueprintDesign Design;
    FPiece Anchor;
    FVector Contact;
    auto PlacementResult = Blueprint::FitAssembly(Parts,Hit,Current,R,Anchor,Design,Contact,State->GetBuildingGrid(),
        PC->HasAuthority() ? nullptr : &Out.Snap);
    if (PlacementResult!=EPlacement::Ready)
    {
        if (!PC->HasAuthority() && R.TargetId && PlacementResult==EPlacement::NeedSupport)
        {
            // 命中钻损表面但找不到吸附点，保留当前朝向的红色组合。
            const FTransform Frame(Anchor.Floor.GetRotation(),Hit.ImpactPoint);
            for (const auto& P : Design.Parts) Out.Skipped.Add_GetRef(P).Floor = Frame;
        }
        return Ray==EPlacement::Ready ? PlacementResult : Ray;
    }

    // 只把已对齐的设计投到现场绘制红框，不计入可施工清单和报价。
    const auto ShowRejected = [&](const FVector& Offset)
    {
        auto Floor = Anchor.Floor;
        Floor.SetLocation(Anchor.Floor.TransformPosition(Offset));
        for (const auto& P : Design.Parts) Out.Skipped.Add_GetRef(P).Floor = Floor;
    };
    TArray<FVector> Locations;
    PlacementResult = Ray==EPlacement::Ready ? Offsets(Design,Anchor,Hit,R,Locations,Area) : Ray;
    if (PlacementResult!=EPlacement::Ready)
    {
        ShowRejected(FVector::ZeroVector);
        return PlacementResult;
    }
    auto Remaining = Bag->GetSnapshot().Stock;
    // 首组直接读取现场。只有后续组合需要前面已通过的成员，现场前缀始终不变。
    TArray<FPiece> Staged;
    EPlacement Failure = EPlacement::NoChange;
    for (int32 I=0; I<Locations.Num(); ++I)
    {
        if (!Area.Contains(Contact + Anchor.Floor.TransformVectorNoScale(Locations[I])))
        {
            Failure = EPlacement::TooFar;
            Out.RecordSkip(Failure);
            if (!PC->HasAuthority()) ShowRejected(Locations[I]);
            continue;
        }
        FConstructionPlan Unit;
        FBlueprintDesign Shifted;
        FPiece Seat = Anchor;
        if (!Seat.Id)
            Seat.Floor.SetLocation(Anchor.Floor.TransformPosition(Locations[I]));
        else if (!Locations[I].IsZero())
        {
            Shifted = Design;
            for (auto& P : Shifted.Parts)
                if (!Module::SetCenter(P,P.Pose().GetLocation()+Locations[I]))
                {
                    ShowRejected(Locations[I]);
                    return EPlacement::Limit;
                }
        }
        const auto& Scene = Staged.IsEmpty() ? Parts : Staged;
        const auto& Layout = Shifted.Parts.IsEmpty() ? Design : Shifted;
        PlacementResult=PlanBlueprint(*GetWorld(),Scene,Layout,Seat,Unit,State->GetBuildingGrid());
        if (PlacementResult==EPlacement::Overload)
        {
            // 超载拒绝本次拖放，不能只提交前面已报价的组合。
            auto Snap = MoveTemp(Out.Snap);
            Out = {};
            Out.Snap = MoveTemp(Snap);
            Out.Problem = Unit.Problem;
            Out.RecordSkip(PlacementResult,Locations.Num());
            if (PC->IsLocalController())
                for (const auto& Offset : Locations) ShowRejected(Offset);
            return PlacementResult;
        }
        if (PlacementResult!=EPlacement::Ready)
        {
            if (PlacementResult!=EPlacement::NoChange) Failure=PlacementResult;
            if (Unit.Built.Num()==Design.Parts.Num()) Out.Skipped.Append(MoveTemp(Unit.Built));
            else ShowRejected(Locations[I]);
            Out.RecordSkip(PlacementResult);
            if (!Out.Problem) Out.Problem = Unit.Problem;
            if (Out.OccupiedHint.IsEmpty()) Out.OccupiedHint = MoveTemp(Unit.OccupiedHint);
            continue;
        }
        if (!GH::Stock::ReserveGroup(Remaining,Unit.Added,Out.Cost))
        {
            Out.Shortage=Locations.Num()-I;
            if (!PC->HasAuthority())
                for (int32 J=I; J<Locations.Num(); ++J) ShowRejected(Locations[J]);
            Failure=EPlacement::Shortage;
            break;
        }
        R.PartitionDigest=HashCombineFast(R.PartitionDigest,GetTypeHash(I+1));
        if (Unit.ReusedCount)
        {
            R.PartitionDigest=HashCombineFast(R.PartitionDigest,Unit.ReuseDigest);
            Out.ReusedCount+=Unit.ReusedCount;
        }
        if (I+1 < Locations.Num())
        {
            if (Staged.IsEmpty()) Staged = Parts;
            Staged.Append(Unit.Added);
        }
        Out.Added.Append(MoveTemp(Unit.Added));
    }
    Out.Built=Out.Added;
    return Out.Added.IsEmpty() ? Failure : EPlacement::Ready;
}

EPlacement UGHBlueprintComponent::Decide(const FGHBuildRequest& Request,int32& PieceId)
{
    auto* Bag=GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    auto* State=GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!GetOwner()->HasAuthority() || !State || !State->GetHomeScene() || !Bag || Size ||
        Request.BlueprintId!=Key || Bag->GetSnapshot().Revision!=Request.InventoryRevision)
        return EPlacement::Stale;
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    const auto Result=Preview(Request.Eye,Request.Aim,Request.Turns,Request.bMirror,Plan,Actual,Request.EndAim,
        Request.FaceOffset,Request.Twist,Request.bFreeAlign,Request.Pattern,Request.Layers);
    if (Result!=EPlacement::Ready) return Result;
    if (!Actual.Hit.Equals(Request.Hit,1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.))
        return EPlacement::Stale;
    Actual.Hit=Request.Hit;
    Actual.ExpectedFloor=Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual,&Request,0)) return EPlacement::Stale;
    auto* PC = Cast<APlayerController>(GetOwner());
    auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    return Pawn ? Pawn->CommitPlacement(Actual,Plan,PieceId) : EPlacement::Stale;
}
