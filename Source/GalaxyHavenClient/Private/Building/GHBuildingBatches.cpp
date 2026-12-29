#include "Building/GHBuildingView.h"
#include "Building/GHPartShape.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHHomeScene.h"
#include "UObject/StrongObjectPtr.h"

namespace GH::Building
{
    using UE::Geometry::FDynamicMesh3;
    using UE::Geometry::FIndex3i;

    // 槽位随现场记录保持稳定。只合并显示，命中和编辑仍由各件原有的碰撞盒定位。
    struct FBuildingBatches
    {
        static constexpr int32 Size = FBuildingView::BatchSize;
        static constexpr int32 DistantSize = Size * 8;
        using FVisual = TWeakObjectPtr<UDynamicMeshComponent>;
        struct FBatch
        {
            FVisual Visual;
            TWeakObjectPtr<UGHBuildingBox> Bodies[Size];
        };
        TMap<int32,FBatch> Batches;
        TMap<int32,FVisual> Distant;
        TBitArray<> DistantSlots;
        TArray<FVector> Corners;
        TArray<int32> Indices;
        TMap<FIntVector,TUniquePtr<FDynamicMesh3>> StockMeshes;
        TStrongObjectPtr<UMaterialInterface> Material;
        TStrongObjectPtr<UMaterialInterface> DistantMaterial;

        // 每档方材复用相同的拓扑与纹理坐标，截短只改变轴向比例。
        void Append(FDynamicMesh3& Mesh, const FPiece& Part, FVector Origin)
        {
            auto& Stock = StockMeshes.FindOrAdd(FIntVector(Part.Spec.Material,Part.Spec.Finish,int32(Part.Spec.Shape)));
            if (!Stock)
            {
                FPartGeometry Block;
                Block.Kind = EPart::Module;
                Block.Spec.Shape = Part.Spec.Shape;
                Block.Spec.Material = Part.Spec.Material;
                Block.Spec.Finish = Part.Spec.Finish;
                Stock = MakeUnique<FDynamicMesh3>(FBuildingView::BodyMesh(Block));
            }
            if (!Mesh.HasAttributes()) Mesh.EnableMatchingAttributes(*Stock);
            FDynamicMesh3::FAppendInfo Info;
            Mesh.AppendWithOffsets(*Stock,&Info);
            auto Pose = Part.Pose();
            Pose.AddToTranslation(-Origin);
            Pose.MultiplyScale3D(FVector(1.,1.,Module::SpanCm(Part.Spec)/Module::StockCm(Part.Spec.Shape)));
            for (int32 I = Info.VertexOffset; I < Info.VertexOffset+Info.NumVertex; ++I)
                Mesh.SetVertex(I,Pose.TransformPosition(Mesh.GetVertex(I)),false);
        }

