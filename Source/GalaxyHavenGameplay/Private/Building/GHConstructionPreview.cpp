#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"

using namespace GH::Building;

namespace GH::Building::Construction
{
    // 拖建逐格核对实际位置。跨接的两端都在施工球内时，中间各段也必然在球内。
    static EPlacement CheckWorld(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts,
        const FGHBuildTuning& Settings, FPiece& Part, FText& OccupiedHint)
    {
        const auto& World = *Pawn.GetWorld();
        return Validation::CheckSpace(World,Parts,Part,Settings,{},
            !Pawn.HasAuthority() && OccupiedHint.IsEmpty() ? &OccupiedHint : nullptr);
    }

    // 按同一射线平面求线、面、体三种手势的局部格数。数量限额在展开前验证。
    EPlacement Repeat(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, FPiece Origin,
        const FGHInventorySnapshot& Bag, FGHBuildRequest& R, FConstructionPlan& Plan)
    {
        const auto Frame = Module::Orientation(Origin);
        // 用方材自身三根轴计步。接触面的主法线决定叠层轴，旋转后仍精确贴边。
        const int32 NormalAxis = Origin.GuideAxis == INDEX_NONE ? 2 : Origin.GuideAxis;
        if (NormalAxis < 0 || NormalAxis > 2) return EPlacement::Invalid;
        FVector N = FVector::ZeroVector;
        N[NormalAxis] = 1.;
        const auto LocalNormal = Frame.UnrotateVector(N).GetAbs();
        const int32 Axis = LocalNormal.Z >= FMath::Max(LocalNormal.X,LocalNormal.Y) ? 2 :
            (LocalNormal.X > LocalNormal.Y ? 0 : 1);
        const int32 U = Axis == 0 ? 1 : 0, V = Axis == 2 ? 1 : 2;
        const FVector Size = Module::Extent(Origin)*2.;
        const FVector Start = Origin.Pose().InverseTransformVectorNoScale(R.Eye-R.Hit);
        const FVector Dir = Origin.Pose().InverseTransformVectorNoScale(R.EndAim);
        if (FMath::Abs(Dir[Axis]) < 1.e-6 || Size.GetMin() <= 0.) return EPlacement::Miss;
        const double T = -Start[Axis]/Dir[Axis];
        const auto Area = Pawn.Construction().GetBuildArea();
        if (T <= 0. || T > Area.TraceLengthCm()) return EPlacement::TooFar;
        const FVector Delta = Start+T*Dir;
        R.EndOffset = {FMath::RoundToInt32(Delta[U]/Size[U]), FMath::RoundToInt32(Delta[V]/Size[V])};
        auto& End = R.EndOffset;
        if (R.Pattern == EGHBuildPattern::Line)
        {
            if (FMath::Abs(End.X) >= FMath::Abs(End.Y)) End.Y = 0;
            else End.X = 0;
        }
        const int32 Width = FMath::Abs(End.X)+1, Depth = FMath::Abs(End.Y)+1;
        const int64 Total = int64(Width)*Depth*R.Layers;
        if (Width > MaxSide || Depth > MaxSide || Total > MaxPieces || Origin.Id > MAX_int32 - Total) return EPlacement::Limit;
        const auto Settings = Tuning(*Pawn.GetWorld());
        const int32 Count = Bag.StockCount(Origin.Spec.Material,Origin.Spec.Shape);
        const double Sign = Dir[Axis] < 0. ? 1. : -1.;
        EPlacement Failure = EPlacement::NoChange;
        for (int32 K = 0; K < R.Layers; ++K)
        for (int32 J = 0; J < Depth; ++J)
        for (int32 I = 0; I < Width; ++I)
        {
            FVector Offset = FVector::ZeroVector;
            Offset[U] = I*FMath::Sign(End.X)*Size[U];
            Offset[V] = J*FMath::Sign(End.Y)*Size[V];
            Offset[Axis] = Sign*K*Size[Axis];
            Offset = Frame.RotateVector(Offset);
            auto Part = Origin;
            if (Plan.Shortage)
            {
                Part.Floor.AddToTranslation(Origin.Floor.TransformVectorNoScale(Offset));
                Plan.Skipped.Add(Part);
                continue;
            }
            Part.Id += Plan.Added.Num();
            Part.HostId = Part.LinkId = 0;
            Part.ExtraSupports.Reset();
            Part.GuideAxis = INDEX_NONE;
            // 岩壁上的上一层也可能独立接地。各格沿同一坐标轴展开，最后统一判断连通性。
            if (Origin.GroundModule())
            {
                Part.Floor.SetLocation(Origin.Floor.TransformPosition(Offset));
                Part.FloorId = Part.Id;
            }
            else if (!Module::SetCenter(Part,FVector(Origin.LocalCm)+Origin.SubCm+Offset))
                return EPlacement::Limit;
            // 每个格只生成一次，同批查重和接点在整批展开后统一计算。
            const auto Status = Area.Contains(Part.Pose().GetLocation()) ?
                CheckWorld(Pawn,Parts,Settings,Part,Plan.OccupiedHint) : EPlacement::TooFar;
            if (Status != EPlacement::Ready)
            {
                Failure = Status;
                Plan.Skipped.Add(Part);
                Plan.RecordSkip(Status);
                continue;
            }
            if (Plan.Added.Num() >= Count)
            {
                Plan.Shortage = int32(Total)-Plan.Added.Num()-Plan.SkippedCount;
                Failure = EPlacement::Shortage;
                if (Pawn.HasAuthority()) return Plan.Added.IsEmpty() ? Failure : EPlacement::Ready;
                Plan.Skipped.Add(Part);
                continue;
            }
            Plan.Added.Add(MoveTemp(Part));
        }
        return Plan.Added.IsEmpty() ? Failure : EPlacement::Ready;
    }

