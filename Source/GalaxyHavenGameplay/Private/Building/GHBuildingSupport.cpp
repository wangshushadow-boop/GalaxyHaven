#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBuildingState.h"
#include "Building/GHJointCache.h"
#include "HAL/PlatformMisc.h"

namespace GH::Building
{
    const FBuildingGrid* Load::GridFor(const TArray<FPiece>& Parts, FLoadRules Rules)
    {
        const auto* State = IsInGameThread() ? Rules.State.Get() : nullptr;
        return State && &State->Pieces() == &Parts ? State->Grid() : nullptr;
    }

    void Load::Include(TSet<int32>& Roots, const FPiece& Changed, const TArray<FPiece>& Parts, const FBuildingGrid* Grid)
    {
        Roots.Add(Changed.FloorId);
        // 新接头尚未进入现场索引。改动件都已入选，补上它引用的现场支点即可。
        for (int32 I = 0; I < Changed.SupportCount(); ++I)
        {
            const int32 Id = Changed.SupportAt(I);
            const int32 J = Grid ? Grid->FindSlot(Id) : Algo::BinarySearchBy(Parts,Id,&FPiece::Id);
            if (J != INDEX_NONE) Roots.Add(Parts[J].FloorId);
        }
    }

    TArray<int32> Load::Members(TSet<int32>& Roots, const TArray<FPiece>& Parts, const FBuildingGrid* Grid,
        const FPendingParts* Accepted)
    {
        TArray<int32> Result;
        if (Grid && Grid->Num() == Parts.Num()) Grid->ExpandFloors(Parts,Roots,Result,Accepted);
        else if (Accepted)
        {
            FBuildingGrid Local;
            Local.Reset(Parts);
            Local.ExpandFloors(Parts,Roots,Result,Accepted);
        }
        else
        {
            // 临时模型可能已移动、追加或移除零件，不能借用现场索引。
            ExpandFloors(Roots,Parts);
            for (int32 I = 0; I < Parts.Num(); ++I)
                if (Parts[I].Fixed() && Roots.Contains(Parts[I].FloorId)) Result.Add(I);
        }
        return Result;
    }

    void Load::ExpandFloors(TSet<int32>& Roots, TConstArrayView<FPiece> Pieces)
    {
        TMap<int32,int32> Owners;
        Owners.Reserve(Pieces.Num());
        for (const auto& P : Pieces) Owners.Add(P.Id,P.FloorId);
        TMultiMap<int32,int32> Edges;
        for (const auto& P : Pieces)
        {
            if (!P.Fixed()) continue;
            for (int32 I = 0; I < P.SupportCount(); ++I)
            {
                // 断边也纳入影响域，确保断开的两侧都重算，传力时另查完好接面。
                const auto* Floor = Owners.Find(P.SupportAt(I));
                if (!Floor || *Floor == P.FloorId) continue;
                Edges.Add(P.FloorId,*Floor);
                Edges.Add(*Floor,P.FloorId);
            }
        }
        auto Pending = Roots.Array();
        for (int32 I = 0; I < Pending.Num(); ++I)
        for (auto It = Edges.CreateConstKeyIterator(Pending[I]); It; ++It)
        {
            bool bSeen;
            Roots.Add(It.Value(),&bSeen);
            if (!bSeen) Pending.Add(It.Value());
        }
    }

    bool FPiece::Supports(const FPiece& Upper) const
    {
        return Id != Upper.Id && Fixed() && Upper.Fixed() && Module::Supports(*this,Upper);
    }

    namespace StockLoad
    {
        namespace D = gametools::destruction;
#if WITH_DEV_AUTOMATION_TESTS
        static bool CompareSupport()
        {
            static const bool bCompare = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_SUPPORT_COMPARE")) == TEXT("1");
            return bCompare;
        }
#endif
        struct FMember
        {
            double Capacity;
            uint64 Stamp;
            int32 Index;
            TOptional<bool> bConnected{};
            bool bHasCenter = false;
            FVector Center = FVector::ZeroVector;

            Module::FContactEnd Contact(const FPiece& P) { return {P,bConnected}; }

            const FVector& WorldCenter(const FPiece& P)
            {
                if (!bHasCenter)
                {
                    Center = P.Pose().TransformPosition(P.LocalCentroid());
                    bHasCenter = true;
                }
                return Center;
            }
        };

