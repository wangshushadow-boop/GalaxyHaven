#include "Building/GHConstructionInternal.h"
#include "Building/GHModulePlacement.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHBuildPreview.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"

using namespace GH::Building;

namespace GH::Building::Construction
{
    // 终点投影到锁定层的平面。拖出地基边缘不要求已有宿主或再次命中地形。
    static EPlacement Project(const FTransform& Floor, const FVector& Eye, const FVector& Direction,
        FSelection& S, double HeightOffset)
    {
        const FVector Start = Floor.InverseTransformPosition(Eye);
        const FVector Aim = Floor.InverseTransformVector(Direction);
        if (FMath::Abs(Aim.Z) < UE_KINDA_SMALL_NUMBER) return EPlacement::Miss;
        const double Distance = (S.Level * StoreyCm + HeightOffset - Start.Z) / Aim.Z;
        if (Distance <= 0. || Distance > 3000.) return EPlacement::TooFar;
        const auto P = (Start + Aim * Distance) / Wall::OriginalWidth;
        S.End = FIntPoint(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
        if (S.Mode == EGHBuildRecipe::Line)
        {
            if (FMath::Abs(S.End.X) >= FMath::Abs(S.End.Y)) S.End.Y = 0;
            else S.End.X = 0;
        }
        return EPlacement::Ready;
    }

    static EPlacement CheckWorld(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts,
        const FGHBuildTuning& Settings, const FVector& Eye, FConstructionPlan& Plan)
    {
        const auto& World = *Pawn.GetWorld();
        const FVector Shoulder = Pawn.GetActorLocation() + Pawn.GetActorUpVector() * 50.;
        const double LimitSq = FMath::Square(GH::Debug::Read(&World, EGHParam::Reach));
        FCollisionQueryParams Query(SCENE_QUERY_STAT(Construction), true, &Pawn);
        for (int32 Index : Plan.Retired)
        {
            const auto& Old = Parts[Index];
            // 换板后原位重挂的墙、柱等仍会阻挡视线，只忽略被开洞的整板。
            if (Old.Id != Plan.ReplacedDeck) continue;
            if (auto* Box = Old.Body.Get())
            {
                Query.AddIgnoredComponent(Box);
                for (USceneComponent* Child : Box->GetAttachChildren())
                    if (auto* C = Cast<UGHBuildingBox>(Child)) Query.AddIgnoredComponent(C);
            }
        }
        for (auto& P : Plan.Added)
        {
            // 换板重挂件的位姿和形状不变，原组件仍在场，整图阶段会检查与新梯间的关系。
            if (Plan.Remounted.FindKey(P.Id)) continue;
            Plan.Problem = P.Id;
            const auto Check = Validation::CheckSpace(World,Parts,P,Settings,P.bSnappedRoot,Plan.ReplacedDeck);
            if (Check != EPlacement::Ready) return Check;
            const auto Center = P.Pose().GetLocation();
            if (FVector::DistSquared(Pawn.GetActorLocation(),Center) > LimitSq) return EPlacement::TooFar;
            const auto Visible = [&](const FVector& From, const FVector& Target)
            {
                return !World.LineTraceTestByChannel(From,Target + (From-Target).GetSafeNormal()*2.,ECC_Visibility,Query);
            };
            const auto Reachable = [&](const FVector& Target)
            {
                return Visible(Shoulder,Target) && Visible(Eye,Target);
            };
            if (P.Kind == EPart::Foundation)
            {
                if (!Reachable(P.Floor.TransformPosition(FVector(0.,0.,5.)))) return EPlacement::Blocked;
            }
            else if (!Reachable(Center) && !P.CollisionBoxes().ContainsByPredicate([&](const Wall::FBoxPart& Box)
            {
                return Reachable(P.Pose().TransformPosition(Box.Center));
            })) return EPlacement::Blocked;
        }
        return EPlacement::Ready;
    }
}

EPlacement AGHPlanetCharacter::PlanBatch(FVector Eye, FVector Aim, FVector EndAim, EGHBuildRecipe Mode,
    EPart Kind, int32 Turns, int32 PreferredLevel, FConstructionPlan& Plan, FGHBuildRequest& Request, FText* Hint, int32 LiftSteps, FGHPartSpec Spec) const
{
    Plan = {};
    Request = {};
    if (Hint) *Hint = FText::GetEmpty();
    if ((PreferredLevel != AutoLevel && !ValidLevel(Kind, PreferredLevel)) || EndAim.ContainsNaN() ||
        !EndAim.IsNormalized() || Aim.ContainsNaN() || !Aim.IsNormalized()) return EPlacement::Invalid;
    if (Kind == EPart::Module)
    {
        if (Mode != EGHBuildRecipe::Rectangle || PreferredLevel != AutoLevel || LiftSteps) return EPlacement::Invalid;
        FPiece Origin;
        auto Status = PreviewBuild(Eye, Aim, Kind, Turns, Origin, Request, false, 0, 0, INDEX_NONE, 0, Hint, AutoLevel, Spec);
        if (Status != EPlacement::Ready) return Status;
        Request.Recipe = Mode;
        Request.EndAim = EndAim;
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !GetController()) return EPlacement::Stale;
        const auto& Parts = State->GetHomePieces();
        Status = Module::Repeat(Parts, Origin, Eye, EndAim, Request.EndOffset, Plan);
        if (Status != EPlacement::Ready) return Status;
        const auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag) return EPlacement::Stale;
        for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I)
            if (Bag->GetSnapshot().Quantity(I) < -Plan.Cost.Changes[I]) return EPlacement::Shortage;
        const auto Settings = Tuning(*GetWorld());
        Status = Construction::CheckWorld(*this, Parts, Settings, Eye, Plan);
        if (Status != EPlacement::Ready) return Status;
        return Construction::CheckStructure(Parts, Plan, Settings, LoadRules(*GetWorld()));
    }
    if (Spec != FGHPartSpec{}) return EPlacement::Invalid;
    if (LiftSteps < 0 || LiftSteps > Tuning(*GetWorld()).MaxLiftSteps ||
        (Kind != EPart::Foundation && LiftSteps)) return EPlacement::Invalid;
    FHitResult Hit;
    const auto Trace = PlacementFromTrace(TraceSite(Eye,Aim,Hit));
    if (Trace != EPlacement::Ready) return Trace;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->IsBuildingReady() || !State->HomeTerrain) return EPlacement::Stale;
    const auto& Parts = State->GetHomePieces();
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.EndAim = EndAim;
    Request.Hit = Hit.ImpactPoint;
    Request.Kind = uint8(Kind);
    Request.Turns = uint8(Turns);
    Request.PreferredLevel = PreferredLevel;
    Request.Action = EGHBuildAction::Place;
    Request.Recipe = Mode;
    Request.LiftSteps = uint8(LiftSteps);
    CapturePlacementVersions(Request,*State,*GetWorld());

    FPiece Origin;
    int32 Level = 0;
    double HeightOffset = 0.;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!Parts.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
        const auto& Target = Parts[Box->PieceIndex];
        if (!Target.Fixed() || !Target.Owns(Box)) return EPlacement::Stale;
        const auto* Root = Parts.FindByPredicate([&](const FPiece& P)
        { return P.Id == Target.FloorId && P.Fixed() && P.Kind == EPart::Foundation; });
        if (!Root) return EPlacement::NeedFloor;
        Origin = *Root;
        Request.TargetId = Target.Id;
        Request.HostId = Root->Id;
        if (Target.Kind == EPart::Module && IsDeck(Kind))
        {
            FPiece Deck;
            Deck.Kind = Kind;
            Deck.Rotation = uint8(Turns*6);
            const auto Seat = Sockets::SnapRodDeck(Parts,Target,Hit.ImpactPoint,PreferredLevel,Deck,Hint);
            if (Seat != EPlacement::Ready) return Seat;
            Level = Deck.Level;
            // 从楼下仰视拖铺时终点投影在板底，不能投回脚下的地基。
            HeightOffset = Geometry::PostHeight;
        }
        else Level = Target.Level + int32(IsDeck(Target.Kind) && Mode != EGHBuildRecipe::Stairwell);
    }
    else
    {
        if (Kind != EPart::Foundation) return EPlacement::NeedFloor;
        const auto Result = GH::Building::Plan(*GetWorld(), GH::Planet::HomeCenter, Parts, Hit,
            Kind,Turns,false,LiftSteps,Origin,Request.TargetId,0,INDEX_NONE,0,Hint);
        if (Result != EPlacement::Ready) return Result;
    }
    if (PreferredLevel != AutoLevel) Level = PreferredLevel;
    if (Kind == EPart::Foundation) Level = 0;
    Request.Level = Level;
    Request.ExpectedFloor = Origin.Floor.GetLocation();
    Construction::FSelection Selection{Mode,Kind,Level,Turns,FIntPoint::ZeroValue};
    if (Mode != EGHBuildRecipe::Stairwell && !Aim.Equals(EndAim,UE_SMALL_NUMBER))
    {
        const auto Projected = Construction::Project(Origin.Floor, Eye, EndAim, Selection, HeightOffset);
        if (Projected != EPlacement::Ready) return Projected;
    }
    Request.EndOffset = Selection.End;
    auto Result = Construction::Expand(Parts,Origin,Selection,Plan);
    if (Result == EPlacement::Ready)
    {
        const auto Settings = Tuning(*GetWorld());
        for (auto& P : Plan.Added)
            if (P.Kind == EPart::Wall)
                P.WallCover = Wall::CoverMask(Parts,P) | Wall::CoverMask(Plan.Added,P);
        Result = Construction::CheckWorld(*this, Parts, Settings, Eye, Plan);
        if (Result == EPlacement::Ready)
            Result = Construction::CheckStructure(Parts, Plan, Settings, LoadRules(*GetWorld()));
    }
    if (Result != EPlacement::Ready && Hint)
    {
        *Hint = PlacementMessage(Result);
        if (Result == EPlacement::Limit || Result == EPlacement::TooFar)
            *Hint = INVTEXT("请靠近目标或缩小选区，分笔施工");
        else if (Plan.Problem > 0)
            *Hint = FText::Format(INVTEXT("{0} · 构件 #{1}"), *Hint, Plan.Problem);
    }
    return Result;
}

EPlacement AGHPlanetCharacter::PreviewBatch(FVector Eye, FVector Aim, FVector EndAim, EGHBuildRecipe Mode,
    EPart Part, int32 Turns, int32 PreferredLevel, TArray<FPiece>& Plan, FGHBuildRequest& Request, FText* Hint, int32 LiftSteps, FGHPartSpec Spec) const
{
    FConstructionPlan Pending;
    const auto Result = PlanBatch(Eye,Aim,EndAim,Mode,Part,Turns,PreferredLevel,Pending,Request,Hint,LiftSteps,Spec);
    Plan = MoveTemp(Pending.Added);
    Plan.Append(MoveTemp(Pending.Kept));
    return Result;
}
