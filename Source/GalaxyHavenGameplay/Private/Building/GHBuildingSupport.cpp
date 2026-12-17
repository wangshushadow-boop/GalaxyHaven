#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    // 模块等效质量与接头限值为游戏参数。长度用厘米，重量和力矩用 kN、kN·m。
    double FPiece::MassKg() const
    {
        switch (Kind)
        {
        case EPart::Roof: return 1200;
        case EPart::Beam: return 240;
        case EPart::Post: return 220;
        case EPart::Wall: return 560;
        case EPart::Foundation: return 1600 + FoundationDepth * 8;
        }
        return 0;
    }

    // 调用方已筛选同一地基上的固定构件。试放与坍塌计算使用相同的接头位置。
    bool FPiece::Supports(const FPiece& Upper) const
    {
        switch (Upper.Kind)
        {
        case EPart::Roof:
            return Kind == EPart::Beam || Kind == EPart::Post;
        case EPart::Beam:
            return (Kind == EPart::Wall && Slot == Upper.Slot) ||
                (Kind == EPart::Post && (Slot == Upper.Slot || (Slot+1)%4 == Upper.Slot));
        case EPart::Post:
        case EPart::Wall:
            return Kind == EPart::Foundation;
        default:
            return false;
        }
    }

    namespace
    {
        struct FNode
        {
            const FPiece* Part;
            int32 Index;
            FVector2D Center;
            double Weight = 0;
            FVector2D FirstMoment = FVector2D::ZeroVector;
            bool bFailed = false;
        };

        // 接触点围成的区域必须覆盖合力作用点。保留 10 cm 误差，避免边界浮点抖动。
        bool BearsLoad(const FNode& Base)
        {
            TArray<FVector2D,TInlineAllocator<9>> Points;
            for (int32 I = 0; I < 9; ++I)
                if (Base.Part->Contacts & (1 << I)) Points.Add(FVector2D((I/3-1)*192, (I%3-1)*192));
            if (Points.Num() < 3 || Base.Weight > 25 * Points.Num()) return false;
            const FVector2D Center = Base.FirstMoment / Base.Weight;
            bool bHasArea = false;
            for (int32 I = 0; I < Points.Num(); ++I)
            for (int32 J = I+1; J < Points.Num(); ++J)
            {
                const auto Axis = (Points[J] - Points[I]).GetSafeNormal();
                const double Distance = Axis ^ (Center - Points[I]);
                bool Left = false, Right = false;
                for (const auto& Point : Points)
                {
                    const double D = Axis ^ (Point - Points[I]);
                    Left |= D > .01;
                    Right |= D < -.01;
                }
                bHasArea |= Left || Right;
                if ((!Left && Distance > 10) || (!Right && Distance < -10)) return false;
            }
            return bHasArea;
        }
    }

    TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor, const FPiece* Candidate)
    {
        // 一块地基最多 14 个构件。相邻地基仅拼接，不共享承重接头。
        TArray<FNode,TInlineAllocator<14>> Nodes;
        const auto Add = [&](const FPiece& P, int32 Index)
        {
            const auto Local = Floor.InverseTransformPosition(P.Pose().GetLocation());
            Nodes.Add(FNode{&P, Index, FVector2D(Local.X, Local.Y)});
        };
        for (int32 I = 0; I < Pieces.Num(); ++I)
            if (Pieces[I].Fixed() && Pieces[I].Floor.Equals(Floor,.01)) Add(Pieces[I],I);
        if (Candidate) Add(*Candidate, Pieces.Num());

        // 先向下传力。任一接头失效后移除相应节点，重新分配剩余载荷，直到没有新的断裂。
        TArray<int32> Failed;
        bool bChanged;
        do
        {
            bChanged = false;
            for (auto& Node : Nodes)
            {
                Node.Weight = Node.Part->MassKg() * .0098;
                Node.FirstMoment = Node.Center * Node.Weight;
            }
            for (const auto Kind : {EPart::Roof, EPart::Beam, EPart::Post, EPart::Wall, EPart::Foundation})
            for (auto& Node : Nodes)
            {
                if (Node.bFailed || Node.Part->Kind != Kind) continue;
                TArray<FNode*,TInlineAllocator<8>> Below;
                for (auto& Other : Nodes)
                    if (!Other.bFailed && Other.Part->Supports(*Node.Part)) Below.Add(&Other);

                bool bStable = Kind == EPart::Foundation ? BearsLoad(Node) : !Below.IsEmpty();
                if (Kind == EPart::Post) bStable &= Node.Weight <= 16;
                if (Kind == EPart::Wall) bStable &= Node.Weight <= 36;
                if (Kind == EPart::Beam) bStable &= Node.Weight <= 20;
                if (Below.Num() == 1 && (Kind == EPart::Roof || Kind == EPart::Beam))
                {
                    const double Torque = (Node.FirstMoment - Below[0]->Center * Node.Weight).Size() / 100;
                    bStable &= Torque <= 18;
                }
                if (!bStable)
                {
                    Node.bFailed = true;
                    Failed.Add(Node.Index);
                    bChanged = true;
                    continue;
                }
                for (FNode* Support : Below)
                {
                    Support->Weight += Node.Weight / Below.Num();
                    Support->FirstMoment += Node.FirstMoment / Below.Num();
                }
            }
        } while (bChanged);
        return Failed;
    }
}
