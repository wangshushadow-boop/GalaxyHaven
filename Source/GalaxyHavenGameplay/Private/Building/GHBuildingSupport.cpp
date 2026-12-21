#include "Building/GHBuildingLoad.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHPartShape.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBlockGeometry.h"
#include "Galaxy/GHGalaxyGameState.h"
#include <gametools/destruction/stability.hpp>
#include <gametools/destruction/footprint.hpp>

namespace GH::Building
{
    // 先按稳定编号收集引用端，再以无向邻接求影响域。真正的传力方向、接触与损伤稍后逐边复核。
    // 将已断的端点也纳入影响域，拆除或切断时才不会漏掉另一侧。
    void Load::ExpandFloors(TSet<int32>& Roots, TConstArrayView<FPiece> Pieces, TConstArrayView<FPiece> Added)
    {
        TMultiMap<int32, int32> Endpoints;
        const auto Collect = [&](TConstArrayView<FPiece> Parts)
        {
            for (const auto& P : Parts)
            {
                if (!P.Fixed()) continue;
                if (P.LinkId > 0) Endpoints.Add(P.LinkId, P.FloorId);
                if (P.Kind == EPart::Module && P.HostId > 0) Endpoints.Add(P.HostId, P.FloorId);
            }
        };
        Collect(Pieces);
        Collect(Added);
        if (Endpoints.IsEmpty()) return;

        TMultiMap<int32, int32> Edges;
        const auto Resolve = [&](TConstArrayView<FPiece> Parts)
        {
            for (const auto& P : Parts)
            for (auto It = Endpoints.CreateConstKeyIterator(P.Id); It; ++It)
            {
                if (P.FloorId == It.Value()) continue;
                Edges.Add(It.Value(), P.FloorId);
                Edges.Add(P.FloorId, It.Value());
            }
        };
        Resolve(Pieces);
        Resolve(Added);
        auto Queue = Roots.Array();
        for (int32 I = 0; I < Queue.Num(); ++I)
        {
            const int32 Floor = Queue[I];
            for (auto It = Edges.CreateConstKeyIterator(Floor); It; ++It)
            {
                bool bSeen;
                Roots.Add(It.Value(), &bSeen);
                if (!bSeen) Queue.Add(It.Value());
            }
        }
    }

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
            for (int32 I = 0; I < Cells.Num(); I += Block::Stride) Total += Block::MassKg(Block::MatAt(Cells,I));
            return Total;
        }
        case EPart::Module: return Module::Mass(*this);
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
        if (Upper.Kind == EPart::Post)
            return Geometry::FootIntact(Upper,*this,0) || Geometry::FootIntact(Upper,*this,1);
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
        if (Id == Upper.Id || Upper.BrokenSupports.Contains(Id)) return false;
        if (Kind == EPart::Module && IsDeck(Upper.Kind)) return Sockets::RodSeat(*this, Upper);
        if (Kind == EPart::Module || Upper.Kind == EPart::Module)
            return Module::Supports(*this, Upper);
        if (Upper.LinkId > 0) return Sockets::BridgeSeat(*this, Upper);
        if (FloorId != Upper.FloorId) return false;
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
            if ((Kind != EPart::Foundation && !IsDeck(Kind)) || Upper.Level) return false;
            for (int32 I = 0; I < Upper.Cells.Num(); I += Block::Stride)
                if (Block::TouchBase(*this,Block::Coord(Block::KeyAt(Upper.Cells,I)))) return true;
            return false;
        case EPart::Post:
            return Geometry::OnSurface(Upper, *this) &&
                (Upper.JointDamageA < JointHealth || Upper.JointDamageB < JointHealth);
        case EPart::Wall:
            return Geometry::OnSurface(Upper, *this) && Wall::Base(Upper.Cells);
        case EPart::Decor:
            return Geometry::OnSurface(Upper, *this);
        case EPart::Stairs:
            return ValidLevel(Upper.Kind,Upper.Level) && ValidHost(Upper.Kind,Upper.Level,Kind,Level) && Upper.HostId == Id &&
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
            return Geometry::FootIntact(Post,Base,Index) && !Cuts.Contains(PostJointId(Post, Base, Index));
        }

        // 静载仍按支点而非端点数量分力。旧的整对断边优先于两个柱脚的局部耐久。
        bool Connected(const FNode& Upper, const FNode& Lower, const FCuts& Cuts)
        {
            if (!Lower.Part->Supports(*Upper.Part) || Cuts.Contains(JointId(*Upper.Part, *Lower.Part))) return false;
            return Upper.Part->Kind != EPart::Post || Intact(*Upper.Part, *Lower.Part, 0, Cuts) ||
                Intact(*Upper.Part, *Lower.Part, 1, Cuts);
        }

        // 接触点围成的区域必须覆盖合力作用点。保留 10 cm 误差，避免边界浮点抖动。
        bool BearsLoad(FNode& Base, double Scale, const FTransform& Frame)
        {
            TArray<FVector2D,TInlineAllocator<9>> Points;
            for (int32 I = 0; I < 9; ++I)
                if (Base.Part->Contacts & (1 << I))
                {
                    const auto Point = Frame.InverseTransformPosition(
                        Base.Part->Floor.TransformPosition(Base.Part->Footing(I)));
                    Points.Add(FVector2D(Point.X,Point.Y));
                }
            Base.Capacity = Load::BearingKN * Points.Num();
            if (Points.Num() < 3 || Base.Weight > Base.Capacity * Scale) return false;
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

        // 只在支撑域外求最短偏距。到凸包边界的最近点必在一对支点的线段上。
        template<typename TSupports>
        double OffsetCm(const FVector2D& LoadPoint, const TSupports& Below)
        {
            double Best = DBL_MAX;
            for (const auto* A : Below)
            for (const auto* B : Below)
            {
                const FVector2D Axis = B->Center - A->Center;
                const double Alpha = Axis.IsNearlyZero() ? 0. :
                    FMath::Clamp(((LoadPoint - A->Center) | Axis) / Axis.SizeSquared(), 0., 1.);
                Best = FMath::Min(Best,(LoadPoint - A->Center - Axis * Alpha).Size());
            }
            return Best;
        }

        // 试放与拆件共用单轮静载计算。下层失效后，上层在下一轮重新分配载荷。
        bool ApplyLoads(FNodes& Nodes, FCuts& Cuts, FLoadRules Rules, TArray<int32>* Failed = nullptr,
            Load::FReport* Report = nullptr)
        {
            if (Nodes.IsEmpty()) return false;
            // 整个影响域共用同一坐标基准，避免跨根叠加局部力矩。基准按成员 ID 固定。
            const auto& Frame = Nodes[0].Part->Floor;
            const double Scale = Rules.Scale;
            bool bChanged = false;
            for (auto& Node : Nodes)
            {
                Node.Above = 0;
                Node.Supports.Reset();
                Node.Weight = Node.Part->MassKg() * Load::WeightKN;
                const FVector Local = Frame.InverseTransformPosition(Node.Part->Pose().GetLocation());
                Node.Center = FVector2D(Local.X, Local.Y);
                // 梁的接头在墙顶中心，墙片自重作用在实际格心的平均位置。
                FVector2D Center = Node.Center;
                if (Node.Part->Kind == EPart::Block)
                {
                    const auto& Cells = Node.Part->Cells;
                    Node.Capacity = 0;
                    Node.FirstMoment = FVector2D::ZeroVector;
                    const auto Relative = Node.Part->Floor.GetRelativeTransform(Frame);
                    for (int32 I = 0; I < Cells.Num(); I += Block::Stride)
                    {
                        const auto Cell = Block::Coord(Block::KeyAt(Cells,I));
                        const auto Mat = Block::MatAt(Cells,I);
                        const auto Point = Relative.TransformPosition(Block::Center(Cell));
                        Node.FirstMoment += FVector2D(Point.X,Point.Y) * (Block::MassKg(Mat) * Load::WeightKN);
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
                        const FVector Offset = Frame.InverseTransformVector(
                            Node.Part->Pose().TransformVector(Moment / Volume));
                        Center += FVector2D(Offset.X,Offset.Y);
                    }
                }
                else if (!Node.Part->Cells.IsEmpty())
                {
                    const FVector Offset = Frame.InverseTransformVector(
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

                bool bStable = IsRoot(Kind) ? BearsLoad(Node, Scale, Frame) : !Below.IsEmpty();
                const bool bExplain = Report && !Report->PartId;
                double Torque = 0.;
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
                if (Kind == EPart::Block)
                {
                    // 分段边界不是锚。只计入实际接触仍连接的地基或承载板的底格。
                    const auto& Cells = Node.Part->Cells;
                    for (int32 I = 0; I < Cells.Num(); I += Block::Stride)
                    {
                        const auto Cell = Block::Coord(Block::KeyAt(Cells,I));
                        if (Cell.Y % Block::Side == 0 && Below.ContainsByPredicate([&](const FNode* Base) {
                            return Block::TouchBase(*Base->Part, Cell);
                        })) Node.Capacity += Block::CapacityKN(Block::MatAt(Cells,I));
                    }
                }
                if (Kind == EPart::Module)
                {
                    Node.Capacity = Module::CapacityKN(*Node.Part);
                    if (Node.Capacity > 0.) bStable &= Node.Weight <= Node.Capacity * Scale;
                }
                if (Kind == EPart::Post) Node.Capacity = Load::PostKN * Node.Part->Drill.Remaining;
                if (Kind == EPart::Wall) Node.Capacity = Node.Part->WallProfile().CapacityKN;
                if (Kind == EPart::Beam) Node.Capacity = Load::BeamKN * Node.Part->Drill.Remaining;
                const double Limit = Node.Capacity * Scale;
                if (Kind == EPart::Post || Kind == EPart::Beam || Kind == EPart::Wall || Kind == EPart::Block)
                    bStable &= Node.Weight <= Limit;
                if (Report && Limit > 0.) Report->Ratio = FMath::Max(Report->Ratio, Node.Weight / Limit);
                if (Below.Num() == 1 && (Kind == EPart::Roof || Kind == EPart::Beam))
                {
                    Torque = (Node.FirstMoment - Below[0]->Center * Node.Weight).Size() / 100;
                    bStable &= Torque <= Load::MomentKNm * Scale;
                }
                if (!bStable)
                {
                    if (bExplain)
                    {
                        Report->PartId = Node.Part->Id;
                        Report->Level = Node.Part->Level;
                        const auto Message = [&]() -> FString
                        {
                            if (!IsRoot(Kind) && Below.IsEmpty()) return TEXT("没有完好的支撑接头");
                            if (IsDeck(Kind) && Below.Num() < 2) return TEXT("楼板需要至少两个不同支点");
                            if (IsDeck(Kind))
                                return FString::Printf(TEXT("楼板偏载 %.2f cm，允许 %.2f cm，支点 %d 个"),
                                    OffsetCm(Node.FirstMoment / Node.Weight, Below),Rules.DeckMarginCm,Below.Num());
                            if (Torque > Load::MomentKNm * Scale)
                                return FString::Printf(TEXT("悬挑弯矩 %.2f / %.2f kN·m"), Torque,Load::MomentKNm * Scale);
                            if (IsRoot(Kind) && Node.Weight <= Limit) return TEXT("地基支点不足或重心越界，请回填地面");
                            const TCHAR* Name = IsRoot(Kind) ? TEXT("地基") : Kind == EPart::Post ? TEXT("立柱") :
                                Kind == EPart::Beam ? TEXT("横梁") : Kind == EPart::Wall ? TEXT("墙体") :
                                Kind == EPart::Module ? TEXT("拼装件") : TEXT("积木");
                            return FString::Printf(TEXT("%s超载 %.2f / %.2f kN"),Name,Node.Weight,Limit);
                        };
                        Report->Detail = FText::FromString(FString::Printf(TEXT("%d 层 #%d · %s"),
                            Report->Level+1,Report->PartId,*Message()));
                    }
                    // 只切断本轮承受了过载的下接头。地基失稳只撤锚，不切断上面的柱墙。
                    for (const FNode* Support : Below) Cuts.Add(JointId(*Node.Part, *Support->Part));
                    Node.bFailed = true;
                    if (Failed) Failed->Add(Node.Index);
                    bChanged = true;
                    continue;
                }
                if (Below.IsEmpty()) continue;
                const double Share = Node.Weight / Below.Num();
                FVector2D Moment = Node.FirstMoment / Below.Num();
                // 跨根分力作用在各自的接点，偏载余矩均摊，保证总力和总力矩都不变。
                const bool bLinked = Node.Part->LinkId > 0;
                if (bLinked)
                {
                    FVector2D Mean = FVector2D::ZeroVector;
                    for (const auto* Support : Below) Mean += Support->Center;
                    Moment -= (Mean / Below.Num()) * Share;
                }
                for (FNode* Support : Below)
                {
                    Support->Weight += Share;
                    Support->FirstMoment += bLinked ? Moment + Support->Center * Share : Moment;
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

    TArray<int32> Load::Check(const TArray<FPiece>& Pieces, const FTransform& Floor, const FPiece* Candidate,
        FLoadRules Rules, FReport* Report)
    {
        FNodes Nodes;
        TSet<int32> Roots;
        if (Candidate) Roots.Add(Candidate->FloorId);
        else
            for (const auto& P : Pieces)
                if (P.Fixed() && P.Floor.Equals(Floor, .01)) Roots.Add(P.FloorId);
        const auto Original = Roots;
        ExpandFloors(Roots, Pieces, TConstArrayView<FPiece>(Candidate, Candidate ? 1 : 0));
        for (int32 I = 0; I < Pieces.Num(); ++I)
        {
            const auto& P = Pieces[I];
            if (P.Fixed() && Roots.Contains(P.FloorId) &&
                (!Original.Contains(P.FloorId) || P.Floor.Equals(Floor, .01)))
                Nodes.Add(FNode{&P, I, FVector2D::ZeroVector});
        }
        if (Candidate) Nodes.Add(FNode{Candidate, Pieces.Num(), FVector2D::ZeroVector});
        Nodes.Sort([](const FNode& A, const FNode& B) { return A.Part->Id < B.Part->Id; });

        FCuts Cuts;
        TArray<int32> Failed;
        while (ApplyLoads(Nodes, Cuts, Rules, &Failed, Report)) {}
        return Failed;
    }

    TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor, const FPiece* Candidate, FLoadRules Rules)
    {
        return Load::Check(Pieces, Floor, Candidate, Rules, nullptr);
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
        Nodes.Add(FNode{&P, INDEX_NONE, FVector2D::ZeroVector});
    }

    static TArray<TArray<int32>> EvaluateGroups(FNodes& Nodes, TConstArrayView<uint64> Broken,
        FLoadRules Rules, bool* Invalid = nullptr)
    {
        if (Nodes.IsEmpty()) return {};
        // 按稳定 ID 固定分力求和顺序。数组重排不会改变临界载荷或输出组序。
        Nodes.Sort([](const FNode& A, const FNode& B) { return A.Part->Id < B.Part->Id; });
        // 新结构从首次建造起仅沿有效方向支撑。原单层场景继续做 D1/D3 对照。
#if WITH_DEV_AUTOMATION_TESTS
        const bool bLayered = Nodes.ContainsByPredicate([](const FNode& Node)
        {
            return Node.Part->Kind >= EPart::Deck || Node.Part->Level;
        });
        if (!bLayered && Nodes.ContainsByPredicate([](const FNode& N) { return N.Part->Kind == EPart::Post; }))
        {
            auto Shadow = Nodes;
            const auto Legacy = SolveGroups(Shadow, Broken, false, Rules, Invalid);
            const auto Directed = SolveGroups(Nodes, Broken, true, Rules, Invalid);
            if (Legacy != Directed)
                UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven support mismatch floor=%d D1=%d D3=%d"),
                    Nodes[0].Part->FloorId, Legacy.Num(), Directed.Num());
            return Directed;
        }
#endif
        return SolveGroups(Nodes, Broken, true, Rules, Invalid);
    }

    TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId, TConstArrayView<uint64> Broken,
        FLoadRules Rules, int32 RemoveId)
    {
        if (FloorId <= 0) return {};
        TSet<int32> Roots{FloorId};
        Load::ExpandFloors(Roots, Pieces);
        FNodes Nodes;
        for (const auto& P : Pieces)
        {
            if (!P.Fixed() || !Roots.Contains(P.FloorId)) continue;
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
        for (int32 I = 0; I < Part.Cells.Num(); I += Block::Stride)
        {
            if (!Damaged->Contains(Block::KeyAt(Part.Cells, I))) continue;
            if (Block::MatAt(Part.Cells, I) == Block::Wood ? bChangeWood : bChangeStone)
                return FString::Printf(TEXT("地基 %d 存在该材质的受损格，修复后才能调整耐久"), Part.FloorId);
            --Unmatched;
        }
    }
    if (Unmatched) return TEXT("受损记录与静态积木不一致，无法调整耐久");
    TSet<int32> Visited;
    for (auto& Floor : Floors)
    {
        if (Visited.Contains(Floor.Key)) continue;
        TSet<int32> Roots{Floor.Key};
        Load::ExpandFloors(Roots, HomePieces);
        for (const auto Root : Roots)
        {
            Visited.Add(Root);
            if (Root == Floor.Key) continue;
            if (auto* Related = Floors.Find(Root)) Floor.Value.Append(*Related);
        }
        bool bInvalid = false;
        const auto Failed = EvaluateGroups(Floor.Value, {}, NewRules.GetValue(), &bInvalid);
        if (bInvalid) return TEXT("支撑关系无效，无法复核承载");
        if (!Failed.IsEmpty())
            return FString::Printf(TEXT("地基 %d 将有 %d 组构件失稳，已拒绝此次调整"), Floor.Key, Failed.Num());
    }
    return {};
}
