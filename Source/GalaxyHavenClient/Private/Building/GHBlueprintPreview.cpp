#include "Building/GHBlueprintPreview.h"
#include "Components/LineBatchComponent.h"
#include "GameFramework/Actor.h"

namespace GH::Building
{
    void FBlueprintPreview::Clear()
    {
        Boxes.Reset();
        if (Lines.IsValid()) Lines->DestroyComponent();
        Lines.Reset();
    }

    void FBlueprintPreview::Add(const FPiece& Piece, FLinearColor Tint)
    {
        const FTransform Pose = Piece.Pose();
        for (const auto& Box : Piece.CollisionBoxes())
            Boxes.Add({Pose.TransformPosition(Box.Center), Box.Extent + FVector(.6), Pose.GetRotation(), Tint});
    }

    void FBlueprintPreview::MarkStairs(const FPiece& Stairs)
    {
        // 箭头跟随首、末级的实际位置和朝向，镜像时入口与出口自然换边。
        const auto Steps = Stairs.CollisionBoxes();
        if (Steps.Num() < 2 || Stairs.Drill.Edited()) return;
        const auto Pose = Stairs.Pose();
        for (int32 I : {0,1})
        {
            const auto& Step = Steps[I];
            const FVector Base = Step.Center + FVector(0,0,Step.Extent.Z + 8.);
            const double Sign = I ? -1. : 1.;
            const auto Color = I ? FLinearColor(1.f,.75f,.1f) : FLinearColor::White;
            Boxes.Add({Pose.TransformPosition(Base), FVector(22,1.5,1), Pose.GetRotation(), Color});
            for (double Side : {-1.,1.})
            {
                const FVector Tip = Base + FVector(Sign * 15., Side * 6., 0.);
                Boxes.Add({Pose.TransformPosition(Tip), FVector(10,1.5,1),
                    Pose.GetRotation() * FQuat(FVector::UpVector, -Sign * Side * .72), Color});
            }
        }
    }

    void FBlueprintPreview::MarkOrigin(const FTransform& Floor)
    {
        Boxes.Add({Floor.TransformPosition(FVector(0,0,32)), FVector(4,4,32), Floor.GetRotation(), FLinearColor::Yellow});
    }

    void FBlueprintPreview::Show(AActor& Camera)
    {
        if (!Lines.IsValid() && !Boxes.IsEmpty())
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
        Batch.Reserve(Boxes.Num() * 12);
        for (const auto& Box : Boxes)
        {
            FVector Corners[8];
            for (int32 I = 0; I < 8; ++I)
            {
                const FVector Sign(I & 1 ? 1 : -1, I & 2 ? 1 : -1, I & 4 ? 1 : -1);
                Corners[I] = Box.Center + Box.Rotation.RotateVector(Sign * Box.Extent);
                for (int32 Bit : {1,2,4})
                    if (I & Bit) Batch.Emplace(Corners[I ^ Bit], Corners[I], Box.Color, -1.f, 1.8f, SDPG_World);
            }
        }
        if (!Batch.IsEmpty()) Lines->DrawLines(Batch);
        Boxes.Reset();
    }
}