        // 远景按余盒复用方块的八个角，省去逐面拆点和每件独立组件。保留截短、钻损及桥面缺口。
        void AppendDistant(FDynamicMesh3& Mesh, const FPiece& Part, FVector Origin)
        {
            if (Corners.IsEmpty())
            {
                FPartGeometry Block;
                Block.Kind = EPart::Module;
                Block.Spec.Shape = EGHShape::Cube;
                Module::Mesh(Block,Corners,Indices);
                for (auto& P : Corners) P /= Module::HalfWidth;
            }
            if (!Mesh.HasAttributes())
            {
                Mesh.EnableAttributes();
                Mesh.Attributes()->EnablePrimaryColors();
            }
            auto* Colors = Mesh.Attributes()->PrimaryColors();
            auto Pose = Part.Pose();
            Pose.AddToTranslation(-Origin);
            const auto Paint = FBuildingView::Paint(Part.Spec);
            FBox Stock;
            for (const auto& Region : Part.Regions(Stock))
            {
                const int32 Base = Mesh.VertexCount();
                const FVector Center = Region.GetCenter(), Extent = Region.GetExtent();
                for (const auto& P : Corners)
                {
                    Mesh.AppendVertex(Pose.TransformPosition(Center + P*Extent));
                    // 同一角相邻三个面的平均明暗，切换时沿用近景的材质和饰面。
                    const auto C = Paint * float(.65 + .09*P.Z + .04*P.X - .03*P.Y);
                    Colors->AppendElement(FVector4f(C.R,C.G,C.B,1.f));
                }
                for (int32 I = 0; I < Indices.Num(); I += 3)
                {
                    const FIndex3i Face(Base+Indices[I],Base+Indices[I+2],Base+Indices[I+1]);
                    Colors->SetTriangle(Mesh.AppendTriangle(Face),Face);
                }
            }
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

        void Rebuild(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, int32 Index, FVisual& Ref, bool bDistant)
        {
            const int32 Span = bDistant ? DistantSize : Size;
            auto* Visual = Ref.Get();
            FDynamicMesh3 Mesh;
            FVector Origin = Visual ? Visual->GetComponentLocation() : FVector::ZeroVector;
            const int32 End = FMath::Min((Index+1)*Span, Parts.Num());
            for (int32 I = Index * Span; I < End; ++I)
            {
                const auto& Part = Parts[I];
                const bool bVisible = bDistant ? bool(DistantSlots[I]) : Part.Active() && !Part.Drill.Edited();
                if (!bVisible) continue;
                if (!Visual)
                {
                    Visual = FBuildingView::MakeVisual(Scene,bDistant ? DistantMaterial.Get() : Material.Get());
                    Visual->ComponentTags.Add(bDistant ? TEXT("HomeBuildingDistant") : TEXT("HomeBuildingBatch"));
                    Origin = Part.Pose().GetLocation();
                    Visual->SetWorldLocation(Origin);
                    Ref = Visual;
                }
                if (bDistant) AppendDistant(Mesh,Part,Origin);
                else Append(Mesh,Part,Origin);
            }
            if (!Mesh.TriangleCount())
            {
                if (Visual) Visual->DestroyComponent();
                Ref.Reset();
                return;
            }
            Visual->SetMesh(MoveTemp(Mesh));
            if (!Visual->IsRegistered()) Visual->RegisterComponent();
        }

        void Sync(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, TConstArrayView<int32> Changed)
        {
            TSet<int32,DefaultKeyFuncs<int32>,TInlineSetAllocator<4>> Dirty, DirtyDistant;
            const bool bAll = Changed.IsEmpty();
            // 整份快照缩短时，末尾旧槽位没有对应的新记录，也需要撤掉原来的显示。
            if (bAll)
            {
                for (const auto& Pair : Batches)
                    if ((Pair.Key + 1) * Size > Parts.Num()) Dirty.Add(Pair.Key);
                for (const auto& Pair : Distant)
                    if ((Pair.Key + 1) * DistantSize > Parts.Num()) DirtyDistant.Add(Pair.Key);
            }
            DistantSlots.SetNum(Parts.Num(),false);
            const int32 Count = bAll ? Parts.Num() : Changed.Num();
            for (int32 Slot = 0; Slot < Count; ++Slot)
            {
                const int32 I = bAll ? Slot : Changed[Slot];
                const auto& Part = Parts[I];
                // 一个槽位只进一种显示。远处没有碰撞体可比，记录变更也必须刷新简模。
                auto* Body = Part.Fixed() ? Part.Body.Get() : nullptr;
                const bool bDistant = !Body && Part.Fixed() && Part.BoxCount() > 0;
                if (bDistant || DistantSlots[I]) DirtyDistant.Add(I / DistantSize);
                DistantSlots[I] = bDistant;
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
                auto& Ref = Batches.FindChecked(Index).Visual;
                Rebuild(Scene,Parts,Index,Ref,false);
                if (!Ref.IsValid()) Batches.Remove(Index);
            }
            for (int32 Index : DirtyDistant)
            {
                auto& Ref = Distant.FindOrAdd(Index);
                Rebuild(Scene,Parts,Index,Ref,true);
                if (!Ref.IsValid()) Distant.Remove(Index);
            }
        }
    };

    void FBuildingView::BindScene(AGHHomeScene& Scene, TConstArrayView<FPiece> Pieces, UMaterialInterface* Material)
    {
        LocalScene = &Scene;
        PreviewBase = Material;
        // 现场持有批次。切回星图时仍同步，重新进入同一现场无需重建或重复订阅。
        if (Scene.OnBuildingsChanged.IsBound()) return;
        auto Display = MakeShared<FBuildingBatches>();
        Display->Material.Reset(BodyMaterial(Material));
        Display->DistantMaterial.Reset(Material);
        Scene.OnBuildingsChanged.BindLambda([&Scene,Display](TConstArrayView<FPiece> Parts, TConstArrayView<int32> Changed)
        {
            Display->Sync(Scene,Parts,Changed);
        });
        Display->Sync(Scene,Pieces,{});
    }
}
