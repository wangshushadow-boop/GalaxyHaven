#include "Building/GHBlueprintPreview.h"
#include "Components/LineBatchComponent.h"
#include "Building/GHPartShape.h"
#include "Building/GHBuildingView.h"
#include "Settings/GHPlayerSettings.h"
#include "Algo/BinarySearch.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    void FBlueprintPreview::ReportPreview(bool bRed, const TCHAR* Source, EPlacement Result,
        const FConstructionPlan& Plan, const FGHBuildRequest& Request, const FText& Hint)
    {
        if (!bRed)
        {
            LastRed.Reset();
            return;
        }
        // 一笔拖建可以同时有已通过、被占用和缺料的格子，不能只记录整笔结果。
        TArray<FString> Reasons;
        const auto AddReason = [&](EPlacement Reason)
        {
            if (Reason == EPlacement::NoChange && Request.IsBlueprintAction())
            {
                Reasons.AddUnique(TEXT("组合已完全重合，无需重复放置"));
                return;
            }
            const auto& Detail = Reason == EPlacement::Occupied ? Plan.OccupiedHint : FText::GetEmpty();
            Reasons.AddUnique(Detail.IsEmpty() ? PlacementMessage(Reason).ToString() : Detail.ToString());
        };
        if (!Hint.IsEmpty()) Reasons.Add(Hint.ToString());
        else if (Result != EPlacement::Ready) AddReason(Result);
        for (const auto Reason : Plan.SkipReasons) AddReason(Reason);
        if (Plan.Shortage) AddReason(EPlacement::Shortage);
        if (Result == EPlacement::Ready && !Plan.Retired.IsEmpty()) Reasons.Add(TEXT("改造时将拆除标红的构件"));

        // 只要目标和原因相同，鼠标在同一表面微移不重复写日志。转绿或清除预览后重新记录。
        const auto Summary = FString::Printf(TEXT("source=%s action=%d pattern=%d target=%d result=%d reason=\"%s\""),
            Source,int32(Request.Action),int32(Request.Pattern),Request.TargetId,int32(Result),
            *FString::Join(Reasons,TEXT(" / ")));
        if (LastRed == Summary) return;
        LastRed = Summary;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building preview red %s problem=%d skipped=%d shortage=%d rev=%d hit=%s"),
            *Summary,Plan.Problem,Plan.SkippedCount,Plan.Shortage,Request.Revision,*Request.Hit.ToString());
    }

    bool FBlueprintPreview::Reuse(bool bPassive, const AGHPlanetCharacter& Pawn, const FGHBuildRequest& Input,
        int32 Axis, bool bLocked, int32 Detail)
    {
        const auto* World = Pawn.GetWorld();
        const auto* State = bPassive && World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Controller = State ? Pawn.GetController() : nullptr;
        const auto* Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Settings = State ? UGHPlayerSettings::For(World) : nullptr;
        if (!State || !State->IsBuildingReady() || !Bag || !Settings)
        {
            Invalidate();
            return false;
        }

        const FContext Next{Pawn.GetUniqueID(),Pawn.GetActorLocation(),State->GetBuildRevision(),
            State->GetTerrainRevision(),Bag->GetSnapshot().Revision,PlacementVersion(*World),Axis,Detail,bLocked,
            Settings->On(Options::EId::Grid),Settings->On(Options::EId::Guides),Settings->Get(Options::EId::Opacity)};
        const double Now = FPlatformTime::Seconds();
        if (Now < Expires && Lines.IsValid() && Context == Next && LastInput == Input) return true;

        // 动态物体移动不会刷新建筑版本，命中缓存时不延长复查间隔。
        Expires = Now + .15;
        LastInput = Input;
        Context = Next;
        return false;
    }

    void FBlueprintPreview::Clear()
    {
        Invalidate();
        LastRed.Reset();
        Edges.Reset();
        Boxes.Reset();
        if (Lines.IsValid()) Lines->DestroyComponent();
        Lines.Reset();
    }

    void FBlueprintPreview::Add(const FPiece& Piece, FLinearColor Tint, bool bSelected)
    {
        const FTransform Pose = Piece.Pose();
        FBuildingView::VisitEdges(Piece,[&](FVector A,FVector B)
        {
            Edges.Add({Pose.TransformPosition(A),Pose.TransformPosition(B),Tint,bSelected ? 3.6f : 1.8f});
        });
    }

    void FBlueprintPreview::MarkRejectedSpan(FVector Start,FVector End)
    {
        const FVector Delta = End-Start;
        if (Delta.IsNearlyZero()) return;
        Boxes.Add({(Start+End)*.5,FVector(Module::HalfWidth,Module::HalfWidth,Delta.Size()*.5),
            FRotationMatrix::MakeFromZ(Delta).ToQuat(),FLinearColor::Red});
    }

    void FBlueprintPreview::MarkSurface(const FPiece& Piece, const TArray<FPiece>& Scene, bool bGrid, bool bGuides,
        FLinearColor Tint)
    {
        if (Piece.Kind != EPart::Module || (!bGrid && !bGuides)) return;
        const auto Pose = Piece.Pose();
        if (bGuides)
        {
            TArray<FVector> Markers;
            for (int32 I = 0; I < Piece.SupportCount(); ++I)
            {
                const int32 Index = Algo::BinarySearchBy(Scene,Piece.SupportAt(I),&FPiece::Id);
                if (Index == INDEX_NONE) continue;
                Markers.Reset();
                JointMarkers(Scene[Index],Piece,Markers);
                for (const auto& World : Markers)
                    Boxes.Add({World,FVector(2.),Pose.GetRotation(),Tint});
            }
        }
        if (!bGrid) return;
        Tint.A *= .6f;
        const auto& Spec = Piece.Spec;
        const double Mid = .5*(Module::EndCm(Spec)+Spec.StartCm);
        // 保留毛坯原点，截短后的首个网格仍与原材对齐。
        for (double T = 20.*(1.+FMath::FloorToDouble(Spec.StartCm/20.)); T < Module::EndCm(Spec)-.001; T+=20.)
        {
            const double Z = T-Mid;
            for (double Side : {-10.2,10.2})
            {
                Edges.Add({Pose.TransformPosition(FVector(Side,-10.,Z)),Pose.TransformPosition(FVector(Side,10.,Z)),Tint});
                Edges.Add({Pose.TransformPosition(FVector(-10.,Side,Z)),Pose.TransformPosition(FVector(10.,Side,Z)),Tint});
            }
        }
    }

    void FBlueprintPreview::MarkOrigin(const FTransform& Floor)
    {
        Boxes.Add({Floor.TransformPosition(FVector(0,0,32)), FVector(4,4,32), Floor.GetRotation(), FLinearColor::Yellow});
    }

    void FBlueprintPreview::MarkAxes(FVector Pivot, FQuat Rotation, int32 Axis)
    {
        const FVector Basis[] = {Rotation.GetAxisX(), Rotation.GetAxisY(), Rotation.GetAxisZ()};
        const FLinearColor Colors[] = {{1.f,.08f,.05f}, {.08f,1.f,.18f}, {.08f,.4f,1.f}};
        for (int32 I = 0; I < 3; ++I)
        {
            const double Length = I == Axis ? 55. : 36.;
            const float Width = I == Axis ? 4.5f : 2.f;
            const FVector Tip = Pivot + Basis[I] * Length;
            Edges.Add({Pivot,Tip,Colors[I],Width,true});
            // 两个互相垂直的箭头侧面，斜视时也能分辨正方向。
            const FVector Base = Tip - Basis[I] * (Length * .20);
            for (int32 J = 1; J <= 2; ++J)
            {
                const FVector Side = Basis[(I+J)%3] * (Length * .09);
                Edges.Add({Tip,Base+Side,Colors[I],Width,true});
                Edges.Add({Tip,Base-Side,Colors[I],Width,true});
            }
        }
    }

    void FBlueprintPreview::Show(AActor& Camera, bool bPlacement)
    {
        if (!Lines.IsValid() && (!Boxes.IsEmpty() || !Edges.IsEmpty()))
        {
            Lines = NewObject<ULineBatchComponent>(&Camera);
            Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Lines->SetGenerateOverlapEvents(false);
            Lines->SetCanEverAffectNavigation(false);
            Lines->RegisterComponent();
            Lines->SetComponentTickEnabled(false);
        }
        if (!Lines.IsValid()) return;
        Lines->Flush();
        TArray<FBatchedLine> Batch;
        Batch.Reserve(Boxes.Num() * 12 + Edges.Num());
        // 放置轮廓用前景线，即使与地形或已有方材重合也能看到。旋转轴保持独立配色。
        const auto* Options = bPlacement ? UGHPlayerSettings::For(Camera.GetWorld()) : nullptr;
        const float Opacity = Options ? float(Options->Get(GH::Options::EId::Opacity)) : 1.f;
        const auto Depth = bPlacement ? SDPG_Foreground : SDPG_World;
        for (const auto& Edge : Edges)
        {
            const auto Tint = Edge.bForeground ? Edge.Tint : Edge.Tint.CopyWithNewOpacity(Edge.Tint.A*Opacity);
            Batch.Emplace(Edge.A,Edge.B,Tint,-1.f,Edge.Width,Edge.bForeground ? SDPG_Foreground : Depth);
        }
        for (const auto& Box : Boxes)
        {
            const auto Tint = Box.Color.CopyWithNewOpacity(Box.Color.A*Opacity);
            FVector Corners[8];
            for (int32 I = 0; I < 8; ++I)
            {
                const FVector Sign(I & 1 ? 1 : -1, I & 2 ? 1 : -1, I & 4 ? 1 : -1);
                Corners[I] = Box.Center + Box.Rotation.RotateVector(Sign * Box.Extent);
                for (int32 Bit : {1,2,4})
                    if (I & Bit) Batch.Emplace(Corners[I ^ Bit], Corners[I], Tint, -1.f, 1.8f, Depth);
            }
        }
        if (!Batch.IsEmpty()) Lines->DrawLines(Batch);
        Edges.Reset();
        Boxes.Reset();
    }
}
