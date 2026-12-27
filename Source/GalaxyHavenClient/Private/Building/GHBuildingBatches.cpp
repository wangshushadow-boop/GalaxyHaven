#include "Building/GHBuildingView.h"
#include "Building/GHPartShape.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHHomeScene.h"
#include "UObject/StrongObjectPtr.h"

namespace GH::Building
{
    using UE::Geometry::FDynamicMesh3;

    // 槽位随现场记录保持稳定。只合并显示，命中和编辑仍由各件原有的碰撞盒定位。
    struct FBuildingBatches
    {
        static constexpr int32 Size = FBuildingView::BatchSize;
        struct FBatch
        {
            TWeakObjectPtr<UDynamicMeshComponent> Visual;
            TWeakObjectPtr<UGHBuildingBox> Bodies[Size];
        };
        TMap<int32,FBatch> Batches;
        TMap<FIntPoint,TUniquePtr<FDynamicMesh3>> Cubes;
        TStrongObjectPtr<UMaterialInterface> Material;

        // 所有方材的横截面相同。复用标准方块的拓扑与局部面色，截短只改变轴向比例。
        void Append(FDynamicMesh3& Mesh, const FPiece& Part, FVector Origin)
        {
            auto& Cube = Cubes.FindOrAdd(FIntPoint(Part.Spec.Material,Part.Spec.Finish));
            if (!Cube)
            {
                FPartGeometry Block;
                Block.Kind = EPart::Module;
                Block.Spec.Shape = EGHShape::Cube;
                Block.Spec.Material = Part.Spec.Material;
                Block.Spec.Finish = Part.Spec.Finish;
                Cube = MakeUnique<FDynamicMesh3>(FBuildingView::BodyMesh(Block));
            }
            if (!Mesh.HasAttributes()) Mesh.EnableMatchingAttributes(*Cube);
            FDynamicMesh3::FAppendInfo Info;
            Mesh.AppendWithOffsets(*Cube,&Info);
            auto Pose = Part.Pose();
            Pose.AddToTranslation(-Origin);
            Pose.MultiplyScale3D(FVector(1.,1.,Module::SpanCm(Part.Spec)/Module::PitchCm));
            for (int32 I = Info.VertexOffset; I < Info.VertexOffset+Info.NumVertex; ++I)
                Mesh.SetVertex(I,Pose.TransformPosition(Mesh.GetVertex(I)),false);
        }

        // 钻损件按真实余盒单独显示，主盒销毁时一同清理。主盒中心可能偏离构件原点。
        void AddDrilled(UGHBuildingBox& Box, const FPiece& Part) const
        {
            static const FName Tag(TEXT("HomeBuildingDrilled"));
            for (const USceneComponent* Child : Box.GetAttachChildren())
                if (Child && Child->ComponentHasTag(Tag)) return;
            auto* Visual = FBuildingView::MakeVisual(*Box.GetOwner(),Material.Get());
            Visual->ComponentTags.Add(Tag);
            Visual->SetupAttachment(&Box);
            Visual->SetRelativeTransform(Part.Pose().GetRelativeTransform(Box.GetComponentTransform()));
            Visual->SetMesh(FBuildingView::BodyMesh(Part));
            Visual->RegisterComponent();
        }

        void Sync(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, TConstArrayView<int32> Changed)
        {
            TSet<int32,DefaultKeyFuncs<int32>,TInlineSetAllocator<4>> Dirty;
            const bool bAll = Changed.IsEmpty();
            const int32 Count = bAll ? Parts.Num() : Changed.Num();
            for (int32 Slot = 0; Slot < Count; ++Slot)
            {
                const int32 I = bAll ? Slot : Changed[Slot];
                const auto& Part = Parts[I];
                auto* Body = Part.Body.Get();
                if (Body && Part.Drill.Edited())
                {
                    AddDrilled(*Body,Part);
                    Body = nullptr;
                }
                const int32 Index = I/Size;
                if (!Body && !Batches.Contains(Index)) continue;
                // CanReuseBody 已核对规格、姿态和钻损。重编组不换盒，销毁后的旧弱引用仍须与空槽区分。
                auto& Previous = Batches.FindOrAdd(Index).Bodies[I%Size];
                const TWeakObjectPtr<UGHBuildingBox> Next(Body);
                if (Previous.HasSameIndexAndSerialNumber(Next)) continue;
                Previous = Next;
                Dirty.Add(Index);
            }
            for (int32 Index : Dirty)
            {
                auto& Batch = Batches.FindChecked(Index);
                auto* Visual = Batch.Visual.Get();
                FDynamicMesh3 Mesh;
                FVector Origin = Visual ? Visual->GetComponentLocation() : FVector::ZeroVector;
                for (int32 J = 0; J < Size; ++J)
                {
                    if (!Batch.Bodies[J].IsValid()) continue;
                    const auto& Part = Parts[Index*Size+J];
                    if (!Visual)
                    {
                        Visual = FBuildingView::MakeVisual(Scene,Material.Get());
                        Visual->ComponentTags.Add(TEXT("HomeBuildingBatch"));
                        Origin = Part.Pose().GetLocation();
                        Visual->SetWorldLocation(Origin);
                        Batch.Visual = Visual;
                    }
                    Append(Mesh,Part,Origin);
                }
                if (!Mesh.TriangleCount())
                {
                    if (Visual) Visual->DestroyComponent();
                    Batches.Remove(Index);
                    continue;
                }
                Visual->SetMesh(MoveTemp(Mesh));
                if (!Visual->IsRegistered()) Visual->RegisterComponent();
            }
        }
    };

    void FBuildingView::BindScene(AGHHomeScene& Scene, TConstArrayView<FPiece> Pieces, UMaterialInterface* Material)
    {
        // 现场持有批次。切回星图时仍同步，重新进入同一现场无需重建或重复订阅。
        if (Scene.OnBuildingsChanged.IsBound()) return;
        auto Display = MakeShared<FBuildingBatches>();
        Display->Material.Reset(Material);
        Scene.OnBuildingsChanged.BindLambda([&Scene,Display](TConstArrayView<FPiece> Parts, TConstArrayView<int32> Changed)
        {
            Display->Sync(Scene,Parts,Changed);
        });
        if (Scene.IsReady()) Display->Sync(Scene,Pieces,{});
    }
}
