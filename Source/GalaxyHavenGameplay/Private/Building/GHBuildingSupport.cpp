#include "Building/GHBuildingLoad.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBlockMaterial.h"
#include "Galaxy/GHGalaxyGameState.h"
#include <gametools/destruction/stability.hpp>
#include <gametools/destruction/footprint.hpp>

namespace GH::Building
{
    double FPiece::MassKg() const
    {
        if (Drill.Edited())
        {
            auto Original = *this;
            Original.Drill = {};
            return Original.MassKg() * Drill.Remaining;
        }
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
        case EPart::Wall: return WallProfile().MassKg * Wall::Fraction(Cells);
        case EPart::Foundation: return 1600 + FoundationDepth * 8;
        case EPart::Deck: return Load::DeckKg;
        case EPart::StairDeck: return Load::StairDeckKg;
        case EPart::Stairs: return Load::StairsKg;
        case EPart::Decor: return Load::DecorKg;
        case EPart::Fence: return Load::FenceKg;
        }
        return 0;
    }

    // 同一根不能跨层借支撑。上层通过实际安装板传力，楼梯和摆件不向外供力。
    bool FPiece::Supports(const FPiece& Upper) const
    {
        if (!HasSupportJoint(Upper)) return false;
        if (!Drill.Edited() && !Upper.Drill.Edited()) return true;
        // 断开的梁柱仍保留可见余料，但两端不再作为一根完整的承重件传力。
        if ((Kind == EPart::Post || Kind == EPart::Beam) && !Drill.Connected()) return false;
        const auto Relative = Upper.Pose().GetRelativeTransform(Pose());
        const auto LowerBoxes = CollisionBoxes();
        for (const auto& Box : Upper.CollisionBoxes())
        {
            const FBox Area = FBox::BuildAABB(Box.Center,Box.Extent).TransformBy(Relative).ExpandBy(.5);
            if (LowerBoxes.ContainsByPredicate([&](const auto& Lower) {
                return Area.Intersect(FBox::BuildAABB(Lower.Center,Lower.Extent));
            })) return true;
        }
        return false;
    }

    bool FPiece::HasSupportJoint(const FPiece& Upper) const
    {
        if (FloorId != Upper.FloorId || Id == Upper.Id || Upper.BrokenSupports.Contains(Id)) return false;
        const bool SameSurface = Level == Upper.Level && HostId == Upper.HostId;
        switch (Upper.Kind)
        {
        case EPart::Deck:
        case EPart::StairDeck:
        case EPart::Roof:
            return SameSurface && (Kind == EPart::Beam || Kind == EPart::Post);
        case EPart::Beam:
            return SameSurface && ((Kind == EPart::Wall && !bDoorFrame && Slot == Upper.Slot && Wall::Top(Cells)) ||
                (Kind == EPart::Post && (Slot < 4 ? Slot == Upper.Slot || (Slot+1)%4 == Upper.Slot :
                    Slot == Upper.Slot + 4)));
        case EPart::Block:
            if (Kind != EPart::Foundation || Upper.Level) return false;
            for (int32 I = 0; I < Upper.Cells.Num(); I += 2)
                if (Block::Coord(Block::KeyAt(Upper.Cells,I)).Y == 0) return true;
            return false;
        case EPart::Post:
            return Geometry::OnSurface(Upper, *this) &&
                (Upper.JointDamageA < JointHealth || Upper.JointDamageB < JointHealth);
        case EPart::Wall:
            return Geometry::OnSurface(Upper, *this) && Wall::Base(Upper.Cells);
        case EPart::Decor:
            return Geometry::OnSurface(Upper, *this);
        case EPart::Stairs:
            return Kind == EPart::StairDeck && Level == 0 && Upper.Level == 0 && Upper.HostId == Id &&
                Upper.Rotation == Rotation && Upper.Floor.Equals(Floor,.01);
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
            int32 Above = 0;
            TArray<int32,TInlineAllocator<4>> Supports{};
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
        bool BearsLoad(const FNode& Base, double Scale)
        {
            TArray<FVector2D,TInlineAllocator<9>> Points;
            for (int32 I = 0; I < 9; ++I)
                if (Base.Part->Contacts & (1 << I))
                {
                    const auto Point = Base.Part->Footing(I);
                    Points.Add(FVector2D(Point.X,Point.Y));
                }
            if (Points.Num() < 3 || Base.Weight > Load::BearingKN * Points.Num() * Scale) return false;
            const FVector2D Center = Base.FirstMoment / Base.Weight;
            const double Margin = Base.Part->Kind == EPart::Fence ? 1. : Load::MarginCm;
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
                if ((!Left && Distance > Margin) || (!Right && Distance < -Margin)) return false;
            }
            return bHasArea;
        }

        // 试放与拆件共用单轮静载计算。下层失效后，上层在下一轮重新分配载荷。
        bool ApplyLoads(FNodes& Nodes, FCuts& Cuts, FLoadRules Rules, TArray<int32>* Failed = nullptr)
        {
            const double Scale = Rules.Scale;
            bool bChanged = false;
            for (auto& Node : Nodes)
            {
                Node.Above = 0;
                Node.Supports.Reset();
                Node.Weight = Node.Part->MassKg() * Load::WeightKN;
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
                        Node.FirstMoment += FVector2D(Point.X,Point.Y) * (Block::MassKg(Mat) * Load::WeightKN);
                        if (Cell.Y == 0) Node.Capacity += Block::CapacityKN(Mat);
                    }
                    continue;
                }
                if (Node.Part->Drill.Edited())
                {
                    FVector Moment = FVector::ZeroVector;
                    double Volume = 0.;
                    for (const auto& Box : Node.Part->Drill.Boxes)
                    {
                        Moment += Box.GetCenter() * Box.GetVolume();
                        Volume += Box.GetVolume();
                    }
                    if (Volume > 0.)
                    {
                        const FVector Offset = Node.Part->Floor.InverseTransformVector(
                            Node.Part->Pose().TransformVector(Moment / Volume));
                        Center += FVector2D(Offset.X,Offset.Y);
                    }
                }
                else if (!Node.Part->Cells.IsEmpty())
                {
                    const FVector Offset = Node.Part->Floor.InverseTransformVector(
                        Node.Part->Pose().TransformVector(Wall::Centroid(Node.Part->Cells)));
                    Center += FVector2D(Offset.X, Offset.Y);
                }
                Node.FirstMoment = Center * Node.Weight;
            }

            // 按实际接头做拓扑排序。一个下件无论有几个完好柱脚，都只接收一份载荷。
            for (auto& Upper : Nodes)
            {
                if (Upper.bFailed) continue;
                for (int32 I = 0; I < Nodes.Num(); ++I)
                {
                    auto& Lower = Nodes[I];
                    if (Lower.bFailed || !Connected(Upper, Lower, Cuts)) continue;
                    Upper.Supports.Add(I);
                    ++Lower.Above;
                }
            }
            TArray<int32,TInlineAllocator<16>> Order;
            for (int32 I = 0; I < Nodes.Num(); ++I)
                if (!Nodes[I].bFailed && !Nodes[I].Above) Order.Add(I);

            for (int32 Head = 0; Head < Order.Num(); ++Head)
            {
                auto& Node = Nodes[Order[Head]];
                const auto Kind = Node.Part->Kind;
                TArray<FNode*,TInlineAllocator<8>> Below;
                for (int32 I : Node.Supports)
                {
                    Below.Add(&Nodes[I]);
                    if (!--Nodes[I].Above) Order.Add(I);
                }

                bool bStable = IsRoot(Kind) ? BearsLoad(Node, Scale) : !Below.IsEmpty();
                if (IsDeck(Kind))
                {
                    // 下层支点投影形成支撑面。计入楼上构件的偏载，两支点时按有限线段算。
                    TArray<gametools::destruction::SupportPoint, TInlineAllocator<12>> Points;
                    for (const FNode* Support : Below)
                        Points.Add({Support->Center.X, Support->Center.Y});
                    const FVector2D LoadPoint = Node.FirstMoment / Node.Weight;
                    bStable = gametools::destruction::supports_load(
                        {Points.GetData(), size_t(Points.Num())}, {LoadPoint.X, LoadPoint.Y}, Rules.DeckMarginCm);
                }
                if (Kind == EPart::Block) bStable &= Node.Weight <= Node.Capacity * Scale;
                if (Kind == EPart::Post) bStable &= Node.Weight <= Load::PostKN * Scale * Node.Part->Drill.Remaining;
                if (Kind == EPart::Wall)
                    bStable &= Node.Weight <= Node.Part->WallProfile().CapacityKN * Scale;
                if (Kind == EPart::Beam) bStable &= Node.Weight <= Load::BeamKN * Scale * Node.Part->Drill.Remaining;
                if (Below.Num() == 1 && (Kind == EPart::Roof || Kind == EPart::Beam))
                {
                    const double Torque = (Node.FirstMoment - Below[0]->Center * Node.Weight).Size() / 100;
                    bStable &= Torque <= Load::MomentKNm * Scale;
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
            // 未出队的构件存在循环依赖，不能由环内成员相互承重。
            for (auto& Node : Nodes)
                if (!Node.bFailed && Node.Above)
                {
                    Node.bFailed = true;
                    if (Failed) Failed->Add(Node.Index);
                    bChanged = true;
                }
            return bChanged;
        }
    }

    TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor, const FPiece* Candidate, FLoadRules Rules)
    {
        FNodes Nodes;
        const auto Add = [&](const FPiece& P, int32 Index)
        {
            const auto Local = Floor.InverseTransformPosition(P.Pose().GetLocation());
            Nodes.Add(FNode{&P, Index, FVector2D(Local.X, Local.Y)});
        };
        for (int32 I = 0; I < Pieces.Num(); ++I)
            if (Pieces[I].Fixed() && Pieces[I].Floor.Equals(Floor,.01) &&
                (!Candidate || Pieces[I].FloorId == Candidate->FloorId)) Add(Pieces[I],I);
        if (Candidate) Add(*Candidate, Pieces.Num());
        Nodes.Sort([](const FNode& A, const FNode& B) { return A.Part->Id < B.Part->Id; });

        FCuts Cuts;
        TArray<int32> Failed;
        while (ApplyLoads(Nodes, Cuts, Rules, &Failed)) {}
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

    static TArray<TArray<int32>> SolveGroups(FNodes& Nodes, TConstArrayView<uint64> Broken, bool bDirected,
        FLoadRules Rules, bool* Invalid = nullptr)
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
                if (!Upper.bFailed && IsRoot(Part.Kind) && Part.Contacts)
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
            if (Graph.status != D::SupportStatus::Success)
            {
                if (Invalid) *Invalid = true;
                return {};
            }
            bool bChanged = false;
            for (const auto& Group : Graph.detached_groups)
            for (auto Id : Group)
            {
                auto* Node = Nodes.FindByPredicate([Id](const FNode& N) { return uint64(N.Part->Id) == Id; });
                bChanged |= !Node->bFailed;
                Node->bFailed = true;
            }
            // 先排除失去锚点的构件，再对仍连通部分传力。每次重算至少多一个失效构件。
            if (ApplyLoads(Nodes, Cuts, Rules) || bChanged) continue;
            TArray<TArray<int32>> Groups;
            for (const auto& Group : Graph.detached_groups)
            {
                auto& Members = Groups.AddDefaulted_GetRef();
                for (auto Id : Group) Members.Add(int32(Id));
            }
            return Groups;
        }
    }

    static void AddNode(FNodes& Nodes, const FPiece& P)
    {
        const auto Local = P.Floor.InverseTransformPosition(P.Pose().GetLocation());
        Nodes.Add(FNode{&P, INDEX_NONE, FVector2D(Local.X, Local.Y)});
    }

    static TArray<TArray<int32>> EvaluateGroups(FNodes& Nodes, TConstArrayView<uint64> Broken,
        FLoadRules Rules, bool* Invalid = nullptr)
    {
        if (Nodes.IsEmpty()) return {};
        // 按稳定 ID 固定分力求和顺序。数组重排不会改变临界载荷或输出组序。
        Nodes.Sort([](const FNode& A, const FNode& B) { return A.Part->Id < B.Part->Id; });
        // 新结构从首次建造起仅沿有效方向支撑。原单层场景继续做 D1/D3 对照。
        const bool bLayered = Nodes.ContainsByPredicate([](const FNode& Node)
        {
            return Node.Part->Kind >= EPart::Deck || Node.Part->Level;
        });
        const bool bDirected = bLayered || !Broken.IsEmpty() || Nodes.ContainsByPredicate([](const FNode& N)
        {
            return N.Part->JointDamageA || N.Part->JointDamageB;
        });
#if WITH_DEV_AUTOMATION_TESTS
        if (!bLayered && Nodes.ContainsByPredicate([](const FNode& N) { return N.Part->Kind == EPart::Post; }))
        {
            auto Shadow = Nodes;
            const auto Legacy = SolveGroups(Shadow, Broken, false, Rules, Invalid);
            const auto Directed = SolveGroups(Nodes, Broken, true, Rules, Invalid);
            if (Legacy != Directed)
                UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven support mismatch floor=%d D1=%d D3=%d"),
                    Nodes[0].Part->FloorId, Legacy.Num(), Directed.Num());
            return bDirected ? Directed : Legacy;
        }
