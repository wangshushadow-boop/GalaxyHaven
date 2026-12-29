#pragma once

#include "Building/GHBlueprintTypes.h"

class FGHCamera;
class AGHPlanetCharacter;
class ULineBatchComponent;
class UDynamicMeshComponent;

namespace GH::Building
{
    // 所有子盒共用一个实体预览和一个线段批次。组件归本地现场，不参与射线或物理。
    class FBlueprintPreview
    {
    public:
        void Clear();
        bool Reuse(bool bPassive, const AGHPlanetCharacter& Pawn, const FGHBuildRequest& Input,
            bool bLocked, int32 Detail = INDEX_NONE);
        void Invalidate() { Expires = 0.; }
        void ReportPreview(bool bRed, const TCHAR* Source, EPlacement Result, const FConstructionPlan& Plan,
            const FGHBuildRequest& Request, const FText& Hint = FText::GetEmpty());
        void Add(const FPiece& Piece, FLinearColor Tint, bool bSelected = false);
        void AddPlacement(TConstArrayView<FPiece> Pieces, bool bValid, int32 Selected = INDEX_NONE);
        void AddPieces(TConstArrayView<FPiece> Pieces, FLinearColor Tint, int32 Selected = INDEX_NONE)
        {
            for (int32 I = 0; I < Pieces.Num(); ++I) Add(Pieces[I],Tint,I == Selected);
        }
        bool AddRetired(TConstArrayView<int32> Indices, TConstArrayView<FPiece> Scene, FLinearColor Tint);
        void MarkRejectedSpan(FVector Start,FVector End);
        void MarkOrigin(const FTransform& Floor);
        void MarkSnap(FVector Point, const FGHCamera& Camera);
        void MarkPoint(FVector Position,FLinearColor Tint)
        {
            Boxes.Add({Position,FVector(4.),FQuat::Identity,Tint});
        }
        void MarkSurface(const FPiece& Piece, const TArray<FPiece>& Scene, bool bGrid, bool bGuides,
            FLinearColor Tint = FLinearColor::White);
        void Show(AActor& Owner, bool bPlacement = false);

    private:
        // 只记求解输入，原有轮廓、报价和提示留在各自的展示对象上。
        struct FContext
        {
            uint32 PawnId;
            FVector Position;
            FVector BuildCenter;
            double RadiusCm;
            int32 Building, Terrain, Inventory, Tuning;
            uint32 Coverage;
            int32 Detail;
            bool bLocked, bGrid, bGuides;
            double Opacity;
            bool operator==(const FContext&) const = default;
        };
        FContext Context{};
        FGHBuildRequest LastInput;
        double Expires = 0.;
        FString LastRed;
        TWeakObjectPtr<ULineBatchComponent> Lines;
        struct FBoxOutline
        {
            FVector Center, Extent;
            FQuat Rotation;
            FLinearColor Color;
        };
        struct FPreviewBox
        {
            FTransform Pose;
            FBox Region;
            FGHPartSpec Spec;
            bool operator==(const FPreviewBox& Other) const
            {
                return Region == Other.Region && Spec == Other.Spec &&
                    Pose.GetLocation().Equals(Other.Pose.GetLocation(),.001) &&
                    Pose.GetRotation().Equals(Other.Pose.GetRotation(),1.e-7);
            }
        };
        struct FEdge
        {
            FVector A,B;
            FLinearColor Tint;
            float Width = 1.8f;
            bool bForeground = false;
        };
        TArray<FEdge> Edges;
        TArray<FBoxOutline> Boxes;
        TWeakObjectPtr<UDynamicMeshComponent> Ghost;
        TArray<FPreviewBox> Pending, Displayed;
        FTransform Origin = FTransform::Identity;
        void ShowPlacement(AActor& Owner, float Opacity);
    };
}
