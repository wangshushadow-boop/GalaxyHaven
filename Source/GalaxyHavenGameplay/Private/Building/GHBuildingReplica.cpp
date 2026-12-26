#include "Building/GHBuildingReplica.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Building/GHBlueprintTypes.h"

namespace GH::Building
{
    FPiece RestorePiece(const FGHPlacedPart& Record)
    {
        FPiece Part;
        Part.Id = Record.Id;
        Part.FloorId = Record.FloorId;
        Part.Kind = static_cast<EPart>(Record.Kind);
        Part.Rotation = Record.Rotation;
        Part.HostId = Record.HostId;
        Part.LinkId = Record.LinkId;
        Part.ExtraSupports = Record.ExtraSupports;
        Part.Spec = Record.Spec;
        Part.Twist = Record.Twist;
        Part.SubCm = Record.SubCm;
        Part.ModuleDamage = Record.ModuleDamage;
        Part.LocalCm = Record.LocalCm;
        Part.Floor = Record.Floor;
        Part.Contacts = Record.Contacts;
        Part.bRemoved = Record.bRemoved;
        Part.GroupId = Record.GroupId;
        Part.Drill = Record.Drill;
        Part.AssemblyPath = Record.AssemblyPath;
        Part.BrokenSupports = Record.BrokenSupports;
        Part.BrokenFaces = Record.BrokenFaces;
        return Part;
    }

    namespace
    {
        bool ValidRecord(const FGHPlacedPart& Part)
        {
            // 接面归一侧持有，只有入边的构件也可能得到支撑。收齐引用后再检查连通性。
            if (Part.Kind != uint8(EPart::Module) || !Blueprint::ValidPath(Part.AssemblyPath) ||
                Part.GroupId < 0 || Part.GroupId > Part.Id || (Part.bRemoved && Part.GroupId) ||
                Part.Contacts > FMath::Max(1,Part.Drill.Boxes.Num()) ||
                Part.ModuleDamage < 0 || Part.ModuleDamage >= 10000 ||
                Part.ExtraSupports.Num() > MaxSupportEntries || Part.BrokenSupports.Num() > MaxSupportEntries ||
                Part.BrokenFaces.Num() > FGHBrokenFace::MaxFaces || Part.HostId < 0 || Part.HostId == Part.Id ||
                Part.LinkId < 0 || Part.LinkId == Part.Id || (Part.LinkId && (!Part.HostId || Part.HostId == Part.LinkId)) ||
                (!Part.ExtraSupports.IsEmpty() && !Part.LinkId)) return false;
            for (int32 I = 0; I < Part.BrokenFaces.Num(); ++I)
                if (Part.BrokenFaces.Find(Part.BrokenFaces[I]) != I) return false;
            if (!Part.ExtraSupports.IsEmpty())
            {
                TSet<int32> Used{Part.HostId,Part.LinkId};
                for (const int32 Lower : Part.ExtraSupports)
                {
                    if (Lower <= 0 || Lower == Part.Id || Used.Contains(Lower)) return false;
                    Used.Add(Lower);
                }
            }
            return Validation::ValidPlacement(RestorePiece(Part));
        }