        static double JointLimit(const FPiece& P, FMember& Upper, const FPiece& Q, FMember& Lower)
        {
            FVector Contact;
            const double Area = Module::ContactArea(Lower.Contact(Q),Upper.Contact(P),Contact);
            if (Area <= 0.) return -1.;
            const auto Arm = [&](const FVector& Center)
            {
                return (P.Floor.InverseTransformPosition(Center)-Contact).Size2D()*.01;
            };
            const double Lever = FMath::Max(Arm(Upper.WorldCenter(P)),Arm(Lower.WorldCenter(Q)));
            const double StrengthKN = FMath::Min(Upper.Capacity,Lower.Capacity);
            return FMath::Min(StrengthKN,Load::MomentKNm/FMath::Max(Lever,.01))*
                FMath::Min(1.,Area/(Module::PitchCm*Module::PitchCm));
        }

        static double ResolveJoint(FJointCache* Cache, uint64 Key,
            const FPiece& P, FMember& Upper, const FPiece& Q, FMember& Lower)
        {
            // 整对断开时保留历史引用和影响域，但不再生成接面或传力边。
            const bool bBroken = JointBroken(P,Q);
            auto* Joint = Cache && !bBroken ? &Cache->Joints.AddUninitialized_GetRef(Key) : nullptr;
            const bool bSame = Joint && Joint->Upper == Upper.Stamp && Joint->Lower == Lower.Stamp;
            const bool bHit = bSame && !Joint->bCutChanged;
#if WITH_DEV_AUTOMATION_TESTS
            auto* Sample = Baseline::FSample::Current;
            if (Sample)
            {
                if (bBroken) ++Sample->JointBroken;
                else if (!Joint) ++Sample->JointDirect;
                else if (bHit) ++Sample->JointHits;
                else if (!Joint->Upper) ++Sample->JointCold;
                else if (!bSame) ++Sample->JointGeometry;
                else ++Sample->JointCuts;
            }
            if (bHit && CompareSupport())
            {
                // 分支折叠共用输入图。这里先独立重算命中的边，含没有有效接面的负结果。
                if (Sample) ++Sample->JointChecks;
                if (Joint->Limit != JointLimit(P,Upper,Q,Lower))
                {
                    if (Sample) ++Sample->JointDifferences;
                    UE_LOG(LogTemp,Warning,TEXT("StockPerf joint upper=%d lower=%d mismatch"),P.Id,Q.Id);
                }
            }
#endif
            if (bBroken) return -1.;
            if (bHit) return Joint->Limit;
            const double Limit = JointLimit(P,Upper,Q,Lower);
            if (Joint) *Joint = {Upper.Stamp,Lower.Stamp,Limit};
            return Limit;
        }

        struct FGraph
        {
            TMap<int32,FMember> Indices;
            std::vector<D::StabilityNode> Nodes;
            std::vector<D::Anchor> Anchors;
            std::vector<D::StabilityEdge> Links;
            std::vector<D::EdgeCapacity> Strength;
            std::vector<D::NodeLoad> Weights;
            std::optional<D::StructureSolver> Local;
            D::StructureSolver* Solver = nullptr;