    static const FPiece* SpanPoint(const TArray<FPiece>& Parts, const FHitResult& Hit, FVector& Point,
        Module::FSnapGuide* Guide = nullptr)
    {
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) return nullptr;
        const auto& Host = Parts[Box->PieceIndex];
        return Host.Fixed() && Host.Owns(Box) && Module::SnapPoint(Host,Hit.ImpactPoint,Hit.ImpactNormal,Point,Guide)
            ? &Host : nullptr;
    }

    EPlacement Span(const TArray<FPiece>& Parts, const FGHInventorySnapshot& Bag,
        FGHBuildRequest& R, const FHitResult& Start, const FHitResult& End, FConstructionPlan& Plan,
        const FBuildingGrid* Grid, const FBuildArea* Area, Module::FSnapGuide* Guide)
    {
        using namespace GH::Stock;
        FVector A,B;
        const auto* First = SpanPoint(Parts,Start,A);
        const auto* Last = SpanPoint(Parts,End,B,Guide);
        if (!First || !Last || First == Last) return EPlacement::NeedSupport;
        if (Area && (!Area->Contains(A) || !Area->Contains(B))) return EPlacement::TooFar;
        auto Spec = R.Spec;
        FQuat Rotation;
        const FVector Side = !R.Turns && R.Twist.IsIdentity() ? FVector::ZeroVector : First->Floor.TransformVectorNoScale((Module::PlacementRotation(R.Turns,R.Twist)).GetAxisX());
        if (!Module::MeasureSpan(Spec,Rotation,A,B,Start.ImpactNormal,End.ImpactNormal,Side))
            return EPlacement::Invalid;
        const double Length = Module::SpanCm(Spec);
        const auto Lock = R.bAutoStock ? EGHShape::None : Spec.Shape;
        TArray<FSegment> Segments;
        bool bDraft = false;
        if (R.SeamsCm.IsEmpty() && R.SegmentMaterials.IsEmpty())
        {
            if (!PlanSpan(Bag.Stock,Spec.Material,Length,Segments,Lock))
            {
                // 异材库存仅用于测量可编辑的接缝。草稿保持原材质，不能直接成交或自动混用。
                if (Bag.Stock.Num()!=SlotCount || !ValidMaterial(Spec.Material)) return EPlacement::Shortage;
                FCounts Mixed{};
                for (const auto& Row : Module::Catalog())
                    for (uint8 M=1; M<=MaterialCount; ++M)
                        Mixed[Index(Spec.Material,Row.Shape)] += Bag.Stock[Index(M,Row.Shape)];
                if (!PlanSpan({Mixed.data(),SlotCount},Spec.Material,Length,Segments,Lock)) return EPlacement::Shortage;
                bDraft = true;
                R.LengthCm=Length;
                R.SegmentMaterials.Init(Spec.Material,Segments.Num());
                for (int32 I=1; I<Segments.Num(); ++I) R.SeamsCm.Add(Segments[I].StartCm);
            }
        }
        else
        {
            if (!R.SegmentMaterials.IsEmpty() && R.SegmentMaterials.Num() != R.SeamsCm.Num()+1)
                return EPlacement::Invalid;
            auto Remaining = Bag.Stock;
            for (int32 I=0; I<=R.SeamsCm.Num(); ++I)
            {
                const auto Range = SegmentRange(R,Length,I);
                if (!Range.IsValid()) return EPlacement::Invalid;
                const uint8 Mat = R.SegmentMaterials.IsEmpty() ? Spec.Material : R.SegmentMaterials[I];
                const double Need = Range.Size();
                if (!ValidMaterial(Mat)) return EPlacement::Invalid;
                auto Shape = Choose(Remaining,Mat,Need,Lock);
                if (Shape == EGHShape::None)
                {
                    // 仅为缺料预览选一根可容纳该段的毛坯，不生成可提交的用料。
                    FCounts DraftStock;
                    DraftStock.fill(1);
                    Shape = Choose({DraftStock.data(),SlotCount},Mat,Need,Lock);
                    if (Shape == EGHShape::None) return EPlacement::Invalid;
                    bDraft = true;
                    R.LengthCm = Length;
                }
                else --Remaining[Index(Mat,Shape)];
                Segments.Add({Shape,Range.Min,Range.Max});
            }
        }
        if (Segments.IsEmpty() || Segments.Num()>MaxPieces || Parts.Last().Id > MAX_int32-Segments.Num())
            return EPlacement::Limit;
        // 同一跨内所有段共享朝向与接缝，避免各段独立取轴导致截面扭转。
        const FVector Axis = Rotation.GetAxisZ();
        const FVector Across = Rotation.GetAxisX();
        for (int32 I=0; I<Segments.Num(); ++I)
        {
            const auto& Segment = Segments[I];
            FPiece P;
            P.Kind = EPart::Module;
            P.Floor = First->Floor;
            P.FloorId = First->FloorId;
            P.Id = Parts.Last().Id+I+1;
            P.Spec = R.Spec;
            P.Spec.Shape = Segment.Shape;
            if (!R.SegmentMaterials.IsEmpty()) P.Spec.Material = R.SegmentMaterials[I];
            if (!Module::Span(P,A+Axis*Segment.StartCm,A+Axis*Segment.EndCm,Axis,-Axis,Across))
                return EPlacement::Invalid;
            if (bDraft)
            {
                Plan.Skipped.Add(MoveTemp(P));
                continue;
            }
            if (!Plan.Cost.AddPiece(P)) return EPlacement::Invalid;
            Plan.Added.Add(MoveTemp(P));
        }
        if (bDraft)
        {
            Plan.Shortage=1;
            return EPlacement::Shortage;
        }
        Module::AutoLinkBatch(Parts,Plan.Added,Grid);
        if (!Module::Supports(*First,Plan.Added[0]) || !Module::Supports(*Last,Plan.Added.Last()))
            return EPlacement::NeedSupport;
        return EPlacement::Ready;
    }
}

