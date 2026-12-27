#include "Building/GHAssemblyGroups.h"

namespace GH::Building::Assembly
{
    Rules::AssemblyView ReadGroups(const FBlueprintDesign& Design)
    {
        Rules::AssemblyView View{Design.Parts.Num(), {}};
        View.groups.reserve(Design.Groups.Num());
        for (const auto& Group : Design.Groups)
            View.groups.push_back({Group.Parent, {Group.Members.GetData(), size_t(Group.Members.Num())}});
        return View;
    }

    void WriteGroups(FBlueprintDesign& Design, const Rules::AssemblyPlan& Plan)
    {
        check(Plan.status == Rules::AssemblyStatus::Success);
        Design.Groups.Reset(int32(Plan.groups.size()));
        for (const auto& Group : Plan.groups)
        {
            auto& Out = Design.Groups.AddDefaulted_GetRef();
            Out.Parent = Group.parent;
            if (!Group.members.empty()) Out.Members.Append(Group.members.data(), int32(Group.members.size()));
        }
    }

    bool ValidGroupData(const FBlueprintDesign& Design)
    {
        if (Design.Parts.Num() > MaxDesignParts || Design.Groups.Num() > MaxDesignGroups) return false;
        int64 SupportEntries = 0;
        for (const auto& P : Design.Parts)
        {
            SupportEntries += P.ExtraSupports.Num();
            if (SupportEntries > MaxSupportEntries || !P.AssemblyPath.IsEmpty()) return false;
        }
        return true;
    }
}

namespace GH::Building::Blueprint
{
    // 现场实例用首件编号，原位改造用负的施工版本。空路径属于独立零件。
    static bool ValidInstance(TConstArrayView<int32> Path)
    {
        return Path.IsEmpty() || (Path[0] != 0 && Path[0] != MIN_int32);
    }

    bool ValidPath(TConstArrayView<int32> Path)
    {
        return ValidInstance(Path) && Assembly::Rules::valid_assembly_path(
            {Path.GetData(), size_t(Path.Num())}, Assembly::Limits);
    }

    bool ValidGroups(const FBlueprintDesign& Design)
    {
        return Assembly::ValidGroupData(Design) &&
            Assembly::Rules::valid_assembly(Assembly::ReadGroups(Design), Assembly::Limits);
    }

    void WritePaths(const Assembly::Rules::AssemblyIndex& Index, int32 Instance, TArray<FPiece>& Built)
    {
        Index.expand(Instance, [&](int32 Part, Assembly::Rules::AssemblyIds Path)
        {
            auto& Out = Built[Part-1].AssemblyPath;
            Out.Reset(int32(Path.size()));
            Out.Append(Path.data(), int32(Path.size()));
        });
    }

    bool AssignGroups(const FBlueprintDesign& Design, int32 Instance, TArray<FPiece>& Built)
    {
        if (Design.Parts.Num() != Built.Num()) return false;
        const auto Index = Assembly::Rules::index_assembly(Assembly::ReadGroups(Design), Assembly::Limits);
        if (!Index) return false;
        WritePaths(*Index, Instance, Built);
        return true;
    }

    EPlacement CaptureGroups(TConstArrayView<FPiece> Parts, TConstArrayView<int32> Indices, FBlueprintDesign& Result)
    {
        if (Indices.IsEmpty() || Indices.Num() != Result.Parts.Num()) return EPlacement::Limit;
        std::vector<Assembly::Rules::AssemblyIds> Paths;
        Paths.reserve(Indices.Num());
        for (int32 Index : Indices)
        {
            const auto& Path = Parts[Index].AssemblyPath;
            if (!ValidInstance(Path)) return EPlacement::Limit;
            Paths.emplace_back(Path.GetData(), size_t(Path.Num()));
        }
        const auto Plan = Assembly::Rules::capture_assembly(Paths, Assembly::Limits);
        // 原路径超限属于采集失败，加入新实例根后才超限则属于无效设计。
        if (Plan.status == Assembly::Rules::AssemblyStatus::PathLimit) return EPlacement::Invalid;
        if (Plan.status != Assembly::Rules::AssemblyStatus::Success) return EPlacement::Limit;
        Assembly::WriteGroups(Result, Plan);
        return EPlacement::Ready;
    }
}
