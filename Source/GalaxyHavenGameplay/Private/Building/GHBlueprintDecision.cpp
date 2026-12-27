#include "Building/GHBlueprintComponent.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHConstruction.h"
#include "Building/GHDragPlane.h"
#include "Building/GHStockSelection.h"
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
        FBlueprintDesign Layout;
        if (Length<=0 || !DecodeBlueprint(MakeArrayView(Bytes).Left(Length),Layout))
            return Reject(EPlacement::Invalid);
        if (Layout.Parts.Num()>Construction::MaxPieces) return Reject(EPlacement::Limit);
        Entry.Layout = MakeShared<Blueprint::FLayout>(MoveTemp(Layout));
    }
    FRefitSource Source;
    if (Count)
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->Structures().Revision()!=Revision || State->Home().Revision()!=Terrain)
            return Reject(EPlacement::Stale);
        Reader.Seek(Length);
        Source = {{},Base,Revision,Terrain};
        for (int32 I=0; I<Count; ++I) Reader << Source.Ids.AddDefaulted_GetRef();
        FBlueprintDesign Actual;
        const auto Check = CaptureBlueprint(State->Structures().Pieces(),Source.Ids,Base,Actual,nullptr,State->Structures().Grid());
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
    EPlacement Offsets(TConstArrayView<FPiece> Fitted,const FPiece& Anchor,const FHitResult& Hit,
        FGHBuildRequest& R,TArray<FVector>& Result,const FBuildArea& Area,FBox& Centers)
    {
        if (R.EndAim.IsZero()) { Result.Add(FVector::ZeroVector); return EPlacement::Ready; }
        if (!R.EndAim.IsNormalized() || R.Pattern==EGHBuildPattern::Span) return EPlacement::Invalid;
        FBox Bounds(ForceInit);
        for (const auto& P : Fitted)
        {
            const auto Center = P.Pose().GetLocation();
            Centers += Center;
            Bounds += Module::SolidBounds(P).ShiftBy(Center);
        }
        const auto Size = Bounds.GetSize();
        // 在重力坐标系中按接触面的主轴展开，岩壁也能沿竖直方向拖建。
        const auto Normal = Anchor.Floor.InverseTransformVectorNoScale(Hit.ImpactNormal).GetAbs();
        const int32 W = Normal.Z>Normal.X && Normal.Z>Normal.Y ? 2 : Normal.X>Normal.Y ? 0 : 1;
        const auto Start = Anchor.Floor.InverseTransformVectorNoScale(R.Eye-R.Hit);
        const auto Dir = Anchor.Floor.InverseTransformVectorNoScale(R.EndAim);
        if (FMath::Abs(Dir[W])<.00001 || Size.GetMin()<=0.) return EPlacement::Miss;
        const double T = -Start[W]/Dir[W];
        if (T<=0.) return EPlacement::Miss;
        if (T>Area.TraceLengthCm()) return EPlacement::TooFar;
        const auto Delta = Start+Dir*T;
        const Construction::FDragPlane Plane(W, Size, Dir[W]);
        if (FMath::Abs(Delta[Plane.U])>Size[Plane.U]*Construction::MaxPieces ||
            FMath::Abs(Delta[Plane.V])>Size[Plane.V]*Construction::MaxPieces) return EPlacement::Limit;
        const auto Grid = Plane.Plan(R, Delta, {Construction::MaxPieces, Fitted.Num()});
        if (!Grid.count) return EPlacement::Limit;
        Result.Reserve(Grid.count);
        for (int32 I = 0; I < Grid.count; ++I)
            Result.Add(Plane.Offset(Grid[I]));
        return EPlacement::Ready;
    }
}