        bool ValidTransition(const FGHPlacedPart& Old, const FGHPlacedPart& Part, bool bAcrossVersions = false)
        {
            // 连续版本按单次移动校验。补齐快照可能跨多次移动和损伤，最终坐标仍需匹配真实地锚。
            if (Part.FloorId != Old.FloorId || !Part.Floor.Equals(Old.Floor))
            {
                if (Old.bRemoved || Old.GroupId || Part.Revision <= Old.Revision ||
                    (!bAcrossVersions && !Blueprint::MayReanchor(RestorePiece(Old),RestorePiece(Part))))
                    return false;
            }
            if (Part.Revision < Old.Revision || Part.Rotation != Old.Rotation || Part.Spec.Shape != Old.Spec.Shape ||
                Part.Spec.Material != Old.Spec.Material || Part.Spec.Finish != Old.Spec.Finish ||
                Part.Spec.StartCm < Old.Spec.StartCm ||
                Module::EndCm(Part.Spec) > Module::EndCm(Old.Spec) + UE_DOUBLE_SMALL_NUMBER) return false;

            const bool bSameLinks = Part.HostId == Old.HostId && Part.LinkId == Old.LinkId &&
                Part.ExtraSupports == Old.ExtraSupports;
            const bool bSamePiece = Part.Spec == Old.Spec && Part.LocalCm == Old.LocalCm &&
                Part.SubCm == Old.SubCm && Part.Twist == Old.Twist && Part.ModuleDamage == Old.ModuleDamage;
            if (Part.Revision == Old.Revision)
                return bSamePiece && bSameLinks && Part.bRemoved == Old.bRemoved && Part.GroupId == Old.GroupId &&
                    Part.Contacts == Old.Contacts && Part.Drill == Old.Drill && Part.AssemblyPath == Old.AssemblyPath &&
                    Part.BrokenSupports == Old.BrokenSupports && Part.BrokenFaces == Old.BrokenFaces;
            // 已移交物理的组可以继续断裂拆分，组首只能向更大的成员编号推进。
            if ((Old.bRemoved || Old.GroupId) && (!bSamePiece || !bSameLinks)) return false;
            if (!Part.bRemoved && (Old.bRemoved || Part.GroupId < Old.GroupId)) return false;

            // 截短可以移走整个接面。保留原引用时不能借移动、钻孔或补柱消除断口。
            const auto Retained = [&](int32 Id)
            {
                return Part.HostId == Id || Part.LinkId == Id || Part.ExtraSupports.Contains(Id);
            };
            for (int32 Id : Old.BrokenSupports)
                if (Retained(Id) && !Part.BrokenSupports.Contains(Id)) return false;
            return true;
        }

