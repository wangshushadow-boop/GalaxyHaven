#pragma once
#include "Building/GHBlueprintPreview.h"
#include "Building/GHHomeBuilding.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class AGHBuildingDebris;
class AGHHomeScene;
namespace UE::Geometry { class FDynamicMesh3; }

namespace GH::Building
{
    enum class EOutline { Ready, Cut, Blocked, Blast, Anchor, Rope, Candidate, Guide, Joint, BrokenJoint, IntactBlock, DamagedBlock, FragileBlock };

    // 固定外观跟随现场，运动残件跟随刚体，预览跟随家园视图。
    class FBuildingView
    {
    public:
        static void VisitEdges(const FPartGeometry& Piece,TFunctionRef<void(FVector,FVector)> Draw);
        static FLinearColor Paint(const FGHPartSpec& Spec);
        static UMaterialInterface* BodyMaterial(UMaterialInterface* VertexColor);
        static UE::Geometry::FDynamicMesh3 BodyMesh(const FPartGeometry& Piece);
        static void AppendBody(UE::Geometry::FDynamicMesh3& Mesh, const FPartGeometry& Piece,
            const FTransform* Frame = nullptr);
        static UMaterialInstanceDynamic* PlacementMaterial(AActor& Owner);
        static void AppendBox(UE::Geometry::FDynamicMesh3& Mesh, FVector Center, FVector Extent, FLinearColor Tint,
            const FTransform* Frame, const FGHPartSpec* Spec = nullptr);
        static UDynamicMeshComponent* MakeVisual(AActor& Owner, UMaterialInterface* Material);
        static constexpr int32 BatchSize = 32;
        void BindScene(AGHHomeScene& Scene, TConstArrayView<FPiece> Pieces, UMaterialInterface* Material);
        void UnbindScene();
        void AddDebris(AGHBuildingDebris& Group, UMaterialInterface* Material);
        void ShowPreview(FBlueprintPreview& Batch, bool bPlacement = false) const;
        void ShowPreview(const FPiece& Piece, EOutline Style,
            const AGHBuildingDebris* Group = nullptr);
        void ShowConnection(FVector Point, bool bIntact);
        void ShowBlast(const FTransform& Sphere);
        void ShowWinchPoint(FVector Hit, const FVector* First);
        void UpdateWinches();
        void HidePreview();
        void ClearPreview()
        {
            Outlines.Clear();
            HidePreview();
        }

        FBlueprintPreview Outlines;
        FText PreviewHint;

    private:
        TWeakObjectPtr<AActor> LocalScene;
        TWeakObjectPtr<UMaterialInterface> PreviewBase;
        void EnsurePreview();
        void ShowMarker(EOutline Style, const FTransform& Pose);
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
