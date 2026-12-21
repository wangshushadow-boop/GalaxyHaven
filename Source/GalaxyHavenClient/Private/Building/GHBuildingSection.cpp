#include "Building/GHBuildingSection.h"
#include "Building/GHHomeBuilding.h"
#include "Components/DynamicMeshComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GH::Building
{
    void FBuildingSection::Restore()
    {
        for (auto& Item : Faded)
            if (auto* Mesh = Item.Mesh.Get()) Mesh->SetMaterial(0, Item.Material.Get());
        Faded.Reset();
        LastId = 0;
    }

    void FBuildingSection::Update(const AGHGalaxyGameState& State, int32 FloorId, int32 Level, FVector Camera)
    {
        if (!FloorId || Level == AutoLevel) return Restore();
        if (FloorId == LastId && Level == LastLevel && Revision == State.GetBuildRevision() &&
            Camera.Equals(LastEye, 15.)) return;
        Restore();
        const auto& Parts = State.GetHomePieces();
        const auto* Root = Parts.FindByPredicate([&](const FPiece& Item)
            { return Item.Id == FloorId && Item.Fixed() && Item.Kind == EPart::Foundation; });
        if (!Root) return;
        if (!Transparent.IsValid())
        {
            auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GalaxyHaven/Terrain/M_GHBuildPreview.M_GHBuildPreview"));
            if (!Base) return;
            Transparent = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
            Transparent->SetScalarParameterValue(TEXT("PreviewOpacity"), .16f);
        }
        LastId = FloorId;
        LastLevel = Level;
        Revision = State.GetBuildRevision();
        LastEye = Camera;
        const FVector Target = Root->Floor.TransformPosition(FVector(0,0,Level * StoreyCm + 100.));
        TSet<int32> SameGrid;
        SameGrid.Add(FloorId);
        if (!Root->GridOrigin.Equals(FTransform::Identity))
            for (const auto& Item : Parts)
                if (Item.Fixed() && Item.Kind == EPart::Foundation && Item.GridOrigin.Equals(Root->GridOrigin, .01))
                    SameGrid.Add(Item.Id);
        for (const auto& Item : Parts)
        {
            if (!Item.Fixed() || !SameGrid.Contains(Item.FloorId) ||
                Item.Kind == EPart::Foundation || Item.Kind == EPart::Block) continue;
            const auto* Body = Item.Body.Get();
            if (!Body) continue;
            const auto Pose = Item.Pose();
            const auto A = Pose.InverseTransformPosition(Camera), B = Pose.InverseTransformPosition(Target);
            if (!Item.CollisionBoxes().ContainsByPredicate([&](const Wall::FBoxPart& Box)
                { return FMath::LineBoxIntersection(FBox::BuildAABB(Box.Center, Box.Extent + FVector(30.)), A, B, B-A); }))
                continue;
            for (USceneComponent* Child : Body->GetAttachChildren())
            {
                auto* Mesh = Cast<UDynamicMeshComponent>(Child);
                if (!Mesh || !Mesh->ComponentHasTag(TEXT("HomeBuildingVisual"))) continue;
                auto& Previous = Faded.AddDefaulted_GetRef();
                Previous.Mesh = Mesh;
                Previous.Material.Reset(Mesh->GetMaterial(0));
                Mesh->SetMaterial(0, Transparent.Get());
            }
        }
    }
}