            bool Build(const auto& Parts, int32 Count, const int32* Members, FLoadRules Rules, FJointCache* Cache = nullptr)
            {
#if WITH_DEV_AUTOMATION_TESTS
                Baseline::FStage GraphTime(&Baseline::FSample::Graph);
#endif
                if (!FMath::IsFinite(Rules.Scale) || Rules.Scale <= 0.) return false;
                const auto Newton = [](double KN) { return uint64(FMath::RoundToInt64(KN*1000.)); };
                const auto* State = IsInGameThread() ? Rules.State.Get() : nullptr;
                if (State) Cache = &State->Joints();
                if (Cache) Solver = &Cache->Solver;
#if WITH_DEV_AUTOMATION_TESTS
                static const bool bNoJoints = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_NO_JOINT_CACHE")) == TEXT("1");
                if (bNoJoints) Cache = nullptr;
#endif
                Indices.Reserve(Count);
                Nodes.reserve(Count);
                Weights.reserve(Count);
                size_t References = 0;
                for (int32 N = 0; N < Count; ++N)
                {
                    const int32 I = Members ? Members[N] : N;
                    const auto& P = Parts[I];
                    if (!P.Fixed()) continue;
                    if (P.Id <= 0 || P.FloorId <= 0 || Indices.Contains(P.Id) ||
                        P.Kind != EPart::Module || !Module::ValidSpec(P.Spec)) return false;
                    const double Weight = P.MassKg()*Load::WeightKN;
                    const double Capacity = Module::CapacityKN(P);
                    const double Limit = Capacity*Rules.Scale;
                    if (!FMath::IsFinite(Weight) || Weight <= 0. || Weight >= 1.e12 ||
                        !FMath::IsFinite(Limit) || Limit < 0. || Limit >= 1.e12) return false;
                    auto& Member = Indices.Add(P.Id,FMember{Capacity,Cache ? Cache->Observe(P) : 0,I});
                    Nodes.push_back({uint64(P.Id)});
                    References += P.SupportCount();
                    // 有地形接触时 Anchored 已检查余料连通性。其余构件等首个有效接面再查。
                    const bool bAnchored = P.Anchored();
                    if (P.Contacts) Member.bConnected = bAnchored;
                    if (bAnchored) Anchors.push_back({uint64(P.Id),0});
                    Weights.push_back({uint64(P.Id),FMath::Max(uint64(1),Newton(Weight)),Newton(Limit)});
                }
#if WITH_DEV_AUTOMATION_TESTS
                Baseline::FStage JointTime(&Baseline::FSample::Joints);
#endif
                Links.reserve(References);
                Strength.reserve(References);
                for (const auto& Node : Nodes)
                {
                    auto& Upper = Indices.FindChecked(int32(Node.id));
                    const auto& P = Parts[Upper.Index];
                    for (int32 J = 0; J < P.SupportCount(); ++J)
                    {
                        auto* Lower = Indices.Find(P.SupportAt(J));
                        if (!Lower) continue;
                        const auto& Q = Parts[Lower->Index];
                        const uint64 Key = JointId(P,Q);
                        const double Limit = ResolveJoint(Cache,Key,P,Upper,Q,*Lower);
                        if (Limit < 0.) continue;
                        Links.push_back({Key,uint64(P.Id),uint64(Q.Id),0,0});
                        Strength.push_back({Key,Newton(Limit*Rules.Scale)});
                    }
                }
                // 现场槽位只在本次试算有效。求解器仅按编号、端点及方向复用索引。
#if WITH_DEV_AUTOMATION_TESTS
                JointTime.Stop();
                static const bool bCold = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_NO_SUPPORT_CACHE")) == TEXT("1");
                if (auto* Sample = Baseline::FSample::Current)
                {
                    Sample->Nodes += int64(Nodes.size());
                    Sample->Edges += int64(Links.size());
                }
                if (bCold) Solver = nullptr;
#endif
                if (!Solver) Solver = &Local.emplace();
                return Solver->prepare(Nodes,Links) == D::StabilityStatus::Success;
            }

            auto Run(auto Calculate)
            {
#if WITH_DEV_AUTOMATION_TESTS
                Baseline::FStage SolveTime(&Baseline::FSample::Solve);
#endif
                auto Result = Calculate(*Solver);
#if WITH_DEV_AUTOMATION_TESTS
                SolveTime.Stop();
                auto* Sample = Baseline::FSample::Current;
                const auto Stats = Solver->stats();
                if (Sample)
                {
                    Sample->GraphBuilds += !Stats.reused;
                    Sample->GraphHits += Stats.reused;
                    Sample->GraphBytes = FMath::Max(Sample->GraphBytes,int64(Solver->reserved_bytes()));
                    Sample->Passes += int64(Stats.passes);
                }
                if (CompareSupport())
                {
                    // 独立冷建图，逐轮对照分支折叠，再与正式首轮结果或完整连锁计划逐项比较。
                    Baseline::FStage CompareTime(&Baseline::FSample::Compare);
                    D::StructureSolver Trial(true);
                    const bool bSame = Trial.prepare(Nodes,Links) == D::StabilityStatus::Success &&
                        Calculate(Trial) == Result && Trial.stats().passes == Stats.passes;
                    const auto Detail = Trial.stats();
                    const int64 Differences = int64(Detail.differences) + int64(!bSame);
                    if (Sample)
                    {
                        Sample->Folded += int64(Detail.folded);
                        Sample->Differences += Differences;
                    }
                    if (Differences)
                        UE_LOG(LogTemp,Warning,TEXT("StockPerf support nodes=%d edges=%d differences=%lld"),
                            int32(Nodes.size()),int32(Links.size()),Differences);
                }
#endif
                return Result;
            }