EPlacement UGHConstructionComponent::PreviewSpanPoint(FVector Eye, FVector Aim, FGHBuildRequest& Anchor,
    bool bFreeAlign, Module::FSnapGuide* Guide) const
{
    Anchor = {};
    if (Guide) Guide->Points.Reset();
    FHitResult Hit;
    const auto Ray = TracePlacement(Eye,Aim,Hit,bFreeAlign);
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !Hit.bBlockingHit || !Hit.GetComponent()) return EPlacement::Miss;
    FVector Point;
    const auto* Host = Construction::SpanPoint(State->Structures().Pieces(),Hit,Point,Guide);
    if (!Host && !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) &&
        !Cast<UGHBuildingBox>(Hit.GetComponent())) return EPlacement::Miss;
    Anchor.Pattern = EGHBuildPattern::Span;
    Anchor.bFreeAlign = bFreeAlign;
    Anchor.Eye = Eye;
    Anchor.Aim = Aim;
    Anchor.TargetId = Host ? Host->Id : 0;
    Anchor.Hit = Host ? Point : FVector(Hit.ImpactPoint);
    CapturePlacementVersions(Anchor,*State,*GetWorld());
    if (Ray != EPlacement::Ready) return Ray;
    if (!GetBuildArea().Contains(Anchor.Hit)) return EPlacement::TooFar;
    return Host ? EPlacement::Ready : EPlacement::NeedSupport;
}

