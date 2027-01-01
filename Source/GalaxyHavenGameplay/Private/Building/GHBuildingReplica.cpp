#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHBlueprintTypes.h"

namespace GH::Building
{
    static bool SameLocalState(const FPieceState& A, const FPieceState& B, bool bAllowNewLinks = false)
    {
        if (A.LocalCm != B.LocalCm || A.SubCm != B.SubCm || A.Twist != B.Twist ||
            A.ModuleDamage != B.ModuleDamage) return false;
        if (!bAllowNewLinks || A.SupportCount() >= B.SupportCount())
            return A.HostId == B.HostId && A.LinkId == B.LinkId && A.ExtraSupports == B.ExtraSupports;
        for (int32 K = 0; K < A.SupportCount(); ++K)
            if (A.SupportAt(K) != B.SupportAt(K)) return false;
        return true;
    }

    bool SameRecord(const FGHPlacedPart& A, const FGHPlacedPart& B, double FloorTolerance)
    {
        if (A.Revision != B.Revision || !SameLocalState(A, B)) return false;
        bool bSame = true;
        A.VisitFields([&](FPieceState::EField Field, const auto&)
        {
            switch (Field)
            {
            case FPieceState::EField::Kind: case FPieceState::EField::Spec:
            case FPieceState::EField::Drill: case FPieceState::EField::Undamaged:
                bSame &= A.SameGeometry(B); break;
            case FPieceState::EField::Id: bSame &= A.Id == B.Id; break;
            case FPieceState::EField::FloorId: bSame &= A.FloorId == B.FloorId; break;
            case FPieceState::EField::Floor: bSame &= A.Floor.Equals(B.Floor, FloorTolerance); break;
            case FPieceState::EField::Rotation: bSame &= A.Rotation == B.Rotation; break;
            case FPieceState::EField::HostId: case FPieceState::EField::LinkId:
            case FPieceState::EField::ExtraSupports: case FPieceState::EField::Twist:
            case FPieceState::EField::SubCm: case FPieceState::EField::LocalCm:
            case FPieceState::EField::ModuleDamage: break;
            case FPieceState::EField::Contacts: bSame &= A.Contacts == B.Contacts; break;
            case FPieceState::EField::GroupId: bSame &= A.GroupId == B.GroupId; break;
            case FPieceState::EField::BrokenSupports: bSame &= A.BrokenSupports == B.BrokenSupports; break;
            case FPieceState::EField::BrokenFaces: bSame &= A.BrokenFaces == B.BrokenFaces; break;
            case FPieceState::EField::AssemblyPath: bSame &= A.AssemblyPath == B.AssemblyPath; break;
            case FPieceState::EField::Removed: bSame &= A.bRemoved == B.bRemoved; break;
            case FPieceState::EField::Count: break;
            }
        });
        return bSame;
    }

    namespace
    {
        bool ValidRecord(const FGHPlacedPart& Part)
        {
            // 接面归一侧持有，只有入边的构件也可能得到支撑。收齐引用后再检查连通性。
            if (!Blueprint::ValidPath(Part.AssemblyPath) ||
                Part.GroupId < 0 || Part.GroupId > Part.Id || (Part.bRemoved && Part.GroupId) ||
                Part.Contacts > FMath::Max(1,Part.BoxCount()) ||
                Part.ModuleDamage < 0 || Part.ModuleDamage >= 10000 ||
                Part.ExtraSupports.Num() > MaxSupportEntries || Part.BrokenSupports.Num() > MaxSupportEntries ||
                Part.BrokenFaces.Num() > FGHBrokenFace::MaxFaces) return false;
            for (int32 I = 0; I < Part.BrokenFaces.Num(); ++I)
                if (Part.BrokenFaces.Find(Part.BrokenFaces[I]) != I) return false;
            return Validation::ValidSupports(Part,[](int32){ return true; }) && Validation::ValidPlacement(Part);
        }