            D::CollapsePlan Solve(const auto& Parts, const TArray<int32>& Members, FLoadRules Rules, FJointCache* Cache = nullptr)
            {
                if (!Build(Parts,Members.Num(),Members.GetData(),Rules,Cache)) return {D::CollapseStatus::InvalidInput};
                // 每一轮至少撤锚、断边或让一个节点失去输入支撑，另留一轮确认收敛。
                return Run([&](D::StructureSolver& Graph)
                {
                    return Graph.collapse(Anchors,Weights,Strength,{},{},Nodes.size()+Anchors.size()+Links.size()+1);
                });
            }
        };
    }

    static EPlacement InspectLoad(const auto& Parts, int32 Count, const int32* Members,
        FLoadRules Rules, int32& Problem, TSet<int32>* Unsupported)
    {
        namespace D = gametools::destruction;
        StockLoad::FGraph Graph;
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage StructureTime(&Baseline::FSample::Structure);
#endif
        if (!Graph.Build(Parts,Count,Members,Rules)) return EPlacement::Invalid;
        const auto Result = Graph.Run([&](D::StructureSolver& Solver)
        {
            return Solver.inspect(Graph.Anchors,Graph.Weights,Graph.Strength);
        });
        const auto& Support = Result.support;
        if (Support.status != D::StabilityStatus::Success) return EPlacement::Invalid;
        if (!Support.detached_groups.empty())
        {
            if (Unsupported)
            {
                for (const auto& Group : Support.detached_groups)
                    for (const auto Id : Group) Unsupported->Add(int32(Id));
            }
            Problem = int32(Support.detached_groups.front().front());
            return EPlacement::NeedSupport;
        }
        // 放置遇到首轮过载即拒绝，复用刚算出的支撑路径，无须推演拒绝之后的连锁坍塌。
        const auto& LoadResult = Result.load;
        if (LoadResult.status != D::LoadStatus::Success) return EPlacement::Invalid;
        Problem = !LoadResult.overloaded_nodes.empty() ? int32(LoadResult.overloaded_nodes.front()) :
            !LoadResult.overloaded_edges.empty() ? JointUpperId(LoadResult.overloaded_edges.front()) : 0;
        return EPlacement::Ready;
    }

    EPlacement Validation::CheckLoad(TConstArrayView<FPiece> Parts, FLoadRules Rules, int32& Problem,
        TSet<int32>* Unsupported)
    {
        return InspectLoad(Parts,Parts.Num(),nullptr,Rules,Problem,Unsupported);
    }

    EPlacement FStockModel::Inspect(TConstArrayView<int32> Members, FLoadRules Rules, int32& Problem,
        TSet<int32>* Unsupported) const
    {
        return InspectLoad(*this,Members.Num(),Members.GetData(),Rules,Problem,Unsupported);
    }

    static bool Evaluate(StockLoad::FGraph& Graph, const auto& Pending, const TArray<int32>& Members, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, auto Write, FStockAnalysis Analysis = {})
    {
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage StructureTime(&Baseline::FSample::Structure);
#endif
        auto Plan = Graph.Solve(Pending,Members,Rules,Analysis.Cache);
        if (Plan.status != gametools::destruction::CollapseStatus::Success) return false;
#if WITH_DEV_AUTOMATION_TESTS
        StructureTime.Stop();
        if (auto* Sample = Baseline::FSample::Current) Sample->RecordCollapse(Plan);
#endif
        const auto Disconnect = [&](uint64 Link)
        {
            const int32 Index = Graph.Indices.FindChecked(JointUpperId(Link)).Index;
            Write(Index).BrokenSupports.AddUnique(JointLowerId(Link));
        };
        for (const auto& Round : Plan.rounds)
        {
            for (const auto& Group : Round.detached_groups)
            {
                auto& Ids = OutGroups.AddDefaulted_GetRef();
                for (auto Id : Group) Ids.Add(int32(Id));
            }
            for (const auto Id : Round.revoked_anchors)
            {
                const int32 Index = Graph.Indices.FindChecked(int32(Id)).Index;
                Write(Index).Contacts = 0;
            }
            for (const auto Edge : Round.overloaded_edges) Disconnect(Edge);
            for (const auto Edge : Round.separated) Disconnect(Edge);
        }
        if (Analysis.Plan) *Analysis.Plan = MoveTemp(Plan);
        return true;
    }