        // 先收齐本版全部记录，再从仍在地面的实例向外传播。引用可以指向后补的新编号，
        // 但不能越过钻孔、断口或失去接地的闭环。已拆构件保留在表中以核对历史接点。
        bool ValidReferences(const TArray<const FGHPlacedPart*>& Records, const TMap<int32,int32>& Indices,
            TConstArrayView<int32> Changed, TConstArrayView<FGHPlacedPart> Previous, int32 BaseRevision)
        {
            TArray<FPiece> Parts;
            Parts.Reserve(Records.Num());
            for (const auto* Record : Records) Parts.Add(RestorePiece(*Record));
            // 只有沿原轴截短才能改变仍在引用的旧断口，不能借挪动、转向消除断口。
            const auto SameAxis = [](const FGHPlacedPart& Before, const FPiece& After)
            {
                const auto Old = RestorePiece(Before);
                const double Shift = .5*(After.Spec.StartCm+Module::EndCm(After.Spec)-
                    Old.Spec.StartCm-Module::EndCm(Old.Spec));
                return After.Twist == Old.Twist && After.Pose().GetLocation().Equals(
                    Old.Pose().TransformPosition(FVector(0.,0.,Shift)),Module::ContactToleranceCm);
            };
            // 断口可能在另一端截短时缩小或消失。必须等双方记录齐全，按与专服相同的接面复算。
            for (const auto& Old : Previous)
            {
                if (Old.BrokenFaces.IsEmpty() && !Old.GroupId && !Old.bRemoved) continue;
                const auto& Owner = Parts[Indices.FindChecked(Old.Id)];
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
                if ((Old.GroupId || Old.bRemoved) && Required.Num() != Owner.BrokenFaces.Num()) return false;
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
                if (P.Contacts && P.Drill.Connected()) Anchor(I);
                for (int32 K = 0; K < P.SupportCount(); ++K)
                {
                    const int32 J = Indices.FindChecked(P.SupportAt(K));
                    const auto& Q = Parts[J];
                    const uint64 Pair = P.Id < Q.Id ? JointId(P,Q) : JointId(Q,P);
                    if (Seen.Contains(Pair)) return false;
                    Seen.Add(Pair);
                    // 旧版已验证的完好边只参与连通传播。只要一端变动或带有断口就重验几何。
                    const bool bKnown = Records[I]->Revision <= BaseRevision && Records[J]->Revision <= BaseRevision &&
                        !P.Drill.Edited() && !Q.Drill.Edited() && P.BrokenFaces.IsEmpty() && Q.BrokenFaces.IsEmpty() &&
                        P.BrokenSupports.IsEmpty() && Q.BrokenSupports.IsEmpty();
                    FVector Point;
                    int32 Direction;
                    if (!bKnown && !Module::ContactFace(Q,P,Point,Direction))
                    {
                        // 断裂、钻损后失效的接点只保留历史身份，不能以历史边提供支撑。
                        if (!P.Drill.Edited() && !Q.Drill.Edited() && P.BrokenFaces.IsEmpty() &&
                            Q.BrokenFaces.IsEmpty() && !P.BrokenSupports.Contains(Q.Id) &&
                            !Q.BrokenSupports.Contains(P.Id)) return false;
                        auto Original = P, Base = Q;
                        Original.Drill = Base.Drill = {};
                        Original.BrokenFaces.Reset();
                        Base.BrokenFaces.Reset();
                        Original.BrokenSupports.Reset();
                        Base.BrokenSupports.Reset();
                        if (!Module::ContactFace(Base,Original,Point,Direction)) return false;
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
        int32 Revision, TConstArrayView<FGHPlacedPart> Records, TArray<int32>* Updated)
    {
        if (Revision < 0) return EApply::NeedSnapshot;
        if (Revision <= CurrentRevision) return EApply::Ignored;
        const bool bSnapshot = BaseRevision == INDEX_NONE;
        if (!bSnapshot && (BaseRevision != CurrentRevision || BaseRevision != Revision - 1 || Records.IsEmpty()))
            return EApply::NeedSnapshot;

        // 先用指针拼出候选版本。验证期间不改现场，也不深拷贝未变零件的接点和钻孔。
        const int32 Capacity = (bSnapshot ? 0 : Current.Num()) + Records.Num();
        TArray<const FGHPlacedPart*> Next;
        Next.Reserve(Capacity);
        TMap<int32, int32> Indices;
        Indices.Reserve(Capacity);
        if (!bSnapshot)
            for (const auto& Old : Current) Indices.Add(Old.Id, Next.Add(&Old));
        bool bOrdered = true;
        for (const auto& Part : Records)
        {
            if (!ValidRecord(Part) || Part.Revision <= 0 || Part.Revision > Revision ||
                (!bSnapshot && Part.Revision != Revision)) return EApply::NeedSnapshot;
            if (const auto* Index = Indices.Find(Part.Id))
            {
                const auto& Old = *Next[*Index];
                if (bSnapshot || Old.Revision == Revision || !ValidTransition(Old, Part))
                    return EApply::NeedSnapshot;
                Next[*Index] = &Part;
            }
            else
            {
                if (!Next.IsEmpty() && Part.Id < Next.Last()->Id) bOrdered = false;
                Indices.Add(Part.Id, Next.Add(&Part));
            }
        }

        if (bSnapshot)
        {
            // 全量快照保留已删除的记录，不能通过先省略再添加来复用旧编号。
            for (const auto& Old : Current)
            {
                const auto* Index = Indices.Find(Old.Id);
                if (!Index || !ValidTransition(Old,*Next[*Index],Next[*Index]->Revision > CurrentRevision+1))
                    return EApply::NeedSnapshot;
            }
        }

        // 基准件和组内其他成员可以晚于引用方出现。整批合并后再检查，最后一起提交。
        TArray<int32> Changed;
        Changed.Reserve(Records.Num());
        for (const auto& Record : Records) Changed.Add(Record.Id);
        if (!ValidReferences(Next, Indices, Changed, Current, BaseRevision)) return EApply::NeedSnapshot;
        // 常规增量按 ID 追加，现有槽位不动。快照或重新排序时由场景全量重建。
        if (Updated) Updated->Reset(Records.Num());
        Current.SetNum(Next.Num());
        for (const auto& Part : Records)
        {
            const int32 I = Indices.FindChecked(Part.Id);
            Current[I] = Part;
            if (Updated && !bSnapshot && bOrdered) Updated->Add(I);
        }
        if (!bOrdered) Current.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
        CurrentRevision = Revision;
        return EApply::Applied;
    }
}