EPlacement UGHBlueprintComponent::Preview(FVector Eye,FVector Aim,int32 Turns,bool bMirror,
    FConstructionPlan& Out,FGHBuildRequest& R,FVector EndAim,FIntPoint FaceOffset,
    FQuat Twist,bool bFreeAlign,EGHBuildPattern Pattern,int32 Layers,FGHStockPayment* Payment) const
{
    Out = {};
    R = {};
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Pawn || !Bag || !State || !State->Structures().IsReady() || !Key.IsValid() || Designs.IsEmpty())
        return EPlacement::Stale;
    Blueprint::FPlacement Current(*Designs.Last().Layout);
    R.FaceOffset = FaceOffset;
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FPreview BaselinePreview{{},EGHBuildAction::Blueprint,Pattern,Out,R,State->Structures().Pieces().Num()};
#endif
    if (!R.ValidOffset() || Turns<0 || Turns>=24 || Twist.ContainsNaN() || !Twist.IsNormalized() ||
        Layers<1 || Layers>Construction::MaxSide || Pattern>EGHBuildPattern::Volume ||
        (Layers!=1 && Pattern!=EGHBuildPattern::Volume)) return EPlacement::Invalid;
    R.Action=EGHBuildAction::Blueprint;
    R.BlueprintId=Key;
    R.InventoryRevision=Bag->GetSnapshot().Revision;
    CapturePlacementVersions(R,*State,*GetWorld());
    const auto& Parts = State->Structures().Pieces();
    const auto Area = Pawn->Construction().GetBuildArea();
    if (Refit.Ids.Num())
    {
        if (Refit.Revision!=R.Revision || Refit.Terrain!=R.TerrainRevision) return EPlacement::Stale;
        R.Aim=FVector::UpVector;
        R.TargetId=Refit.Base;
        const auto PlacementResult = Blueprint::PlanRefit(*GetWorld(),Parts,Current,Refit.Ids,Refit.Base,
            Refit.Revision,Bag->GetSnapshot().Stock,Out);
        if (PlacementResult!=EPlacement::Ready) return PlacementResult;
        // 现场改组会撤下或移动已有构件，源件及改动后的构件都必须在施工区内。
        const auto TooFar = [&](const FPiece& P)
        {
            return !Area.Contains(P.Pose().GetLocation());
        };
        for (int32 Id : Refit.Ids)
        {
            const int32 I = Algo::BinarySearchBy(Parts,Id,&FPiece::Id);
            if (I == INDEX_NONE) return EPlacement::Stale;
            if (TooFar(Parts[I])) return EPlacement::TooFar;
        }
        if (Out.Added.ContainsByPredicate(TooFar) || Out.Updated.ContainsByPredicate(TooFar))
            return EPlacement::TooFar;
        return Out.Cost.HasCharge() ? Construction::PaymentStatus(Bag->PrepareConstruction(Out.Cost,Payment)) : EPlacement::Ready;
    }

    FHitResult Hit;
    // 每组只检查放置接点。展开后的零件由 PlanBlueprint 检查碰撞和支撑。
    const auto Ray = Pawn->Construction().TracePlacement(Eye,Aim,Hit,bFreeAlign);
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
    Current.bMirror = bMirror;
    TArray<FPiece> Fitted;
    FPiece Anchor;
    FVector Contact;
    auto PlacementResult = Blueprint::FitAssembly(Parts,Hit,Current,R,Anchor,Fitted,Contact,State->Structures().Grid(),
        PC->HasAuthority() ? nullptr : &Out.Snap);
    if (PlacementResult!=EPlacement::Ready)
    {
        if (!PC->HasAuthority() && R.TargetId && PlacementResult==EPlacement::NeedSupport)
        {
            // 命中钻损表面但找不到吸附点，保留当前朝向的红色组合。
            const FTransform Frame(Anchor.Floor.GetRotation(),Hit.ImpactPoint);
            for (const auto& P : Fitted) Out.Skipped.Add_GetRef(P).Floor = Frame;
        }
        return Ray==EPlacement::Ready ? PlacementResult : Ray;
    }

    // 只把已对齐的设计投到现场绘制红框，不计入可施工清单和报价。
    const auto ShowRejected = [&](const FVector& Offset)
    {
        auto Floor = Anchor.Floor;
        Floor.SetLocation(Anchor.Floor.TransformPosition(Offset));
        for (const auto& P : Fitted) Out.Skipped.Add_GetRef(P).Floor = Floor;
    };
    TArray<FVector> Locations;
    FBox Centers(ForceInit);
    PlacementResult = Ray==EPlacement::Ready ? Offsets(Fitted,Anchor,Hit,R,Locations,Area,Centers) : Ray;
    if (PlacementResult!=EPlacement::Ready)
    {
        ShowRejected(FVector::ZeroVector);
        return PlacementResult;
    }
    TConstArrayView<int32> Remaining = Bag->GetSnapshot().Stock;
    GH::Stock::FGroupQuote Quote;
    GH::Stock::FCounts Reserved;
    // 现场只读，后续组合还可复用和承接已通过报价的成员。
    FPendingParts Accepted{Out.Added,{}};
    Current.Fitted = Fitted;
    FPiece Seat = Anchor;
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
        if (Seat.Id)
        {
            // 同一平移下各轴极值来自原中心范围。越界仍拒绝整次操作。
            Current.Shift = Locations[I];
            if (!Current.Shift.IsZero() && (!Module::ValidCenter(Centers.Min+Current.Shift) ||
                !Module::ValidCenter(Centers.Max+Current.Shift)))
            {
                ShowRejected(Current.Shift);
                return EPlacement::Limit;
            }
        }
        else Seat.Floor.SetLocation(Anchor.Floor.TransformPosition(Locations[I]));
        PlacementResult=PlanBlueprint(*GetWorld(),Parts,Current,Seat,Unit,State->Structures().Grid(),
            Out.Added.IsEmpty() ? nullptr : &Accepted);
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
            auto& Rejected = Unit.BlueprintDraft.IsEmpty() ? Unit.Added : Unit.BlueprintDraft;
            if (Rejected.Num()==Fitted.Num()) Out.Skipped.Append(MoveTemp(Rejected));
            else ShowRejected(Locations[I]);
            Out.RecordSkip(PlacementResult);
            if (!Out.Problem) Out.Problem = Unit.Problem;
            if (Out.OccupiedHint.IsEmpty()) Out.OccupiedHint = MoveTemp(Unit.OccupiedHint);
            continue;
        }
        if (!Quote.Plan(Remaining,Unit.Added,Out.Cost))
        {
            Out.Shortage=Locations.Num()-I;
            if (!PC->HasAuthority())
                for (int32 J=I; J<Locations.Num(); ++J) ShowRejected(Locations[J]);
            Failure=EPlacement::Shortage;
            break;
        }
        Quote.Apply(Unit.Added);
        R.PartitionDigest=HashCombineFast(R.PartitionDigest,GetTypeHash(I+1));
        if (Unit.ReusedCount)
        {
            R.PartitionDigest=HashCombineFast(R.PartitionDigest,Unit.ReuseDigest);
            Out.ReusedCount+=Unit.ReusedCount;
        }
        Out.Added.Append(MoveTemp(Unit.Added));
        if (I+1 < Locations.Num())
        {
            Reserved = Quote.Remaining;
            Remaining = MakeArrayView(Reserved.data(),GH::Stock::SlotCount);
            Accepted.Grid.Update(Out.Added,{});
        }
    }
    return Out.Added.IsEmpty() ? Failure : EPlacement::Ready;
}

