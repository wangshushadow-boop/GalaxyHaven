#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildingGrid.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHBlockMaterial.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Containers/LruCache.h"
#include <gametools/destruction/collapse.hpp>

namespace GH::Building
{
    const FBuildingGrid* Load::GridFor(const TArray<FPiece>& Parts, FLoadRules Rules)
    {
        const auto* State = IsInGameThread() ? Rules.State.Get() : nullptr;
        return State && &State->GetHomePieces() == &Parts ? State->GetBuildingGrid() : nullptr;
    }

    void Load::Include(TSet<int32>& Roots, const FPiece& Changed, const TArray<FPiece>& Parts)
    {
        Roots.Add(Changed.FloorId);
        // 新接头尚未进入现场索引。改动件都已入选，补上它引用的现场支点即可。
        for (int32 I = 0; I < Changed.SupportCount(); ++I)
        {
            const int32 J = Algo::BinarySearchBy(Parts,Changed.SupportAt(I),&FPiece::Id);
            if (J != INDEX_NONE) Roots.Add(Parts[J].FloorId);
        }
    }

    TArray<int32> Load::Members(TSet<int32>& Roots, const TArray<FPiece>& Parts, const FBuildingGrid* Grid)
    {
        TArray<int32> Result;
        if (Grid && Grid->Num() == Parts.Num()) Grid->ExpandFloors(Parts,Roots,Result);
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

    double FPiece::MassKg() const
    {
        return Module::Mass(*this);
    }

    bool FPiece::Supports(const FPiece& Upper) const
    {
        return Id != Upper.Id && Fixed() && Upper.Fixed() && Module::Supports(*this,Upper);
    }

    // 只缓存完好接头的几何承载上限。地锚、载荷、倍率和连通性每次都按当前模型计算。
    struct FJointCache
    {
        struct FShape
        {
            FTransform Floor, Pose;
            FGHPartSpec Spec;
            uint64 Stamp = 0;
        };
        struct FJoint
        {
            uint64 Upper = 0, Lower = 0;
            double Limit = 0.;
        };
        TLruCache<int32,FShape> Shapes{16384};
        TLruCache<uint64,FJoint> Joints{65536};
        uint64 Serial = 0;

        uint64 Observe(const FPiece& P)
        {
            if (P.Drill.Remaining != 1.f || !P.Drill.Boxes.IsEmpty() || P.ModuleDamage ||
                !P.BrokenSupports.IsEmpty() || !P.BrokenFaces.IsEmpty()) return 0;
            // 预览会反复使用同一编号。姿态、基准或规格变化以及缓存淘汰都分配新标记。
            auto& Shape = Shapes.AddUninitialized_GetRef(P.Id);
            const auto Pose = P.Pose();
            if (!Shape.Stamp || Shape.Spec != P.Spec || !Shape.Floor.Equals(P.Floor,0.) ||
                !Shape.Pose.Equals(Pose,0.))
                Shape = {P.Floor,Pose,P.Spec,++Serial};
            return Shape.Stamp;
        }
    };

    namespace StockLoad
    {
        namespace D = gametools::destruction;
        static double JointLimit(const FPiece& P, const FPiece& Q)
        {
            Module::FContactPatches Faces;
            Module::ContactFaces(Q,P,Faces);
            if (Faces.IsEmpty()) return -1.;
            // 一个连续面上的多个格点只计一次。先按实面分配接头强度，再按水平力臂限弯矩。
            double Area = 0.;
            FVector Contact = FVector::ZeroVector;
            for (const auto& Face : Faces)
            {
                Area += Face.Area;
                Contact += Face.Center*Face.Area;
            }
            Contact /= Area;
            const auto Arm = [&](const FPiece& Member)
            {
                const auto Center = Member.Pose().TransformPosition(Module::Centroid(Member));
                return (P.Floor.InverseTransformPosition(Center)-Contact).Size2D()*.01;
            };
            const double Lever = FMath::Max(Arm(P),Arm(Q));
            const double StrengthKN = FMath::Min(Module::CapacityKN(P),Module::CapacityKN(Q));
            return FMath::Min(StrengthKN,Load::MomentKNm/FMath::Max(Lever,.01))*
                FMath::Min(1.,Area/(Module::PitchCm*Module::PitchCm));
        }

        struct FGraph
        {
            struct FMember { int32 Index; uint64 Stamp; };
            TMap<int32,FMember> Indices;
            std::vector<D::StabilityNode> Nodes;
            std::vector<D::Anchor> Anchors;
            std::vector<D::StabilityEdge> Links;
            std::vector<D::EdgeCapacity> Strength;
            std::vector<D::NodeLoad> Weights;

            bool Build(TConstArrayView<FPiece> Parts, const TArray<int32>* Members, FLoadRules Rules,
                TConstArrayView<uint64> Broken = {}, int32 IgnoreId = 0)
            {
                if (!FMath::IsFinite(Rules.Scale) || Rules.Scale <= 0.) return false;
                const auto Newton = [](double KN) { return uint64(FMath::RoundToInt64(KN*1000.)); };
                const auto* State = IsInGameThread() ? Rules.State.Get() : nullptr;
                auto* Cache = State ? &State->GetJointCache() : nullptr;
                const int32 Count = Members ? Members->Num() : Parts.Num();
                Indices.Reserve(Count);
                Nodes.reserve(Count);
                Weights.reserve(Count);
                for (int32 N = 0; N < Count; ++N)
                {
                    const int32 I = Members ? (*Members)[N] : N;
                    const auto& P = Parts[I];
                    if (!P.Fixed() || P.Id == IgnoreId) continue;
                    if (P.Id <= 0 || P.FloorId <= 0 || Indices.Contains(P.Id) ||
                        P.Kind != EPart::Module || !Module::ValidSpec(P.Spec)) return false;
                    const double Weight = P.MassKg()*Load::WeightKN;
                    const double Limit = Module::CapacityKN(P)*Rules.Scale;
                    if (!FMath::IsFinite(Weight) || Weight <= 0. || Weight >= 1.e12 ||
                        !FMath::IsFinite(Limit) || Limit < 0. || Limit >= 1.e12) return false;
                    Indices.Add(P.Id,FMember{I,Cache ? Cache->Observe(P) : 0});
                    Nodes.push_back({uint64(P.Id)});
                    if (P.Contacts && P.Drill.Connected()) Anchors.push_back({uint64(P.Id),0});
                    Weights.push_back({uint64(P.Id),FMath::Max(uint64(1),Newton(Weight)),Newton(Limit)});
                }
                for (const auto& Node : Nodes)
                {
                    const auto& Upper = Indices.FindChecked(int32(Node.id));
                    const auto& P = Parts[Upper.Index];
                    for (int32 J = 0; J < P.SupportCount(); ++J)
                    {
                        const auto* Lower = Indices.Find(P.SupportAt(J));
                        if (!Lower) continue;
                        const auto& Q = Parts[Lower->Index];
                        const uint64 Key = JointId(P,Q);
                        if (Broken.Contains(Key) || Broken.Contains(JointId(Q,P))) continue;
                        double Limit;
                        if (Cache && Upper.Stamp && Lower->Stamp)
                        {
                            auto& Joint = Cache->Joints.AddUninitialized_GetRef(Key);
                            if (Joint.Upper != Upper.Stamp || Joint.Lower != Lower->Stamp)
                                Joint = {Upper.Stamp,Lower->Stamp,JointLimit(P,Q)};
                            Limit = Joint.Limit;
                        }
                        else Limit = JointLimit(P,Q);
                        if (Limit < 0.) continue;
                        Links.push_back({Key,uint64(P.Id),uint64(Q.Id),0,0});
                        Strength.push_back({Key,Newton(Limit*Rules.Scale)});
                    }
                }
                return true;
            }

            D::CollapsePlan Solve() const
            {
                // 每一轮至少撤锚、断边或让一个节点失去输入支撑，另留一轮确认收敛。
                return D::plan_collapse(Nodes,Anchors,Links,Weights,Strength,{},{},
                    Nodes.size()+Anchors.size()+Links.size()+1);
            }
        };

        static void AppendGroups(const D::CollapsePlan& Plan, TArray<TArray<int32>>& Out)
        {
            for (const auto& Round : Plan.rounds)
            for (const auto& Group : Round.detached_groups)
            {
                auto& Members = Out.AddDefaulted_GetRef();
                for (auto Id : Group) Members.Add(int32(Id));
            }
        }
    }

    EPlacement Validation::CheckLoad(TConstArrayView<FPiece> Parts, FLoadRules Rules, int32& Problem,
        TSet<int32>* Unsupported)
    {
        namespace D = gametools::destruction;
        StockLoad::FGraph Graph;
        if (!Graph.Build(Parts,nullptr,Rules)) return EPlacement::Invalid;
        const auto Support = D::analyze_stability(Graph.Nodes,Graph.Anchors,Graph.Links);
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
        const auto LoadResult = D::analyze_load(Support,Graph.Weights,Graph.Strength);
        if (LoadResult.status != D::LoadStatus::Success) return EPlacement::Invalid;
        Problem = !LoadResult.overloaded_nodes.empty() ? int32(LoadResult.overloaded_nodes.front()) :
            !LoadResult.overloaded_edges.empty() ? int32(LoadResult.overloaded_edges.front() >> 32) : 0;
        return EPlacement::Ready;
    }

    bool EvaluateStock(TArray<FPiece>& Pending, int32 FloorId, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed)
    {
        TSet<int32> Roots{FloorId};
        const auto Members = Load::Members(Roots,Pending,Load::GridFor(Pending,Rules));
        if (!EvaluateStock(Pending,Members,Rules,OutGroups,Changed)) return false;
        Changed.Sort();
        Changed.SetNum(Algo::Unique(Changed),EAllowShrinking::No);
        return true;
    }

    bool EvaluateStock(TArray<FPiece>& Pending, const TArray<int32>& Members, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed)
    {
        StockLoad::FGraph Graph;
        if (!Graph.Build(Pending,&Members,Rules)) return false;
        const auto Plan = Graph.Solve();
        if (Plan.status != gametools::destruction::CollapseStatus::Success) return false;
        StockLoad::AppendGroups(Plan,OutGroups);
        const auto Disconnect = [&](uint64 Link)
        {
            const int32 Index = Graph.Indices.FindChecked(int32(Link >> 32)).Index;
            Pending[Index].BrokenSupports.AddUnique(int32(uint32(Link)));
            Changed.Add(Index);
        };
        for (const auto& Round : Plan.rounds)
        {
            for (const auto Id : Round.revoked_anchors)
            {
                const int32 Index = Graph.Indices.FindChecked(int32(Id)).Index;
                Pending[Index].Contacts = 0;
                Changed.Add(Index);
            }
            for (const auto Edge : Round.overloaded_edges) Disconnect(Edge);
            for (const auto Edge : Round.separated) Disconnect(Edge);
        }
        return true;
    }

    TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId,
        TConstArrayView<uint64> Broken, FLoadRules Rules, int32 RemoveId)
    {
        TArray<TArray<int32>> Groups;
        TSet<int32> Roots{FloorId};
        const auto Members = Load::Members(Roots,Pieces,Load::GridFor(Pieces,Rules));
        StockLoad::FGraph Graph;
        if (!Graph.Build(Pieces,&Members,Rules,Broken,RemoveId)) return Groups;
        const auto Plan = Graph.Solve();
        if (Plan.status == gametools::destruction::CollapseStatus::Success)
            StockLoad::AppendGroups(Plan,Groups);
        return Groups;
    }

}

GH::Building::FJointCache& AGHGalaxyGameState::GetJointCache() const
{
    if (!JointCache) JointCache = MakeShared<GH::Building::FJointCache>();
    return *JointCache;
}

FString AGHGalaxyGameState::CheckBuildRules(TOptional<GH::Building::FLoadRules> NewRules, bool bChangeWood, bool bChangeStone) const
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
