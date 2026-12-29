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
#include "Building/GHRigidPlacement.h"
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
        if (!Layout.FitsConstruction()) return Reject(EPlacement::Limit);
        Entry.Layout = MakeShared<Blueprint::FLayout>(MoveTemp(Layout));
    }
    FRefitSource Source;
    if (Count)
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || State->Planet().Structures().Revision()!=Revision || State->Planet().Revision()!=Terrain)
            return Reject(EPlacement::Stale);
        Reader.Seek(Length);
        Source = {{},Base,Revision,Terrain};
        for (int32 I=0; I<Count; ++I) Reader << Source.Ids.AddDefaulted_GetRef();
        FBlueprintDesign Actual;
        const auto Check = CaptureBlueprint(State->Planet().Structures().Pieces(),Source.Ids,Base,Actual,nullptr,State->Planet().Structures().Grid());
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
    EPlacement PlanOffsets(TConstArrayView<FPiece> Fitted,const FPiece& Anchor,const FHitResult& Hit,
        FGHBuildRequest& R,Construction::FDragPlane& Plane,const FBuildArea& Area,FBox& Centers)
    {
        if (R.Drag == FGHDragRay{}) return EPlacement::Ready;
        if (!R.Drag.Valid() || R.Pattern==EGHBuildPattern::One || R.Pattern==EGHBuildPattern::Span) return EPlacement::Invalid;
        FBox Bounds(ForceInit);
        int32 Boxes = 0;
        for (const auto& P : Fitted)
        {
            Boxes += P.BoxCount();
            const auto Center = P.Pose().GetLocation();
            Centers += Center;
            Bounds += Module::SolidBounds(P).ShiftBy(Center);
        }
        // 组合按重力坐标系的外接尺寸计步，选面和方材共用同一套投影。
        const auto Normal = Anchor.Floor.InverseTransformVectorNoScale(Hit.ImpactNormal).GetAbs();
        const int32 Axis = Normal.Z>Normal.X && Normal.Z>Normal.Y ? 2 : Normal.X>Normal.Y ? 0 : 1;
        return Plane.Plan(R,Anchor.Floor,Bounds.GetSize(),Axis,Area,{Construction::MaxPieces,Boxes});
    }
}