        bool ValidTransition(const FGHPlacedPart& Old, const FGHPlacedPart& Part, bool bAcrossVersions = false)
        {
            if (Part.Revision == Old.Revision) return SameRecord(Old,Part,UE_KINDA_SMALL_NUMBER);
            if (Part.Revision < Old.Revision || !Validation::ValidStockEdit(Old,Part,UE_DOUBLE_SMALL_NUMBER)) return false;

            // 连续版本按单次移动校验。补齐快照可能跨多次移动和损伤，最终坐标仍需匹配真实地锚。
            if ((Part.FloorId != Old.FloorId || !Part.Floor.Equals(Old.Floor)) &&
                (Old.bRemoved || Old.GroupId || (!bAcrossVersions && !Blueprint::MayReanchor(Old,Part))))
                return false;

            // 脱落件只可减料，原设计保持不变。组首只能向更大的成员编号推进。
            if ((Old.bRemoved || Old.GroupId) && (!SameLocalState(Old,Part,Old.GroupId != 0) ||
                Old.Spec != Part.Spec || Old.DesignShape() != Part.DesignShape() ||
                (Old.Drill != Part.Drill && !Old.Drill.Covers(Part.Drill)))) return false;
            if (!Part.bRemoved && (Old.bRemoved || Part.GroupId < Old.GroupId)) return false;

            // 截短可以移走整个接面。保留原引用时不能借移动、钻孔或补柱消除断口。
            for (int32 Id : Old.BrokenSupports)
                if (Part.ReferencesSupport(Id) && !Part.BrokenSupports.Contains(Id)) return false;
            return true;
        }