EPlacement UGHConstructionComponent::PreviewStock(const FGHBuildRequest& Intent,FConstructionPlan& Plan,
    FGHBuildRequest& R,FText* Hint,FGHStockPayment* Payment) const
{
    Plan = {};
    if (Hint) *Hint = FText::GetEmpty();
    R = {};
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto& Pawn = Character();
    const auto* Controller = Pawn.GetController();
    const auto* Inventory = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Inventory || !State || !State->Structures().IsReady() || State->Home().Revision()<0)
        return EPlacement::Stale;
    const auto& Bag = Inventory->GetSnapshot();
    const auto& Parts = State->Structures().Pieces();
    if (Intent.Eye.ContainsNaN() || Intent.Aim.ContainsNaN() || !Intent.Aim.IsNormalized() ||
        !FMath::IsFinite(Intent.LengthCm) || Intent.LengthCm<0.) return EPlacement::Invalid;

    if (Intent.IsRemoval() || Intent.Action == EGHBuildAction::Shorten)
    {
        FPiece Part;
        auto Status = PreviewDismantle(Intent.Eye,Intent.Aim,Part,R);
        if (Status == EPlacement::TooFar && Part.Kind == EPart::Module && !Part.GroupId)
            Plan.Skipped.Add(MoveTemp(Part));
        if (Status != EPlacement::Ready) return Status;
        R.InventoryRevision = Bag.Revision;
        if (Part.Kind != EPart::Module) return EPlacement::Invalid;
        Status = CheckDismantle(*GetWorld(),Part);
        if (Status != EPlacement::Ready) return Status;
        if (Part.GroupId)
        {
            if (!Intent.IsRemoval()) return EPlacement::Invalid;
            for (const auto& Member : Parts)
                if (Member.GroupId == Part.GroupId && !Member.bRemoved)
                {
                    if (!Plan.Cost.Refund(Member)) return EPlacement::Invalid;
                    Plan.Updated.Add(Member);
                }
        }
        else
        {
            const int32 Index = Part.Body->PieceIndex;
            if (Intent.IsRemoval())
            {
                Plan.Retired.Add(Index);
                if (!Plan.Cost.Refund(Part)) return EPlacement::Invalid;
            }
            else
            {
                R.Action = EGHBuildAction::Shorten;
                R.LengthCm = Intent.LengthCm;
                R.bCutStart = Intent.bCutStart;
                if (R.LengthCm<=0. || !FMath::IsNearlyZero(FMath::Fmod(R.LengthCm,double(Module::PitchCm)),.0001) ||
                    !Module::Shorten(Part,R.bCutStart,R.LengthCm)) return EPlacement::Invalid;
                Status = Module::CheckGround(*GetWorld(),Part);
                if (Status != EPlacement::Ready && Status != EPlacement::NeedSupport) return Status;
                Plan.Updated.Add(Part);
            }
            Status = Construction::CheckCut(Parts,Plan,LoadRules(*GetWorld()));
            if (Status != EPlacement::Ready) return Status;
        }
        if (!Plan.Cost.HasCharge()) return EPlacement::Ready;
        Status = Construction::PaymentStatus(Inventory->PrepareConstruction(Plan.Cost,Payment));
        if (Hint && Status == EPlacement::Shortage) *Hint = INVTEXT("原料背包空间不足");
        return Status;
    }
    const bool bSpan = Intent.Pattern == EGHBuildPattern::Span;
    R.Spec = Intent.Spec;
    if (Intent.bAutoStock && R.Spec.Shape == EGHShape::None) R.Spec.Shape = Module::Catalog()[0].Shape;
    if (Intent.Action != EGHBuildAction::Place || Intent.Turns>=24 || !Intent.ValidOffset() ||
        Intent.Twist.ContainsNaN() || !Intent.Twist.IsNormalized() ||
        Intent.Pattern > EGHBuildPattern::Span || Intent.Layers<1 || Intent.Layers>Construction::MaxSide ||
        (Intent.Layers!=1 && Intent.Pattern!=EGHBuildPattern::Volume) ||
        Intent.SeamsCm.Num()>=Construction::MaxPieces || Intent.SegmentMaterials.Num()>Construction::MaxPieces ||
        (!bSpan && (!Intent.SeamsCm.IsEmpty() || !Intent.SegmentMaterials.IsEmpty())) ||
        (Intent.Pattern!=EGHBuildPattern::One && (!Intent.EndAim.IsNormalized() || Intent.EndAim.ContainsNaN())) ||
        !Module::ValidSpec(R.Spec) || R.Spec.StartCm || R.Spec.EndCm) return EPlacement::Invalid;

    // 首次自动选料即使未命中也要给工具条返回整根长度。跨接按实际端点另行选段。
    R.LengthCm = Intent.LengthCm;
    bool bMissingStock = false;
    if (!bSpan && Intent.bAutoStock)
    {
        const auto Shape = GH::Stock::Choose(Bag.Stock,R.Spec.Material,FMath::Max(double(Module::PitchCm),R.LengthCm));
        if (Shape == EGHShape::None) bMissingStock = R.LengthCm > 0.;
        else
        {
            R.Spec.Shape = Shape;
            if (!R.LengthCm) R.LengthCm = Module::StockCm(Shape);
        }
    }

    FHitResult Hit;
    const bool bPreferEnd = !bSpan && !Intent.bManualRotation && !Intent.Turns && Intent.Twist.IsIdentity();
    const auto Ray = TracePlacement(Intent.Eye,Intent.Aim,Hit,Intent.bFreeAlign,bPreferEnd);
    // 相机命中但超距时，客户端仍计算红框。服务端直接拒绝。
    if (Ray != EPlacement::Ready && (!Hit.bBlockingHit || Pawn.HasAuthority() || bSpan)) return Ray;
    auto Status = Ray;
    R.Eye = Intent.Eye;
    R.Aim = Intent.Aim;
    R.EndAim = Intent.EndAim;
    R.FaceOffset = Intent.FaceOffset;
    R.Hit = Hit.ImpactPoint;
    R.Kind = uint8(EPart::Module);
    R.Pattern = Intent.Pattern;
    R.Turns = Intent.Turns;
    R.Layers = Intent.Layers;
    R.Twist = Intent.Twist;
    R.bFreeAlign = Intent.bFreeAlign;
    R.bManualRotation = Intent.bManualRotation;
    R.bAutoStock = Intent.bAutoStock;
    R.SeamsCm = Intent.SeamsCm;
    R.SegmentMaterials = Intent.SegmentMaterials;
    R.InventoryRevision = Bag.Revision;
    CapturePlacementVersions(R,*State,*GetWorld());
    const auto Settings = Tuning(*GetWorld());
    auto* Guide = Pawn.HasAuthority() ? nullptr : &Plan.Snap;

    if (bSpan)
    {
        FHitResult End;
        Status = TracePlacement(R.Eye,R.EndAim,End,R.bFreeAlign);
        if (Status != EPlacement::Ready) return Status;
        const auto Area = GetBuildArea();
        Status = Construction::Span(Parts,Bag,R,Hit,End,Plan,State->Structures().Grid(),&Area,Guide);
        if (Status != EPlacement::Ready) return Status;
        for (auto& Part : Plan.Added)
        {
            Status = Construction::CheckWorld(Pawn,Parts,Settings,Part,Plan.OccupiedHint);
            if (Status != EPlacement::Ready)
            {
                Plan.Problem = Part.Id;
                return Status;
            }
        }
    }
    else
    {
        auto Spec = R.Spec;
        if (R.LengthCm>0.)
        {
            if (R.LengthCm>Module::Catalog().Last().Size.Z || !FMath::IsNearlyZero(FMath::Fmod(R.LengthCm,double(Module::PitchCm)),.0001))
                return EPlacement::Invalid;
            if (bMissingStock)
            {
                if (Pawn.HasAuthority()) return EPlacement::Shortage;
                // 自动选料缺货时只借用能容纳目标长度的几何规格。
                Spec.Shape = Module::Catalog().Last().Shape;
            }
            if (R.LengthCm > Module::StockCm(Spec.Shape)) return EPlacement::Invalid;
            Spec.EndCm = R.LengthCm;
        }
        FPiece Origin;
        Status = Module::Preview(Pawn,Parts,Hit,Spec,R.Turns,Origin,R,Hint,R.Twist,R.bFreeAlign,
            State->Structures().Grid(),Guide);
        if (Ray != EPlacement::Ready || bMissingStock)
        {
            if (Hint) *Hint = FText::GetEmpty();
            Status = Ray != EPlacement::Ready ? Ray : EPlacement::Shortage;
        }
        if (R.Pattern == EGHBuildPattern::One && Status == EPlacement::Ready)
        {
            if (!GetBuildArea().Contains(Origin.Pose().GetLocation())) Status = EPlacement::TooFar;
            else Plan.Added.Add(Origin);
        }
        else if (R.Pattern != EGHBuildPattern::One && Origin.FloorId &&
            (Status == EPlacement::Ready || Status == EPlacement::Occupied))
        {
            // 拖建可以跳过起点，不能用起点的占用提示覆盖整批的拒绝原因。
            if (Hint) *Hint = FText::GetEmpty();
            Status = Construction::Repeat(Pawn,Parts,Origin,Bag,R,Plan);
            if (Status == EPlacement::Occupied && Hint) *Hint = Plan.OccupiedHint;
        }

        // 仅保留本次实际求出姿态的候选。投影平行、拖建超限等也不能清空起点框。
        if (Status != EPlacement::Ready && Plan.Added.IsEmpty() && Plan.Skipped.IsEmpty())
        {
            // 钻损的方材可能没有可吸附点，仍按准星位置显示不可放置的方材。
            if (!Origin.FloorId && R.TargetId > 0 && !Pawn.HasAuthority())
            {
                const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
                if (Box && Parts.IsValidIndex(Box->PieceIndex))
                {
                    const auto& Host = Parts[Box->PieceIndex];
                    Origin.FloorId = Host.FloorId;
                    Origin.Floor = Host.Floor;
                    Origin.Rotation = Module::EncodeRotation(R.Turns);
                    Origin.Twist = R.Twist;
                    Module::SetCenter(Origin,Origin.Floor.InverseTransformPosition(Hit.ImpactPoint));
                }
            }
            if (Origin.FloorId) Plan.Skipped.Add(Origin);
        }
    }
    if (Status != EPlacement::Ready) return Status;
    Plan.Problem = 0;
    const bool bDrag = !bSpan && R.Pattern != EGHBuildPattern::One;
    if (bDrag) Module::AutoLinkBatch(Parts,Plan.Added,State->Structures().Grid());
    Status = Construction::CheckStructure(Parts,Plan,LoadRules(*GetWorld()),bDrag);
    if (Status != EPlacement::Ready) return Status;
    // 跨接按每段选定的毛坯报价。其余放置只结算真正获得支撑的零件。
    if (!bSpan)
        for (const auto& P : Plan.Added)
            if (!Plan.Cost.AddPiece(P)) return EPlacement::Invalid;
    Status = Construction::PaymentStatus(Inventory->PrepareConstruction(Plan.Cost,Payment));
    if (Status != EPlacement::Ready) return Status;
    const auto& Front = Plan.Added[0];
    R.ExpectedFloor = Front.Floor.GetLocation();
    R.HostId = Front.HostId;
    R.LinkId = Front.LinkId;
    R.LocalCm = Front.LocalCm;
    // 同一版本仍可能遇到活动障碍物。确认必须对应玩家看到的成员与扣料。
    uint32 Digest = 0;
    for (const auto& Part : Plan.Added)
    {
        Digest = HashCombineFast(Digest,GetTypeHash(Part.Id));
        Digest = HashCombineFast(Digest,GetTypeHash(Part.HostId));
        Digest = HashCombineFast(Digest,GetTypeHash(Part.Pose().GetLocation().GridSnap(.01)));
        Digest = HashCombineFast(Digest,GetTypeHash(uint8(Part.Spec.Shape)));
    }
    R.SupportDigest = Digest;
    return EPlacement::Ready;
}
