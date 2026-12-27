#include "Building/GHBuildingSection.h"
#include "Building/GHPartShape.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GH::Building
{
    void FBuildingSection::Restore()
    {
        if (!Faded.IsEmpty()) Apply({});
        Revision = INDEX_NONE;
    }

    void FBuildingSection::Update(const AGHGalaxyGameState& State, FVector Target, FVector Camera, int32 TargetId)
    {
        const auto* World = State.GetWorld();
        if (!State.Structures().IsReady() || !World) return Restore();
        if (Revision == State.Structures().Revision() && TargetId == LastTargetId &&
            Target.Equals(LastTarget,1.) && Camera.Equals(LastEye,2.)) return;

        // 视线附近留出一小片观察区，胶囊末端在接点前收住，保留支座和接缝。
        const FVector Ray = Target - Camera;
        const double Distance = Ray.Size();
        const double Radius = FMath::Clamp(Distance * .075, Module::HalfWidth, 2. * Module::PitchCm);
        const double Length = Distance - Radius - Module::HalfWidth;
        if (Length <= 0.) return Restore();
        Revision = State.Structures().Revision();
        LastTargetId = TargetId;
        LastEye = Camera;
        LastTarget = Target;

        const FVector Delta = Ray * (Length / Distance);
        TArray<FOverlapResult> Hits;
        World->OverlapMultiByObjectType(Hits,Camera + Delta*.5,FRotationMatrix::MakeFromZ(Delta).ToQuat(),
            FCollisionObjectQueryParams(ECC_WorldDynamic),FCollisionShape::MakeCapsule(float(Radius),float(Radius + Length*.5)),
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildCutaway),false));
        const auto& Parts = State.Structures().Pieces();
        TSet<UGHBuildingBox*> Obstructions;
        for (const auto& Hit : Hits)
        {
            const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) continue;
            const auto& Part = Parts[Box->PieceIndex];
            auto* Body = Part.Body.Get();
            if (Part.Id == TargetId || !Part.Fixed() || !Part.Owns(Box) || Obstructions.Contains(Body)) continue;
            // 进入内圈才淡化，离开外圈才恢复，避免视线擦过相邻方材时反复闪烁。
            if (!Faded.Contains(Body))
            {
                const auto& Pose = Box->GetComponentTransform();
                const auto Start = Pose.InverseTransformPositionNoScale(Camera);
                const auto LocalRay = Pose.InverseTransformVectorNoScale(Ray);
                const auto Extent = Box->GetScaledBoxExtent() + FVector(Radius*.5);
                if (!FMath::LineBoxIntersection(FBox(-Extent,Extent),Start,Start+LocalRay,LocalRay)) continue;
            }
            Obstructions.Add(Body);
        }
        Apply(MoveTemp(Obstructions));
    }

    void FBuildingSection::Apply(TSet<UGHBuildingBox*> Obstructions)
    {
        // 只切换进出遮挡区的模型，持续遮挡时不反复刷新渲染状态。
        for (auto It = Faded.CreateIterator(); It; ++It)
        {
            if (auto* Mesh = It.Value().Mesh.Get())
            {
                if (Obstructions.Remove(It.Key().Get())) continue;
                if (Mesh->GetMaterial(0) == Transparent.Get()) Mesh->SetMaterial(0,It.Value().Material.Get());
            }
            It.RemoveCurrent();
        }
        if (Obstructions.IsEmpty()) return;
        if (!Transparent.IsValid())
        {
            auto* Base = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/GalaxyHaven/Terrain/M_GHBuildPreview.M_GHBuildPreview"));
            if (!Base) return;
            Transparent.Reset(UMaterialInstanceDynamic::Create(Base,GetTransientPackage()));
            Transparent->SetScalarParameterValue(TEXT("PreviewOpacity"),.12f);
        }
        for (auto* Body : Obstructions)
        {
            for (USceneComponent* Child : Body->GetAttachChildren())
            {
                auto* Mesh = Cast<UDynamicMeshComponent>(Child);
                if (!Mesh || !Mesh->ComponentHasTag(TEXT("HomeBuildingVisual"))) continue;
                auto& Previous = Faded.Add(Body);
                Previous.Mesh = Mesh;
                Previous.Material.Reset(Mesh->GetMaterial(0));
                Mesh->SetMaterial(0,Transparent.Get());
                break;
            }
        }
    }
}
