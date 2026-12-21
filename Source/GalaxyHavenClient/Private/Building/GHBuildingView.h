#pragma once

#include "Building/GHHomeBuilding.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class AGHBuildingDebris;
namespace UE::Geometry { class FDynamicMesh3; }

namespace GH::Building
{
    enum class EOutline { Ready, Base, NearLoad, Cut, Blocked, Blast, Anchor, Rope, Candidate, Guide, Joint, BrokenJoint, IntactBlock, DamagedBlock, FragileBlock };

    // 正式外观跟随已确认的碰撞盒，预览跟随家园视图。
    class FBuildingView
    {
    public:
        static UE::Geometry::FDynamicMesh3 BodyMesh(const FPiece& Piece);
        void AddVisual(UGHBuildingBox& Box, const FPiece& Piece, UMaterialInterface* Material);
        void AddDebris(AGHBuildingDebris& Group, UMaterialInterface* Material);
        void ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, EOutline Style,
            const AGHBuildingDebris* Group = nullptr);
        void ShowAlignment(AActor& Scene, UMaterialInterface* Material, const FPiece& Reference, const FPiece& Piece);
        void ShowConnection(AActor& Scene, UMaterialInterface* Material, FVector Point, bool bIntact);
        void ShowJoint(AActor& Scene, UMaterialInterface* Material, const FPiece& Post, uint8 Index);
        void ShowBlast(AActor& Scene, UMaterialInterface* Material, const FTransform& Sphere);
        void ShowWinchPoint(AActor& Scene, UMaterialInterface* Material, FVector Hit, const FVector* First);
        void UpdateWinches(AActor& Scene, UMaterialInterface* Material);
        void HidePreview();

    private:
        UMaterialInterface* SurfaceMaterial(const FPiece& Piece, UMaterialInterface* DefaultMaterial);
        TWeakObjectPtr<UMaterialInstanceDynamic> WallMaterials[uint8(EGHWallSurface::Count)];
        void EnsurePreview(AActor& Scene, UMaterialInterface* Material);
        void ShowMarker(AActor& Scene, UMaterialInterface* Material, EOutline Style, const FTransform& Pose);
        FVector PreviewExtent = FVector::ZeroVector;
        TWeakObjectPtr<UDynamicMeshComponent> Preview;
        TWeakObjectPtr<UDynamicMeshComponent> Guide;
        TWeakObjectPtr<UDynamicMeshComponent> Alignment;
        TArray<TWeakObjectPtr<UDynamicMeshComponent>> Anchors;
        TArray<TWeakObjectPtr<UDynamicMeshComponent>> Ropes;
        int32 PreviewGroupId = 0;
        EPart PreviewKind = EPart::Foundation;
        FGHPartSpec PreviewSpec;
        bool bPreviewPlaced = false;
        bool bPreviewGrid = false;
        bool bPreviewLeft = false;
        uint64 PreviewWallCover = 0;
        FGHDrillShape PreviewCut;
        float LastOpacity = 1.f;
        TWeakObjectPtr<UMaterialInstanceDynamic> TransparentPreview;
        TArray<uint8> PreviewCells;
        EOutline PreviewStyle = EOutline::Blocked;
    };
}
