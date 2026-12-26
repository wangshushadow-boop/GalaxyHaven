#pragma once

#include "CoreMinimal.h"
#include <algorithm>

namespace GH::Building::Validation
{
    // 按最宽轴的中位数二分，树高只由数组长度决定。不为构件间的空白、巨大坐标跨度分配网格。
    class FShapeBounds
    {
        struct FNode
        {
            FBox Bounds{ForceInit};
            int32 Begin = 0;
            int32 End = 0;
            int32 Right = INDEX_NONE;
        };
        TArray<FBox> Boxes;
        TArray<int32> Order;
        TArray<FNode> Nodes;

        int32 Build(int32 Begin, int32 End)
        {
            const int32 Index = Nodes.AddDefaulted();
            FBox Bounds(ForceInit);
            for (int32 I = Begin; I < End; ++I) Bounds += Boxes[Order[I]];
            Nodes[Index] = {Bounds,Begin,End};
            if (End-Begin <= 8) return Index;
            const auto Size = Bounds.GetSize();
            const int32 Axis = Size.Z == Size.GetMax() ? 2 : Size.X > Size.Y ? 0 : 1;
            const int32 Mid = Begin + (End-Begin)/2;
            auto* Data = Order.GetData();
            std::nth_element(Data+Begin,Data+Mid,Data+End,[&](int32 A,int32 B)
            {
                return Boxes[A].GetCenter()[Axis] < Boxes[B].GetCenter()[Axis];
            });
            Build(Begin,Mid);
            const int32 Right = Build(Mid,End);
            Nodes[Index].Right = Right;
            return Index;
        }

    public:
        using FHits = TArray<int32,TInlineAllocator<16>>;

        explicit FShapeBounds(TArray<FBox>&& InBoxes) : Boxes(MoveTemp(InBoxes))
        {
            Order.Reserve(Boxes.Num());
            for (int32 I = 0; I < Boxes.Num(); ++I) Order.Add(I);
            if (!Boxes.IsEmpty()) Build(0,Boxes.Num());
        }

        const FBox& operator[](int32 I) const { return Boxes[I]; }
        FBox GetRegion() const { return Nodes.IsEmpty() ? FBox(ForceInit) : Nodes[0].Bounds; }

#if WITH_DEV_AUTOMATION_TESTS
        SIZE_T GetAllocatedSize() const
        {
            return Boxes.GetAllocatedSize()+Order.GetAllocatedSize()+Nodes.GetAllocatedSize();
        }
#endif

        void Find(const FBox& Region, FHits& Hits, int32 Before = MAX_int32) const
        {
            Hits.Reset();
            if (Nodes.IsEmpty()) return;
            TArray<int32,TInlineAllocator<32>> Stack;
            Stack.Add(0);
            while (!Stack.IsEmpty())
            {
                const int32 Index = Stack.Pop(EAllowShrinking::No);
                const auto& Node = Nodes[Index];
                if (!Region.Intersect(Node.Bounds)) continue;
                if (Node.Right == INDEX_NONE)
                {
                    for (int32 I = Node.Begin; I < Node.End; ++I)
                        if (Order[I] < Before && Region.Intersect(Boxes[Order[I]])) Hits.Add(Order[I]);
                }
                else
                {
                    Stack.Add(Node.Right);
                    Stack.Add(Index+1);
                }
            }
            Hits.Sort();
        }
    };
}
