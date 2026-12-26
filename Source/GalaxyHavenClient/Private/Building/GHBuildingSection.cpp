#include "Building/GHBuildingSection.h"
#include "Building/GHHomeBuilding.h"
#include "Components/DynamicMeshComponent.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GH::Building
{
    void FBuildingSection::Restore()
    {
        for (auto& Item : Faded)
            if (auto* Mesh = Item.Mesh.Get()) Mesh->SetMaterial(0, Item.Material.Get());
        Faded.Reset();
        Revision = INDEX_NONE;
    }

    void FBuildingSection::Update(const AGHGalaxyGameState& State, FVector Target, FVector Camera)
    {
        if (!State.IsBuildingReady() || !State.GetWorld()) return Restore();
        if (Revision == State.GetBuildRevision() && Target.Equals(LastTarget,1.) && Camera.Equals(LastEye,5.)) return;
        Restore();
        Revision = State.GetBuildRevision();
        LastEye = Camera;
        LastTarget = Target;
        // 用实际碰撞子盒查询遮挡，按现场形状处理。这条显示查询不参与建造选位。
        TArray<FHitResult> Hits;
        State.GetWorld()->LineTraceMultiByObjectType(Hits,Camera,Target,FCollisionObjectQueryParams(ECC_WorldDynamic),
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildCutaway),true));
        if (Hits.IsEmpty()) return;
        if (!Transparent.IsValid())
        {
            auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GalaxyHaven/Terrain/M_GHBuildPreview.M_GHBuildPreview"));
            if (!Base) return;
            Transparent = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
            Transparent->SetScalarParameterValue(TEXT("PreviewOpacity"), .16f);
        }
        const auto& Parts = State.GetHomePieces();
        TSet<int32> Seen;
        for (const auto& Hit : Hits)
        {
            const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            if (!Box || !Parts.IsValidIndex(Box->PieceIndex) || Seen.Contains(Box->PieceIndex)) continue;
            const auto& Part = Parts[Box->PieceIndex];
            const auto* Body = Part.Body.Get();
            if (!Body || !Part.Fixed() || !Part.Owns(Box)) continue;
            Seen.Add(Box->PieceIndex);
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
