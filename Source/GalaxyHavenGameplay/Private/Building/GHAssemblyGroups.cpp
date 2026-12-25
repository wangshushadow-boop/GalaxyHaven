#include "Building/GHAssemblyGroups.h"
#include "Algo/Reverse.h"

namespace GH::Building::Blueprint
{
    bool ValidPath(TConstArrayView<int32> Path)
    {
        // 新建用首个分配的零件编号，原位编辑用负的施工版本。两种来源互不重号。
        if (Path.IsEmpty()) return true;
        if (!Path[0] || Path[0] == MIN_int32 || Path.Num() > MaxPathEntries) return false;
        for (int32 I = 1; I < Path.Num(); ++I)
            if (Path[I] <= (I > 1 ? Path[I-1] : 0) || Path[I] > MaxDesignGroups) return false;
        return true;
    }

    bool ValidGroups(const FBlueprintDesign& Design)
    {
        if (Design.Parts.Num() > MaxDesignParts || Design.Groups.Num() > MaxDesignGroups ||
            Design.Sockets.Num() > MaxDesignSockets) return false;
        int64 SupportEntries = 0;
        for (const auto& P : Design.Parts)
        {
            SupportEntries += P.ExtraSupports.Num();
            if (SupportEntries > MaxSupportEntries || !P.AssemblyPath.IsEmpty()) return false;
        }
        if (Design.Groups.IsEmpty()) return true;
        TBitArray<> Seen(false, Design.Parts.Num()+1);
        TBitArray<> Used(false, Design.Groups.Num()+1);
        TArray<int32> Depth{0};
        Depth.Reserve(Design.Groups.Num()+1);
        // 父组必须排在子组之前，顺序扫描即可排除自引用和任意长度的环。
        // 预算只统计展开到实际成员上的路径，链式嵌套不产生深度平方的临时表。
        int64 Entries = Design.Parts.Num();
        for (const auto& Group : Design.Groups)
        {
            if (!Depth.IsValidIndex(Group.Parent)) return false;
            const int32 Level = Depth[Group.Parent]+1;
            Entries += int64(Level)*Group.Members.Num();
            if (Entries > MaxPathEntries) return false;
            const int32 Id = Depth.Add(Level);
            Used[Group.Parent] = true;
            for (int32 Member : Group.Members)
            {
                if (Member < 1 || Member > Design.Parts.Num() || Seen[Member]) return false;
                Seen[Member] = true;
                Used[Id] = true;
            }
        }
        return !Used.Contains(false);
    }

    void AssignGroups(const FBlueprintDesign& Design, int32 Instance, TArray<FPiece>& Built)
    {
        check(Design.Parts.Num() == Built.Num());
        TArray<int32> Owners;
        Owners.SetNumZeroed(Built.Num());
        for (int32 I = 0; I < Design.Groups.Num(); ++I)
            for (int32 Member : Design.Groups[I].Members) Owners[Member-1] = I+1;
        for (int32 I = 0; I < Built.Num(); ++I)
        {
            auto& Path = Built[I].AssemblyPath;
            Path.Reset();
            for (int32 Id = Owners[I]; Id; Id = Design.Groups[Id-1].Parent) Path.Add(Id);
            Path.Add(Instance);
            Algo::Reverse(Path);
        }
    }

    void ApplyGroups(const FBlueprintDesign& Design, const FBuildSite* Site, FConstructionPlan& Plan)
    {
        if (Plan.Added.IsEmpty()) return;
        if (Site)
        {
            for (int32 I = 0; I < Plan.Built.Num(); ++I)
                if (Site->Built[I].Id < 0 || Site->Built[I].Id != Plan.Built[I].Id)
                    Plan.Built[I].AssemblyPath = Site->Built[I].AssemblyPath;
        }
        else AssignGroups(Design, Plan.Added[0].Id, Plan.Built);
        int32 J = 0;
        for (const auto& P : Plan.Built)
            if (J < Plan.Added.Num() && Plan.Added[J].Id == P.Id)
                Plan.Added[J++].AssemblyPath = P.AssemblyPath;
    }

    bool CaptureGroups(TConstArrayView<FPiece> Original, FBlueprintDesign& Result)
    {
        if (Original.IsEmpty() || Original.Num() != Result.Parts.Num()) return false;
        const auto& First = Original[0].AssemblyPath;
        bool bSingle = !First.IsEmpty();
        int64 Entries = 0;
        for (const auto& P : Original)
        {
            Entries += P.AssemblyPath.Num();
            if (Entries > MaxPathEntries || !ValidPath(P.AssemblyPath)) return false;
            bSingle = bSingle && !P.AssemblyPath.IsEmpty() && P.AssemblyPath[0] == First[0];
        }
        // 同一实例重存时不增加层级。多个实例合并时每个实例成为独立子组。
        TMap<TPair<int32,int32>,int32> Nodes;
        for (int32 I = 0; I < Original.Num(); ++I)
        {
            const auto& Path = Original[I].AssemblyPath;
            int32 Parent = 0;
            for (int32 J = int32(bSingle); J < Path.Num(); ++J)
            {
                auto& Id = Nodes.FindOrAdd({Parent,Path[J]});
                if (!Id)
                {
                    if (Result.Groups.Num() >= MaxDesignGroups) return false;
                    Id = Result.Groups.Add(FAssemblyGroup{Parent,{}})+1;
                }
                Parent = Id;
            }
            if (Parent) Result.Groups[Parent-1].Members.Add(I+1);
        }
        return true;
    }
}