        // 先收齐本版全部记录，再从仍在地面的实例向外传播。引用可以指向后补的新编号，
        // 但不能越过钻孔、断口或失去接地的闭环。已拆构件保留在表中以核对历史接点。
        bool ValidReferences(const TArray<const FGHPlacedPart*>& Records, const TMap<int32,int32>& Indices,
            TConstArrayView<int32> Changed, TConstArrayView<FGHPlacedPart> Previous, int32 BaseRevision)
        {
#if WITH_DEV_AUTOMATION_TESTS
            Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
            TArray<FPiece> Parts;
            Parts.Reserve(Records.Num());
            for (const auto* Record : Records) Parts.Add(FPiece{*Record});
#if WITH_DEV_AUTOMATION_TESTS
            CopyTime.Stop(Parts.Num());
#endif
            // 只有沿原轴截短才能改变仍在引用的旧断口，不能借挪动、转向消除断口。
            const auto SameAxis = [](const FPieceState& Old, const FPieceState& After)
            {
                const double Shift = .5*(After.Spec.StartCm+Module::EndCm(After.Spec)-
                    Old.Spec.StartCm-Module::EndCm(Old.Spec));
                return After.Twist == Old.Twist && After.Pose().GetLocation().Equals(
                    Old.Pose().TransformPosition(FVector(0.,0.,Shift)),Module::ContactToleranceCm);
            };
            // 断口可能在另一端截短时缩小或消失。必须等双方记录齐全，按与专服相同的接面复算。
            for (const auto& Old : Previous)
            {
                if (Old.BrokenFaces.IsEmpty() && !Old.GroupId && !Old.bRemoved) continue;
                const auto* Index = Indices.Find(Old.Id);
                if (!Index) continue; // 本批卸载，余下记录仍必须通过完整引用检查。
                const auto& Owner = Parts[*Index];
                // 动态件的旧接头不可换位。追加的下件必须来自本次之后的新片，允许快照跨过后续断裂。
                if (Old.GroupId)
                {
                    for (int32 K = Old.SupportCount(); K < Owner.SupportCount(); ++K)
                    {
                        const int32 Id = Owner.SupportAt(K);
                        const auto* J = Indices.Find(Id);
                        if (Id <= Previous.Last().Id || !J || Parts[*J].Fixed() ||
                            !Module::HasContactGeometry(Parts[*J],Owner,true)) return false;
                    }
                }
                if (Owner.BrokenFaces == Old.BrokenFaces) continue;
                TArray<FGHBrokenFace> Required;
                for (auto Face : Old.BrokenFaces)
                {
                    if (!Owner.ReferencesSupport(Face.LowerId)) continue;
                    const auto* Base = Indices.Find(Face.LowerId);
                    if (!Base) return false;
                    if (!Owner.BrokenFaces.Contains(Face))
                    {
                        const auto* Prior = Previous.FindByPredicate([&](const auto& P){ return P.Id == Face.LowerId; });
                        if (!Prior || !SameAxis(Old,Owner) || !SameAxis(*Prior,Parts[*Base])) return false;
                    }
                    if (Module::ClipBrokenFace(Parts[*Base],Owner,Face)) Required.AddUnique(Face);
                }
                if (Old.bRemoved && Required.Num() != Owner.BrokenFaces.Num()) return false;
                if (Old.GroupId)
                    for (const auto& Face : Owner.BrokenFaces)
                        if (Face.LowerId <= Previous.Last().Id && !Required.Contains(Face)) return false;
                for (const auto& Cut : Required)
                    if (!Owner.BrokenFaces.ContainsByPredicate([&](const FGHBrokenFace& F)
                        { return F.LowerId == Cut.LowerId && F.Direction == Cut.Direction &&
                            F.Min.Equals(Cut.Min,Module::ContactToleranceCm) &&
                            F.Max.Equals(Cut.Max,Module::ContactToleranceCm); })) return false;
            }
            TMultiMap<int32,int32> Adjacent;
            TSet<uint64> Seen;
            TArray<int32> Queue;
            TBitArray<> Reached(false,Parts.Num());
            const auto Anchor = [&](int32 I)
            {
                if (Reached[I]) return;
                Reached[I] = true;
                Queue.Add(I);
            };
            for (int32 I = 0; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                const auto* Root = Indices.Find(P.FloorId);
                if (!Root || !Parts[*Root].GroundModule() || !Parts[*Root].Floor.Equals(P.Floor)) return false;
                if (P.GroupId)
                {
                    const auto* First = Indices.Find(P.GroupId);
                    if (!First || Parts[*First].GroupId != P.GroupId) return false;
                }
                TSet<int32> Broken;
                for (int32 Id : P.BrokenSupports)
                {
                    if (!P.ReferencesSupport(Id) || Broken.Contains(Id)) return false;
                    Broken.Add(Id);
                }
                // 下件可能是后补的大编号。等本版收齐，再按原始未钻的实体校验每个断面。
                for (const auto& Face : P.BrokenFaces)
                {
                    const auto* Base = Indices.Find(Face.LowerId);
                    if (!Base || !P.ReferencesSupport(Face.LowerId) ||
                        !Module::ValidBrokenFace(Parts[*Base],P,Face)) return false;
                }
                // 接头按坐标基准归一侧记录，地形支撑则独立取决于每件的真实接触。
                for (int32 K = 0; K < P.SupportCount(); ++K)
                {
                    const auto* Lower = Indices.Find(P.SupportAt(K));
                    if (!Lower || (P.GroundModule() && !Parts[*Lower].GroundModule())) return false;
                }
                if (!P.Fixed()) continue;
                if (P.Anchored()) Anchor(I);
                for (int32 K = 0; K < P.SupportCount(); ++K)
                {
                    const int32 J = Indices.FindChecked(P.SupportAt(K));
                    const auto& Q = Parts[J];
                    const uint64 Pair = P.Id < Q.Id ? JointId(P,Q) : JointId(Q,P);
                    if (Seen.Contains(Pair)) return false;
                    Seen.Add(Pair);
                    // 上次已验证的完好边只参与连通传播。只要一端变动或带有断口就重验几何。
                    const bool bFullFaces = !P.Drill.Edited() && !Q.Drill.Edited() &&
                        P.BrokenFaces.IsEmpty() && Q.BrokenFaces.IsEmpty();
                    const bool bKnown = bFullFaces && P.BrokenSupports.IsEmpty() && Q.BrokenSupports.IsEmpty() &&
                        Records[I]->Revision <= BaseRevision && Records[J]->Revision <= BaseRevision;
                    if (!bKnown && !Module::ContactFace(Q,P))
                    {
                        // 断裂、钻损后失效的接点只保留历史身份，不能以历史边提供支撑。
                        if (bFullFaces && !JointBroken(P,Q))
                            return false;
                        if (!Module::HasContactGeometry(Q,P,true)) return false;
                        continue;
                    }
                    if (!Q.Fixed()) continue;
                    Adjacent.Add(I,J);
                    Adjacent.Add(J,I);
                }
            }
            for (int32 I = 0; I < Queue.Num(); ++I)
            {
                const int32 Root = Queue[I];
                for (auto It = Adjacent.CreateConstKeyIterator(Root); It; ++It) Anchor(It.Value());
            }
            for (int32 I = 0; I < Parts.Num(); ++I)
                if (Parts[I].Fixed() && !Reached[I]) return false;
            // 只收到后补构件、漏发旧件新增接点时也必须请求快照。完整快照把所有件视为变更件。
            TArray<int32> Missing;
            return RebuildContacts(Parts,Changed,Missing,true) && Missing.IsEmpty();
        }
    }

