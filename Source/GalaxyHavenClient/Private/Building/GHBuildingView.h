#pragma once
#include "Building/GHBlueprintPreview.h"
#include "Building/GHBuildingSection.h"

#include "Building/GHHomeBuilding.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class AGHBuildingDebris;
namespace UE::Geometry { class FDynamicMesh3; }

namespace GH::Building
{
    enum class EOutline { Ready, Cut, Blocked, Blast, Anchor, Rope, Candidate, Guide, Joint, BrokenJoint, IntactBlock, DamagedBlock, FragileBlock };

    // 正式外观跟随已确认的碰撞盒，预览跟随家园视图。
    class FBuildingView
    {
    public:
        static void VisitEdges(const FPartGeometry& Piece,TFunctionRef<void(FVector,FVector)> Draw);
        static UE::Geometry::FDynamicMesh3 BodyMesh(const FPartGeometry& Piece);
        void AddVisual(UGHBuildingBox& Box, const FPiece& Piece, UMaterialInterface* Material);
        void AddDebris(AGHBuildingDebris& Group, UMaterialInterface* Material);
        void ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, EOutline Style,
            const AGHBuildingDebris* Group = nullptr);
        void ShowConnection(AActor& Scene, UMaterialInterface* Material, FVector Point, bool bIntact);
        void ShowBlast(AActor& Scene, UMaterialInterface* Material, const FTransform& Sphere);
        void ShowWinchPoint(AActor& Scene, UMaterialInterface* Material, FVector Hit, const FVector* First);
        void UpdateWinches(AActor& Scene, UMaterialInterface* Material);
        void HidePreview();
        void ClearPreview()
        {
            Outlines.Clear();
            HidePreview();
        }

        bool bSection = true;
        FBuildingSection Section;
        FBlueprintPreview Outlines;
        FText PreviewHint;

    private:
        void EnsurePreview(AActor& Scene, UMaterialInterface* Material);
        void ShowMarker(AActor& Scene, UMaterialInterface* Material, EOutline Style, const FTransform& Pose);
        FVector PreviewExtent = FVector::ZeroVector;
        TWeakObjectPtr<UDynamicMeshComponent> Preview;
        TWeakObjectPtr<UDynamicMeshComponent> Guide;
        TArray<TWeakObjectPtr<UDynamicMeshComponent>> Anchors;
        TArray<TWeakObjectPtr<UDynamicMeshComponent>> Ropes;
        int32 PreviewGroupId = 0;
        EPart PreviewKind = EPart::Module;
        FGHPartSpec PreviewSpec;
        bool bPreviewPlaced = false;
        FGHDrillShape PreviewCut;
        float LastOpacity = 1.f;
        TWeakObjectPtr<UMaterialInstanceDynamic> TransparentPreview;
        EOutline PreviewStyle = EOutline::Blocked;
    };
}
