#include "Building/GHHomeBuilding.h"
#include "Building/GHBlockMaterial.h"
#include <gametools/destruction/stability.hpp>

namespace GH::Building
{
    // 模块等效质量与接头限值为游戏参数。长度用厘米，重量和力矩用 kN、kN·m。
    double FPiece::MassKg() const
    {
        switch (Kind)
        {
        case EPart::Block:
        {
            double Total = 0;
            for (int32 I = 0; I < Cells.Num(); I += 2) Total += Block::MassKg(Block::MatAt(Cells,I));
            return Total;
        }
        case EPart::Roof: return 1200;
        case EPart::Beam: return 240;
        case EPart::Post: return 220;
        case EPart::Wall: return 560 * Wall::Fraction(Cells);
        case EPart::Foundation: return 1600 + FoundationDepth * 8;
        }
        return 0;
    }

    // 调用方已筛选同一地基上的固定构件。试放与坍塌计算使用相同的接头位置。
    bool FPiece::Supports(const FPiece& Upper) const
    {
        if (FloorId != Upper.FloorId || Upper.BrokenSupports.Contains(Id)) return false;
        switch (Upper.Kind)
        {
        case EPart::Roof:
            return Kind == EPart::Beam || Kind == EPart::Post;
        case EPart::Beam:
            return (Kind == EPart::Wall && Slot == Upper.Slot && Wall::Top(Cells)) ||
                (Kind == EPart::Post && (Slot == Upper.Slot || (Slot+1)%4 == Upper.Slot));
        case EPart::Block:
        {
            if (Kind != EPart::Foundation) return false;
            for (int32 I = 0; I < Upper.Cells.Num(); I += 2)
                if (Block::Coord(Block::KeyAt(Upper.Cells,I)).Y == 0) return true;
            return false;
        }
        case EPart::Post:
            return Kind == EPart::Foundation && (Upper.JointDamageA < JointHealth || Upper.JointDamageB < JointHealth);
        case EPart::Wall:
            return Kind == EPart::Foundation && Wall::Base(Upper.Cells);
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
            double Capacity = 0;
        };

        // 整墙按原有 14 件预留，切出多个独立片段时允许扩容。
        using FNodes = TArray<FNode, TInlineAllocator<14>>;
        using FCuts = TArray<uint64, TInlineAllocator<28>>;

        bool Intact(const FPiece& Post, const FPiece& Base, uint8 Index, const FCuts& Cuts)
        {
            return Post.JointDamage(Index) < JointHealth && !Cuts.Contains(PostJointId(Post, Base, Index));
        }

        // 静载仍按支点而非端点数量分力。旧的整对断边优先于两个柱脚的局部耐久。
        bool Connected(const FNode& Upper, const FNode& Lower, const FCuts& Cuts)
        {
            if (!Lower.Part->Supports(*Upper.Part) || Cuts.Contains(JointId(*Upper.Part, *Lower.Part))) return false;
            return Upper.Part->Kind != EPart::Post || Intact(*Upper.Part, *Lower.Part, 0, Cuts) ||
                Intact(*Upper.Part, *Lower.Part, 1, Cuts);
        }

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

        // 试放与拆件共用单轮静载计算。下层失效后，上层在下一轮重新分配载荷。
        bool ApplyLoads(FNodes& Nodes, FCuts& Cuts, TArray<int32>* Failed = nullptr)
        {
            bool bChanged = false;
            for (auto& Node : Nodes)
            {
                Node.Weight = Node.Part->MassKg() * .0098;
                // 梁的接头在墙顶中心，墙片自重作用在实际格心的平均位置。
                FVector2D Center = Node.Center;
                if (Node.Part->Kind == EPart::Block)
                {
                    const auto& Cells = Node.Part->Cells;
                    Node.Capacity = 0;
                    Node.FirstMoment = FVector2D::ZeroVector;
                    for (int32 I = 0; I < Cells.Num(); I += 2)
                    {
                        const auto Cell = Block::Coord(Block::KeyAt(Cells,I));
                        const auto Mat = Block::MatAt(Cells,I);
                        const auto Point = Block::Center(Cell);
                        Node.FirstMoment += FVector2D(Point.X,Point.Y) * (Block::MassKg(Mat) * .0098);
                        if (Cell.Y == 0) Node.Capacity += Block::CapacityKN(Mat);
                    }
                    continue;
                }
                if (!Node.Part->Cells.IsEmpty())
                {
                    const FVector Offset = Node.Part->Floor.InverseTransformVector(
                        Node.Part->Pose().TransformVector(Wall::Centroid(Node.Part->Cells)));
                    Center += FVector2D(Offset.X, Offset.Y);
                }
                Node.FirstMoment = Center * Node.Weight;
            }
            for (const auto Kind : {EPart::Roof, EPart::Beam, EPart::Post, EPart::Wall, EPart::Block, EPart::Foundation})
            for (auto& Node : Nodes)
            {
                if (Node.bFailed || Node.Part->Kind != Kind) continue;
                TArray<FNode*,TInlineAllocator<8>> Below;
                for (auto& Other : Nodes)
                    if (!Other.bFailed && Connected(Node, Other, Cuts)) Below.Add(&Other);

                bool bStable = Kind == EPart::Foundation ? BearsLoad(Node) : !Below.IsEmpty();
                if (Kind == EPart::Block) bStable &= Node.Weight <= Node.Capacity;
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
                    // 只切断本轮承受了过载的下接头。地基失稳只撤锚，不切断上面的柱墙。
                    for (const FNode* Support : Below) Cuts.Add(JointId(*Node.Part, *Support->Part));
                    Node.bFailed = true;
                    if (Failed) Failed->Add(Node.Index);
                    bChanged = true;
                    continue;
                }
                for (FNode* Support : Below)
                {
                    Support->Weight += Node.Weight / Below.Num();
                    Support->FirstMoment += Node.FirstMoment / Below.Num();
                }
            }
            return bChanged;
        }
    }

    TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor, const FPiece* Candidate)
    {
        FNodes Nodes;
        const auto Add = [&](const FPiece& P, int32 Index)
        {
            const auto Local = Floor.InverseTransformPosition(P.Pose().GetLocation());
            Nodes.Add(FNode{&P, Index, FVector2D(Local.X, Local.Y)});
        };
        for (int32 I = 0; I < Pieces.Num(); ++I)
            if (Pieces[I].Fixed() && Pieces[I].Floor.Equals(Floor,.01)) Add(Pieces[I],I);
        if (Candidate) Add(*Candidate, Pieces.Num());

        FCuts Cuts;
        TArray<int32> Failed;
        while (ApplyLoads(Nodes, Cuts, &Failed)) {}
        return Failed;
    }

    // D3 只沿下件到上件传播。当前模板仍由静载限制高度和悬挑，不额外扣减跨距预算。
    static gametools::destruction::SupportResult DirectedSupport(std::span<const std::uint64_t> Ids,
        std::span<const std::uint64_t> Bases, std::span<const gametools::destruction::Connection> Links)
    {
        namespace D = gametools::destruction;
        std::vector<D::StabilityNode> Nodes;
        std::vector<D::Anchor> Anchors;
        std::vector<D::StabilityEdge> Edges;
        Nodes.reserve(Ids.size());
        Edges.reserve(Links.size());
        for (auto Id : Ids) Nodes.push_back({Id});
        for (auto Base : Bases) Anchors.push_back({Base, 0});
        for (const auto& Link : Links) Edges.push_back({Link.id, Link.a, Link.b, std::nullopt, 0});
        auto Graph = D::analyze_stability(Nodes, Anchors, Edges);
        if (Graph.status != D::StabilityStatus::Success) return {D::SupportStatus::InvalidInput, {}};
        return {D::SupportStatus::Success, MoveTemp(Graph.detached_groups)};
    }

    static TArray<TArray<int32>> SolveGroups(FNodes& Nodes, TConstArrayView<uint64> Broken, bool bDirected)
    {
        namespace D = gametools::destruction;
        FCuts Cuts;
        for (uint64 Id : Broken) Cuts.Add(Id);
        std::vector<D::NodeId> Ids, Anchors;
        std::vector<D::Connection> Links;
        for (const FNode& Node : Nodes) Ids.push_back(Node.Part->Id);
        for (;;)
        {
            Anchors.clear();
            Links.clear();
            for (const FNode& Upper : Nodes)
            {
                const auto& Part = *Upper.Part;
                if (!Upper.bFailed && Part.Kind == EPart::Foundation && Part.Contacts)
                    Anchors.push_back(Part.Id);
                // 失稳构件不能通过上层反向悬挂。两端都脱落时，仍保留未断裂的内部接头。
                for (const FNode& Lower : Nodes)
                {
                    if (Upper.bFailed != Lower.bFailed || !Connected(Upper, Lower, Cuts)) continue;
                    const auto Add = [&](uint64 Id) { Links.push_back({Id, uint64(Part.Id), uint64(Lower.Part->Id)}); };
                    if (bDirected && Part.Kind == EPart::Post)
                    {
                        for (uint8 I = 0; I < 2; ++I)
                            if (Intact(Part, *Lower.Part, I, Cuts)) Add(PostJointId(Part, *Lower.Part, I));
                    }
                    else Add(JointId(Part, *Lower.Part));
                }
            }
            const auto Graph = bDirected ? DirectedSupport(Ids, Anchors, Links) : D::analyze_support(Ids, Anchors, Links);
            if (Graph.status != D::SupportStatus::Success) return {};
            bool bChanged = false;
            for (const auto& Group : Graph.detached_groups)
            for (auto Id : Group)
            {
                auto* Node = Nodes.FindByPredicate([Id](const FNode& N) { return uint64(N.Part->Id) == Id; });
                bChanged |= !Node->bFailed;
                Node->bFailed = true;
            }
            // 先排除失去锚点的构件，再对仍连通部分传力。每次重算至少多一个失效构件。
            if (ApplyLoads(Nodes, Cuts) || bChanged) continue;
            TArray<TArray<int32>> Groups;
            for (const auto& Group : Graph.detached_groups)
            {
                auto& Members = Groups.AddDefaulted_GetRef();
                for (auto Id : Group) Members.Add(int32(Id));
            }
            return Groups;
        }
    }

    TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId, TConstArrayView<uint64> Broken)
    {
        if (FloorId <= 0) return {};
        FNodes Nodes;
        for (const auto& P : Pieces)
        {
            if (!P.Fixed() || P.FloorId != FloorId) continue;
            if (P.Id <= 0) return {};
            const auto Local = P.Floor.InverseTransformPosition(P.Pose().GetLocation());
            Nodes.Add(FNode{&P, INDEX_NONE, FVector2D(Local.X, Local.Y)});
        }
        if (Nodes.IsEmpty()) return {};
        // 按稳定 ID 固定分力求和顺序。数组重排不会改变临界载荷或输出组序。
        Nodes.Sort([](const FNode& A, const FNode& B) { return A.Part->Id < B.Part->Id; });
        // 只在涉及柱脚战损时切换裁决。开发构建从同一初始状态复算两条路径，比较静载收敛后的分组。
        const bool bDirected = !Broken.IsEmpty() || Nodes.ContainsByPredicate([](const FNode& N)
        {
            return N.Part->JointDamageA || N.Part->JointDamageB;
        });
#if WITH_DEV_AUTOMATION_TESTS
        if (Nodes.ContainsByPredicate([](const FNode& N) { return N.Part->Kind == EPart::Post; }))
        {
            auto Shadow = Nodes;
            const auto Legacy = SolveGroups(Shadow, Broken, false);
            const auto Directed = SolveGroups(Nodes, Broken, true);
            if (Legacy != Directed)
                UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven support mismatch floor=%d D1=%d D3=%d"),
                    FloorId, Legacy.Num(), Directed.Num());
            return bDirected ? Directed : Legacy;
        }
#endif
        return SolveGroups(Nodes, Broken, bDirected);
    }
}
