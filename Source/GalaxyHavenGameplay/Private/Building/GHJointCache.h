#pragma once

#include "Building/GHHomeBuilding.h"
#include "Containers/LruCache.h"
#include <gametools/destruction/solver.hpp>

namespace GH::Building
{
    // 每个世界独立持有。只保存局部几何和未乘规则倍率的接头极限，不保存现场槽位或载荷结果。
    struct FJointCache
    {
        struct FJoint
        {
            uint64 Upper = 0, Lower = 0;
            double Limit = 0.;
            bool bCutChanged = false;
        };
        TLruCache<uint64,FJoint> Joints{65536};
        gametools::destruction::StructureSolver Solver;

        // 同一编号可以反复用于不同预览。只把标记带入本轮图，后续插入淘汰端点也不会留下悬空引用。
        uint64 Observe(const FPiece& Part)
        {
            auto* Shape = Shapes.FindAndTouch(Part.Id);
            if (!Shape)
            {
                if (Shapes.Num() == Shapes.Max()) Evict();
                Shape = &Shapes.AddUninitialized_GetRef(Part.Id);
            }
            auto Spec = Part.Spec;
            Spec.Finish = 0; // 饰面只影响外观。材质仍决定接头容量。
            const auto Pose = Part.Pose();
            const bool bGeometry = !Shape->Stamp || Shape->Spec != Spec ||
                !Shape->Floor.Equals(Part.Floor,0.) || !Shape->Pose.Equals(Pose,0.) || Shape->Drill != Part.Drill;
            if (!bGeometry && Shape->Faces == Part.BrokenFaces) return Shape->Stamp;

            ExtraBytes -= Shape->Bytes();
            if (bGeometry)
            {
                Shape->Floor = Part.Floor;
                Shape->Pose = Pose;
                Shape->Spec = Spec;
                Shape->Drill = Part.Drill;
                Shape->Stamp = ++Serial;
            }
            else
            {
                // 断口可能被裁剪、移除或换边。只失效对应的构件对，正反向接头分别以各自上件为基准。
                const auto Invalidate = [this,&Part](const auto& From, const auto& To)
                {
                    for (const auto& Face : From)
                        if (!To.Contains(Face))
                        {
                            if (auto* J = Joints.Find(JointId(Part.Id,Face.LowerId))) J->bCutChanged = true;
                            if (auto* J = Joints.Find(JointId(Face.LowerId,Part.Id))) J->bCutChanged = true;
                        }
                };
                Invalidate(Shape->Faces,Part.BrokenFaces);
                Invalidate(Part.BrokenFaces,Shape->Faces);
            }
            Shape->Faces = Part.BrokenFaces;
            ExtraBytes += Shape->Bytes();
            const uint64 Stamp = Shape->Stamp;
            // 余盒和断口随损伤增长，在条目上限外再限制动态数组容量。
            while (ExtraBytes > 16*1024*1024) Evict();
            return Stamp;
        }

    private:
        struct FShape
        {
            FTransform Floor, Pose;
            FGHPartSpec Spec;
            FGHDrillShape Drill;
            TArray<FGHBrokenFace> Faces;
            uint64 Stamp = 0;

            SIZE_T Bytes() const { return Drill.Boxes.GetAllocatedSize()+Faces.GetAllocatedSize(); }
        };
        TLruCache<int32,FShape> Shapes{16384};
        uint64 Serial = 0;
        SIZE_T ExtraBytes = 0;

        void Evict() { ExtraBytes -= Shapes.RemoveLeastRecent().Bytes(); }
    };
}