    bool EvaluateStock(TArray<FPiece>& Pending, const TArray<int32>& Members, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed)
    {
        StockLoad::FGraph Graph;
        return Evaluate(Graph,Pending,Members,Rules,OutGroups,[&](int32 I) -> FPiece&
        {
            Changed.Add(I);
            return Pending[I];
        });
    }

    bool PrepareStock(const TArray<FPiece>& Scene, const FBuildingGrid* Grid, FStructureEdit& Edit,
        FLoadRules Rules, TArray<TArray<int32>>& Groups, FStockAnalysis Analysis)
    {
        Groups.Reset();
        FBuildingGrid Initial;
        if (!Grid || Grid->Num() != Scene.Num())
        {
            Initial.Reset(Scene);
            Grid = &Initial;
        }
        FStockModel Model{Scene,Edit,{}};
        if (!Model.Prepare(*Grid)) return false;
        const auto& Slots = Edit.Changed;

        // 只让真正变更的接头扩大承载范围。旧、新基准和断开的两侧都必须参与。
        TSet<int32> Roots;
        for (int32 I : Slots)
        {
            Load::Include(Roots,Model[I],Scene,Grid);
            if (Scene.IsValidIndex(I)) Roots.Add(Scene[I].FloorId);
        }
        auto Members = Load::Members(Roots,Scene,Grid);
        Members.Append(Slots);
        Members.Sort();
        Members.SetNum(Algo::Unique(Members),EAllowShrinking::No);
        StockLoad::FGraph Graph;
        if (!Evaluate(Graph,Model,Members,Rules,Groups,[&](int32 I) -> FPiece& { return Model.Write(I); },Analysis))
            return false;

        // 复用求解图的编号索引。保留组根编号，组员先映射为现场槽位。
        for (auto& Group : Groups)
        {
            const int32 Root = Group[0];
            for (int32& Id : Group)
            {
                const auto* Member = Graph.Indices.Find(Id);
                if (!Member || !Model[Member->Index].Fixed()) return false;
                Id = Member->Index;
                Model.Write(Id).GroupId = Root;
            }
        }
        Model.Order(Members,Groups);
        return true;
    }

    bool CanRemoveWithoutCollapse(const TArray<FPiece>& Pieces, int32 Index, FLoadRules Rules)
    {
        if (!Pieces.IsValidIndex(Index) || !Pieces[Index].Fixed()) return false;
        // 被拆件可能持有唯一的跨基准接头。先找齐两侧，再从求解范围中排除它。
        TSet<int32> Roots{Pieces[Index].FloorId};
        auto Members = Load::Members(Roots,Pieces,Load::GridFor(Pieces,Rules));
        if (!Members.RemoveSingle(Index)) return false;
        StockLoad::FGraph Graph;
        const auto Plan = Graph.Solve(Pieces,Members,Rules);
        return Plan.status == gametools::destruction::CollapseStatus::Success &&
            Plan.remaining.size() == Graph.Nodes.size();
    }
}

GH::Building::FJointCache& UGHBuildingState::Joints() const
{
    if (!JointCache) JointCache = MakeShared<GH::Building::FJointCache>();
    return *JointCache;
}

FString UGHBuildingState::CheckRules(TOptional<GH::Building::FLoadRules> NewRules, bool bChangeWood, bool bChangeStone) const
{
    using namespace GH::Building;
    for (const auto& Part : HomePieces)
    {
        if (!Part.Fixed() || !Part.ModuleDamage) continue;
        const bool bWood = Block::DamageReduction(Part.Spec.Material) == Block::DamageReduction(Block::Wood);
        if (bWood ? bChangeWood : bChangeStone)
            return FString::Printf(TEXT("方材 %d 存在材料损伤，修复后才能调整耐久"),Part.Id);
    }
    if (NewRules.IsSet())
    {
        int32 Problem = 0;
        const auto Status = Validation::CheckLoad(HomePieces,NewRules.GetValue(),Problem);
        if (Status != EPlacement::Ready || Problem)
            return FString::Printf(TEXT("调整将导致结构失稳，已拒绝。首个受影响零件 %d"),Problem);
    }
    return {};
}
