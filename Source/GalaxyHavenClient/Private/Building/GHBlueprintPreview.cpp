#include "Building/GHBlueprintPreview.h"
#include "UI/Building/GHBuildText.h"
#include "Camera/GHCamera.h"
#include "Camera/GHCameraProjection.h"
#include "Components/LineBatchComponent.h"
#include "GHVisualMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Materials/MaterialInstanceDynamic.h"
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
            Reasons.AddUnique(Detail.IsEmpty() ? BuildText::Reason(Reason).ToString() : Detail.ToString());
        };
        if (!Hint.IsEmpty()) Reasons.Add(Hint.ToString());
        else if (Result != EPlacement::Ready) AddReason(Result);
        for (const auto Reason : Plan.SkipReasons) AddReason(Reason);
        if (Plan.Shortage) AddReason(EPlacement::Shortage);
        if (Result == EPlacement::Ready && !Plan.Retired.IsEmpty()) Reasons.Add(TEXT("改造时将拆除标红的构件"));

        // 只要目标和原因相同，鼠标在同一表面微移不重复写日志。恢复有效或清除预览后重新记录。
        const auto Summary = FString::Printf(TEXT("source=%s action=%d pattern=%d target=%d result=%d reason=\"%s\""),
            Source,int32(Request.Action),int32(Request.Pattern),Request.TargetId,int32(Result),
            *FString::Join(Reasons,TEXT(" / ")));
        if (LastRed == Summary) return;
        LastRed = Summary;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building preview red %s problem=%d skipped=%d shortage=%d rev=%d hit=%s"),
            *Summary,Plan.Problem,Plan.SkippedCount,Plan.Shortage,Request.Revision,*Request.Hit.ToString());
    }

    bool FBlueprintPreview::Reuse(bool bPassive, const AGHPlanetCharacter& Pawn, const FGHBuildRequest& Input,
        bool bLocked, int32 Detail)
    {
        const auto* World = Pawn.GetWorld();
        const auto* State = bPassive && World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Controller = State ? Pawn.GetController() : nullptr;
        const auto* Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Settings = State ? UGHPlayerSettings::For(World) : nullptr;
        if (!State || !State->Planet().Structures().IsReady() || !Bag || !Settings)
        {
            Invalidate();
            return false;
        }

        const auto Area = Pawn.Construction().GetBuildArea();
        const FContext Next{Pawn.GetUniqueID(),Pawn.GetActorLocation(),Area.Center,Area.RadiusCm,State->Planet().Structures().Revision(),
            State->Planet().Revision(),Bag->GetSnapshot().Revision,PlacementVersion(*World),State->Planet().LocalCoverage(),Detail,bLocked,
            Settings->On(Options::EId::Grid),Settings->On(Options::EId::Guides),Settings->Get(Options::EId::Opacity)};
        const double Now = FPlatformTime::Seconds();
        if (Now < Expires && (Lines.IsValid() || Ghost.IsValid()) && Context == Next && LastInput == Input) return true;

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
        Pending.Reset();
        Displayed.Reset();
        if (Ghost.IsValid()) Ghost->DestroyComponent();
        Ghost.Reset();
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

    void FBlueprintPreview::AddPlacement(TConstArrayView<FPiece> Pieces, bool bValid, int32 Selected)
    {
        // 冲突格保留红框。同材质贴面时用细亮边辨认单件，拖铺和组合不逐件画线。
        if (!bValid) return AddPieces(Pieces,FLinearColor::Red,Selected);
        if (Pieces.IsEmpty()) return;
        if (Pending.IsEmpty()) Origin = Pieces[0].Pose();
        if (Pieces.IsValidIndex(Selected)) Add(Pieces[Selected],FLinearColor::White,true);
        else if (Pieces.Num() == 1)
        {
            const FLinearColor Rim(.32f,1.f,1.f);
            const auto& Piece = Pieces[0];
            if (Piece.Drill.Edited()) Add(Piece,Rim);
            else
            {
                const auto Pose = Piece.Pose();
                Boxes.Add({Pose.GetLocation(),Piece.Extent(),Pose.GetRotation(),Rim});
            }
        }
        Pending.Reserve(Pending.Num()+Pieces.Num());
        for (const auto& Piece : Pieces)
        {
            const auto Pose = Piece.Pose().GetRelativeTransform(Origin);
            FBox Stock;
            for (const FBox& Region : Piece.Regions(Stock))
                Pending.Add({Pose,Region,Piece.Spec});
        }
    }

    void FBlueprintPreview::ShowPlacement(AActor& Owner, float Opacity)
    {
        if (Pending.IsEmpty())
        {
            if (Ghost.IsValid()) Ghost->SetVisibility(false);
            return;
        }
        if (!Ghost.IsValid())
        {
            auto* Material = FBuildingView::PlacementMaterial(Owner);
            if (!Material)
            {
                for (const auto& Box : Pending)
                {
                    const auto Frame = Box.Pose*Origin;
                    Boxes.Add({Frame.TransformPosition(Box.Region.GetCenter()),Box.Region.GetExtent(),
                        Frame.GetRotation(),FLinearColor::White});
                }
                Pending.Reset();
                return;
            }
            Ghost = GH::Visual::NewScenery(Owner,Material);
            Ghost->RegisterComponent();
            Displayed.Reset();
        }
        // 单件和组合均以首件为原点。整体平移、转向只更新一次组件变换。
        if (Pending != Displayed)
        {
            UE::Geometry::FDynamicMesh3 Mesh;
            for (const auto& Box : Pending)
                FBuildingView::AppendBox(Mesh,Box.Region.GetCenter(),Box.Region.GetExtent(),
                    FLinearColor::White,&Box.Pose,&Box.Spec);
            Ghost->SetMesh(MoveTemp(Mesh));
            Swap(Pending,Displayed);
        }
        Pending.Reset();
        CastChecked<UMaterialInstanceDynamic>(Ghost->GetMaterial(0))->SetVectorParameterValue(
            TEXT("TintColorAndOpacity"),FLinearColor(1.2f,1.55f,1.8f,Opacity));
        Ghost->SetWorldTransform(Origin);
        Ghost->SetVisibility(true);
    }

    bool FBlueprintPreview::AddRetired(TConstArrayView<int32> Indices, TConstArrayView<FPiece> Scene, FLinearColor Tint)
    {
        bool bFound = false;
        for (int32 Index : Indices)
        {
            if (!Scene.IsValidIndex(Index) || !Scene[Index].Active()) continue;
            Add(Scene[Index],Tint);
            bFound = true;
        }
        return bFound;
    }

    void FBlueprintPreview::MarkRejectedSpan(FVector Start,FVector End)
    {
        const FVector Delta = End-Start;
        if (Delta.IsNearlyZero()) return;
        Boxes.Add({(Start+End)*.5,FVector(Module::HalfWidth,Module::HalfWidth,Delta.Size()*.5),
            FRotationMatrix::MakeFromZ(Delta).ToQuat(),FLinearColor::Red});
    }

    void FBlueprintPreview::MarkSnap(FVector Point, const FGHCamera& Camera)
    {
        const auto View = Camera.Projection();
        if (!View) return;
        // 只提示当前接点，不在整根方材上铺候选网格。
        const double Size = FMath::Clamp(FVector::Dist(View.Eye,Point)*.006,1.,Module::HalfWidth*.45);
        const FVector Right = View.Right*Size;
        const FVector Up = View.Up*Size;
        const FVector Corners[] = {Right,Up,-Right,-Up};
        for (int32 I=0; I<4; ++I)
            Edges.Add({Point+Corners[I],Point+Corners[(I+1)%4],FLinearColor::White,1.6f,true});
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
                if (Index == INDEX_NONE || !Scene[Index].Active()) continue;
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
        constexpr double Pitch = Module::PitchCm, Half = Module::HalfWidth;
        for (double T = Pitch*(1.+FMath::FloorToDouble(Spec.StartCm/Pitch)); T < Module::EndCm(Spec)-Module::ContactToleranceCm; T+=Pitch)
        {
            const double Z = T-Mid;
            for (double Side : {-Half-.2,Half+.2})
            {
                Edges.Add({Pose.TransformPosition(FVector(Side,-Half,Z)),Pose.TransformPosition(FVector(Side,Half,Z)),Tint});
                Edges.Add({Pose.TransformPosition(FVector(-Half,Side,Z)),Pose.TransformPosition(FVector(Half,Side,Z)),Tint});
            }
        }
    }

    void FBlueprintPreview::MarkOrigin(const FTransform& Floor)
    {
        Boxes.Add({Floor.TransformPosition(FVector(0,0,32)), FVector(4,4,32), Floor.GetRotation(), FLinearColor::Yellow});
    }

    void FBlueprintPreview::Show(AActor& Owner, bool bPlacement)
    {
        const auto* Options = bPlacement ? UGHPlayerSettings::For(Owner.GetWorld()) : nullptr;
        const float Opacity = Options ? float(Options->Get(GH::Options::EId::Opacity)) : 1.f;
        ShowPlacement(Owner,Opacity);
        if (!Lines.IsValid() && (!Boxes.IsEmpty() || !Edges.IsEmpty()))
        {
            Lines = NewObject<ULineBatchComponent>(&Owner);
            Lines->ComponentTags.Add(TEXT("HomeBuildingOutline"));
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
        // 放置轮廓用前景线，吸附标记始终清晰。
        const auto Depth = bPlacement ? SDPG_Foreground : SDPG_World;
        for (const auto& Edge : Edges)
        {
            const auto Tint = Edge.bForeground || Edge.Tint == FLinearColor::Red ? Edge.Tint :
                Edge.Tint.CopyWithNewOpacity(Edge.Tint.A*Opacity);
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