#endif
        return SolveGroups(Nodes, Broken, bDirected, Rules, Invalid);
    }

    TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId, TConstArrayView<uint64> Broken,
        FLoadRules Rules, int32 RemoveId)
    {
        if (FloorId <= 0) return {};
        FNodes Nodes;
        for (const auto& P : Pieces)
        {
            if (!P.Fixed() || P.FloorId != FloorId) continue;
            if (P.Id <= 0) return {};
            if (P.Id != RemoveId) AddNode(Nodes, P);
        }
        return EvaluateGroups(Nodes, Broken, Rules);
    }
}

FString AGHGalaxyGameState::CheckBuildRules(TOptional<GH::Building::FLoadRules> NewRules, bool bChangeWood, bool bChangeStone) const
{
    using namespace GH::Building;
    // 只试算。已脱落构件、库存、受损格、建筑版本和物理场景均不参与写入。
    TMap<int32, FNodes> Floors;
    int32 Unmatched = 0;
    if (bChangeWood || bChangeStone)
        for (const auto& Floor : BlockDamage) Unmatched += Floor.Value.Num();
    for (const auto& Part : HomePieces)
    {
        if (!Part.Fixed()) continue;
        if (NewRules.IsSet())
        {
            if (Part.Id <= 0 || Part.FloorId <= 0) return TEXT("构件编号无效，无法复核承载");
            AddNode(Floors.FindOrAdd(Part.FloorId), Part);
        }
        if (!Unmatched || Part.Kind != EPart::Block) continue;
        const auto* Damaged = BlockDamage.Find(Part.FloorId);
        if (!Damaged) continue;
        for (int32 I = 0; I < Part.Cells.Num(); I += 2)
        {
            if (!Damaged->Contains(Block::KeyAt(Part.Cells, I))) continue;
            if (Block::MatAt(Part.Cells, I) == Block::Wood ? bChangeWood : bChangeStone)
                return FString::Printf(TEXT("地基 %d 存在该材质的受损格，修复后才能调整耐久"), Part.FloorId);
            --Unmatched;
        }
    }
    if (Unmatched) return TEXT("受损记录与静态积木不一致，无法调整耐久");
    for (auto& Floor : Floors)
    {
        bool bInvalid = false;
        const auto Failed = EvaluateGroups(Floor.Value, {}, NewRules.GetValue(), &bInvalid);
        if (bInvalid) return TEXT("支撑关系无效，无法复核承载");
        if (!Failed.IsEmpty())
            return FString::Printf(TEXT("地基 %d 将有 %d 组构件失稳，已拒绝此次调整"), Floor.Key, Failed.Num());
    }
    return {};
}