EPlacement UGHBlueprintComponent::Preview(FVector Eye,FVector Aim,int32 Turns,bool bMirror,
    FConstructionPlan& Out,FGHBuildRequest& R,FGHDragRay Drag,FGHGrip Grip,
    FQuat Twist,EGHBuildPattern Pattern,int32 Layers,int32 PreviousEnd,FGHStockPayment* Payment,const FQuat* Heading) const
{
    Out = {};
    R = {};
    const auto* PC = Cast<APlayerController>(GetOwner());
    const auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!Pawn || !Bag || !State || !State->Planet().Structures().IsReady() || !Key.IsValid() || Designs.IsEmpty())
        return EPlacement::Stale;
    Blueprint::FPlacement Current(*Designs.Last().Layout);
    R.Grip = Grip;
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FPreview BaselinePreview{{},EGHBuildAction::Blueprint,Pattern,Out,R,State->Planet().Structures().Pieces().Num()};
#endif
    if (!Grip.Valid() || (Grip != FGHGrip{} && !Refit.Ids.IsEmpty()) ||
        Turns<0 || Turns>=24 || Twist.ContainsNaN() || !Twist.IsNormalized() ||
        Layers<1 || Layers>Construction::MaxSide || Pattern>EGHBuildPattern::Volume ||
        (Layers!=1 && Pattern!=EGHBuildPattern::Volume)) return EPlacement::Invalid;
    R.Action=EGHBuildAction::Blueprint;
    R.BlueprintId=Key;
    R.InventoryRevision=Bag->GetSnapshot().Revision;
    CapturePlacementVersions(R,*State,*GetWorld());
    const auto& Parts = State->Planet().Structures().Pieces();
    const auto Area = Pawn->Construction().GetBuildArea();
    Current.Area = &Area;
    if (Refit.Ids.Num())
    {
        if (Refit.Revision!=R.Revision || Refit.Terrain!=R.TerrainRevision) return EPlacement::Stale;
        R.Aim=FVector::UpVector;
        R.TargetId=Refit.Base;
        // 先检查原位改组的来源。移动后的范围与普通组合一起在展开时检查。
        auto* Scene = State->Planet().Scene();
        for (int32 Id : Refit.Ids)
        {
            const int32 I = Algo::BinarySearchBy(Parts,Id,&FPiece::Id);
            if (I == INDEX_NONE) return EPlacement::Stale;
            if (!Area.Contains(Parts[I].Pose().GetLocation())) return EPlacement::TooFar;
            if (!Module::EnsurePart(Scene,Parts[I])) return EPlacement::Pending;
        }
        const auto PlacementResult = Blueprint::PlanRefit(*GetWorld(),Parts,Current,Refit.Ids,Refit.Base,
            Refit.Revision,Bag->GetSnapshot().Stock,Out);
        if (PlacementResult!=EPlacement::Ready) return PlacementResult;
        return Out.Cost.HasCharge() ? Construction::PaymentStatus(Bag->PrepareConstruction(Out.Cost,Payment)) : EPlacement::Ready;
    }

    FHitResult Hit;
    // 接点由射线校验，展开后的构件由 PlanBlueprint 检查范围、碰撞和支撑。
    R.SnapEnds.X = PreviousEnd;
    const auto Ray = Pawn->Construction().TracePlacement(Eye,Aim,Hit,R.SnapEnds.X);
    if (Ray!=EPlacement::Ready && (!Hit.bBlockingHit || PC->HasAuthority())) return Ray;
    R.Eye=Eye;
    R.Aim=Aim;
    R.Drag=Drag;
    R.Hit=Hit.ImpactPoint;
    R.Turns=uint8(Turns);
    R.Twist=Twist;
    R.Pattern=Pattern;
    R.Layers=Layers;
    R.bMirror=bMirror;
    Current.bMirror = bMirror;
    TArray<FPiece> Fitted;
    FPiece Anchor;
    Module::FPlacementSeats Seats(R);
    const auto* Grid = State->Planet().Structures().Grid();
    auto PlacementResult = Blueprint::FitAssembly(Parts,Hit,Current,R,Anchor,Fitted,Seats,Grid,Heading);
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

    // 候选共用已旋转的成员，只改变整组平移。整组复用、碰撞与支撑均通过后才报价。
    Current.Fitted = Fitted;
    FConstructionPlan First;
    const bool bDrag = Drag != FGHDragRay{};
    const auto FirstResult = Seats.Select(R,First,[&](const Module::FPlacementSeat& Pick, FConstructionPlan& Trial)
    {
        if (bDrag || Ray != EPlacement::Ready) return Ray;
        if (!Area.Contains(Pick.Match.Point)) return EPlacement::TooFar;
        Anchor.Floor = Pick.Floor;
        Current.Shift = Pick.Offset;
        return PlanBlueprint(*GetWorld(),Parts,Current,Anchor,Trial,Grid);
    });
    if (!Seats.Items.IsValidIndex(R.Grip.Seat)) return EPlacement::Stale;
    const auto& Chosen = Seats.Items[R.Grip.Seat];
    const auto& Match = Chosen.Match;
    Anchor.Floor = Chosen.Floor;
    Current.Shift = FVector::ZeroVector;
    for (auto& Part : Fitted)
        if (!Module::SetCenter(Part,FVector(Part.LocalCm)+Part.SubCm+Chosen.Offset)) return EPlacement::Limit;
    R.ExpectedFloor = Anchor.Floor.GetLocation();
    R.LocalCm = Fitted[0].LocalCm;
    Out.SetGrip(Match,R);
    // 只把已对齐的设计投到现场绘制红框，不计入可施工清单和报价。
    const auto ShowRejected = [&](const FVector& Offset)
    {
        auto Floor = Anchor.Floor;
        Floor.SetLocation(Anchor.Floor.TransformPosition(Offset));
        for (const auto& P : Fitted) Out.Skipped.Add_GetRef(P).Floor = Floor;
    };
    Construction::FDragPlane Plane;
    FBox Centers(ForceInit);
    PlacementResult = Ray==EPlacement::Ready ? PlanOffsets(Fitted,Anchor,Hit,R,Plane,Area,Centers) : Ray;
    Out.Drag = Plane.Drag;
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
    FPiece Seat = Anchor;
    EPlacement Failure = EPlacement::NoChange;
    for (int32 I=0; I<Plane.Num(); ++I)
    {
        const auto Offset = Plane.Offset(I);
        if (!Area.Contains(Match.Point + Anchor.Floor.TransformVectorNoScale(Offset)))
        {
            Failure = EPlacement::TooFar;
            Out.RecordSkip(Failure);
            if (!PC->HasAuthority()) ShowRejected(Offset);
            continue;
        }
        FConstructionPlan Unit;
        if (Seat.Id)
        {
            // 同一平移下各轴极值来自原中心范围。越界仍拒绝整次操作。
            Current.Shift = Offset;
            if (!Current.Shift.IsZero() && (!Module::ValidCenter(Centers.Min+Current.Shift) ||
                !Module::ValidCenter(Centers.Max+Current.Shift)))
            {
                ShowRejected(Current.Shift);
                return EPlacement::Limit;
            }
        }
        else Seat.Floor.SetLocation(Anchor.Floor.TransformPosition(Offset));
        if (bDrag)
            PlacementResult = PlanBlueprint(*GetWorld(),Parts,Current,Seat,Unit,Grid,
                Out.Added.IsEmpty() ? nullptr : &Accepted);
        else
        {
            Unit = MoveTemp(First);
            PlacementResult = FirstResult;
        }
        if (PlacementResult==EPlacement::Overload || PlacementResult==EPlacement::Pending)
        {
            // 超载或现场未就绪时拒绝本次拖放，不能只提交前面已报价的组合。
            Out = {};
            Out.Drag = Plane.Drag;
            Out.SetGrip(Match,R);
            Out.Problem = Unit.Problem;
            Out.RecordSkip(PlacementResult,Plane.Num());
            if (PC->IsLocalController())
                for (int32 J=0; J<Plane.Num(); ++J) ShowRejected(Plane.Offset(J));
            return PlacementResult;
        }
        if (PlacementResult!=EPlacement::Ready)
        {
            if (PlacementResult!=EPlacement::NoChange) Failure=PlacementResult;
            auto& Rejected = Unit.BlueprintDraft.IsEmpty() ? Unit.Added : Unit.BlueprintDraft;
            if (Rejected.Num()==Fitted.Num()) Out.Skipped.Append(MoveTemp(Rejected));
            else ShowRejected(Offset);
            Out.RecordSkip(PlacementResult);
            if (!Out.Problem) Out.Problem = Unit.Problem;
            if (Out.OccupiedHint.IsEmpty()) Out.OccupiedHint = MoveTemp(Unit.OccupiedHint);
            continue;
        }
        if (!Quote.Plan(Remaining,Unit.Added,Out.Cost))
        {
            Out.Shortage=Plane.Num()-I;
            if (!PC->HasAuthority())
                for (int32 J=I; J<Plane.Num(); ++J) ShowRejected(Plane.Offset(J));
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
        if (I+1 < Plane.Num())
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
    if (!GetOwner()->HasAuthority() || !State || !State->Planet().Scene() || !Bag || Size ||
        Request.BlueprintId!=Key || Bag->GetSnapshot().Revision!=Request.InventoryRevision)
        return EPlacement::Stale;
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    FGHStockPayment Payment;
    const auto Result=Preview(Request.Eye,Request.Aim,Request.Turns,Request.bMirror,Plan,Actual,Request.Drag,
        Request.Grip,Request.Twist,Request.Pattern,Request.Layers,Request.SnapEnds.X,&Payment);
    if (Result!=EPlacement::Ready) return Result;
    if (!Actual.Hit.Equals(Request.Hit,1.) || !Actual.ExpectedFloor.Equals(Request.ExpectedFloor,1.))
        return EPlacement::Stale;
    Actual.Hit=Request.Hit;
    Actual.ExpectedFloor=Request.ExpectedFloor;
    if (!Request.MatchesIntent(MoveTemp(Actual))) return EPlacement::Stale;
    // 改建预演已核对返料空间。普通组合只做过逐组择料，在此结算实际接受的整批。
    if (Refit.Ids.IsEmpty() && Plan.Cost.HasCharge())
    {
        const auto CostStatus = Construction::PaymentStatus(Bag->PrepareConstruction(Plan.Cost,&Payment));
        if (CostStatus != EPlacement::Ready) return CostStatus;
    }
    auto* PC = Cast<APlayerController>(GetOwner());
    auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
    return Pawn ? Pawn->Construction().CommitPlacement(Request,Plan,MoveTemp(Payment),PieceId) : EPlacement::Stale;
}