    EApply ApplyRecords(TArray<FGHPlacedPart>& Current, int32& CurrentRevision, int32 BaseRevision,
        int32 Revision, TConstArrayView<FGHPlacedPart> Records, TArray<int32>* Updated, TOptional<uint32> CoverageCRC)
    {
        if (Revision < 0) return EApply::NeedSnapshot;
        if (Revision < CurrentRevision || (Revision == CurrentRevision && !CoverageCRC)) return EApply::Ignored;
        const bool bSnapshot = BaseRevision == INDEX_NONE;
        if (!bSnapshot && (BaseRevision != CurrentRevision ||
            (!CoverageCRC && (BaseRevision != Revision - 1 || Records.IsEmpty()))))
            return EApply::NeedSnapshot;

        // 即使版本不变也能因换区增减记录。没有本地变化时只核对摘要、推进世界水位。
        if (!bSnapshot && Records.IsEmpty())
        {
            uint32 CRC = 0;
            for (const auto& Part : Current) CRC = ExtendCoverageCRC(CRC,Part);
            if (CRC != *CoverageCRC) return EApply::NeedSnapshot;
            CurrentRevision = Revision;
            return EApply::Applied;
        }
        TSet<int32> Released;
        TArray<int32> Changed;
        for (const auto& Part : Records)
        {
            if (Part.IsRelease())
            {
                if (bSnapshot || !CoverageCRC || Released.Contains(Part.Id)) return EApply::NeedSnapshot;
                Released.Add(Part.Id);
            }
            else Changed.Add(Part.Id);
        }

        // 先用指针拼出候选版本，不修改已提交记录。整批复核接点时再构造可修改的副本。
        const int32 Capacity = (bSnapshot ? 0 : Current.Num()) + Records.Num();
        TArray<const FGHPlacedPart*> Next;
        Next.Reserve(Capacity);
        TMap<int32, int32> Indices;
        Indices.Reserve(Capacity);
        if (!bSnapshot)
        {
            for (const auto& Old : Current)
                if (!Released.Contains(Old.Id)) Indices.Add(Old.Id, Next.Add(&Old));
            if (Next.Num()+Released.Num()!=Current.Num()) return EApply::NeedSnapshot;
        }
        const int32 Retained = Next.Num();
        bool bOrdered = true;
        bool bNewBaseline = bSnapshot;
        for (const auto& Part : Records)
        {
            if (Part.IsRelease()) continue;
            if (!ValidRecord(Part) || Released.Contains(Part.Id) || Part.Revision <= 0 || Part.Revision > Revision ||
                (!bSnapshot && !CoverageCRC && Part.Revision != Revision)) return EApply::NeedSnapshot;
            if (const auto* Index = Indices.Find(Part.Id))
            {
                const auto& Old = *Next[*Index];
                if (*Index >= Retained || Old.Revision > BaseRevision || Part.Revision <= BaseRevision ||
                    !ValidTransition(Old,Part,Part.Revision > BaseRevision+1))
                    return EApply::NeedSnapshot;
                Next[*Index] = &Part;
            }
            else
            {
                bNewBaseline |= Part.Revision <= BaseRevision;
                if (!Next.IsEmpty() && Part.Id < Next.Last()->Id) bOrdered = false;
                Indices.Add(Part.Id, Next.Add(&Part));
            }
        }

        if (bSnapshot)
        {
            // 区域快照允许旧区域的记录不再出现。相同编号仍须符合原实体的变更约束。
            for (const auto& Old : Current)
            {
                const auto* Index = Indices.Find(Old.Id);
                if (!Index && CoverageCRC) continue;
                if (!Index || !ValidTransition(Old,*Next[*Index],Next[*Index]->Revision > int64(CurrentRevision)+1))
                    return EApply::NeedSnapshot;
            }
        }

        // 基准件和组内其他成员可以晚于引用方出现。整批合并后再检查，最后一起提交。
        if (!ValidReferences(Next, Indices, Changed, Current, bNewBaseline ? INDEX_NONE : BaseRevision))
            return EApply::NeedSnapshot;
        if (!bOrdered) Next.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
        if (CoverageCRC)
        {
            uint32 CRC = 0;
            for (const auto* Part : Next) CRC = ExtendCoverageCRC(CRC,*Part);
            if (CRC != *CoverageCRC) return EApply::NeedSnapshot;
        }
        // 常规增量按 ID 追加，现有槽位不动。快照或重新排序时由场景全量重建。
        if (Updated) Updated->Reset(Records.Num());
        if (bSnapshot || !bOrdered || !Released.IsEmpty())
        {
            TArray<FGHPlacedPart> Sorted;
            Sorted.Reserve(Next.Num());
            for (const auto* Part : Next) Sorted.Add(*Part);
            Current = MoveTemp(Sorted);
        }
        else
        {
            Current.SetNum(Next.Num());
            for (const auto& Part : Records)
            {
                const int32 I = Indices.FindChecked(Part.Id);
                Current[I] = Part;
                if (Updated) Updated->Add(I);
            }
        }
        CurrentRevision = Revision;
        return EApply::Applied;
    }
}