EPlacement UGHBlueprintComponent::Decide(const FGHBuildRequest& Request,int32& PieceId)
{
    auto* Bag=GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    auto* State=GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!GetOwner()->HasAuthority() || !State || !State->Home().Scene() || !Bag || Size ||
        Request.BlueprintId!=Key || Bag->GetSnapshot().Revision!=Request.InventoryRevision)
        return EPlacement::Stale;
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    FGHStockPayment Payment;
    const auto Result=Preview(Request.Eye,Request.Aim,Request.Turns,Request.bMirror,Plan,Actual,Request.EndAim,
        Request.FaceOffset,Request.Twist,Request.bFreeAlign,Request.Pattern,Request.Layers,&Payment);
    if (Result!=EPlacement::Ready) return Result;
    if (!Actual.Hit.Equals(Request.Hit,1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.))
        return EPlacement::Stale;
    Actual.Hit=Request.Hit;
    Actual.ExpectedFloor=Request.ExpectedFloor;
    if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Actual,&Request,0)) return EPlacement::Stale;
    // 改建预演已核对返料空间。普通组合只做过逐组择料，在此结算实际接受的整批。
    if (Refit.Ids.IsEmpty() && Plan.Cost.HasCharge())
    {
        const auto CostStatus = Construction::PaymentStatus(Bag->PrepareConstruction(Plan.Cost,&Payment));
        if (CostStatus != EPlacement::Ready) return CostStatus;
    }
    auto* PC = Cast<APlayerController>(GetOwner());
    auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    return Pawn ? Pawn->Construction().CommitPlacement(Actual,Plan,MoveTemp(Payment),PieceId) : EPlacement::Stale;
}
