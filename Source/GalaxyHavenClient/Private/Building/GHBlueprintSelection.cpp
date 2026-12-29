#include "Building/GHBlueprintSelection.h"
#include "Building/GHAssemblyEdit.h"
#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Building
{
    bool FBlueprintSelection::Matches(const AGHGalaxyGameState& Scene) const
    {
        // 区块卸载不改权威修订。选区失去现场碰撞后，只能作为本地草稿读取。
        return Scene.Planet().Structures().Revision() == Revision && Scene.Planet().Revision() == TerrainRevision &&
            !Source.Parts.ContainsByPredicate([](const FPiece& P){ return !P.Active(); });
    }

    void FBlueprintSelection::RecordSite(const AGHGalaxyGameState& Scene)
    {
        Revision = Scene.Planet().Structures().Revision();
        TerrainRevision = Scene.Planet().Revision();
    }

    void FBlueprintSelection::SelectAll()
    {
        Ids.Reset(Source.Parts.Num());
        for (const auto& Part : Source.Parts) Ids.Add(Part.Id);
        Base = Ids.IsEmpty() ? 0 : Ids[0];
    }

    void FBlueprintSelection::Load(const FBlueprintDesign& Design)
    {
        Revision = TerrainRevision = INDEX_NONE;
        Source = Design;
        SelectAll();
    }

    void FBlueprintSelection::SelectBox(TArray<FPiece>&& Parts, const AGHGalaxyGameState& Scene)
    {
        Source.Parts = MoveTemp(Parts);
        Source.Groups.Reset();
        RecordSite(Scene);
        SelectAll();
        if (const auto* Root = Source.Parts.FindByPredicate([](const FPiece& P){ return P.GroundModule(); }))
            Base = Root->Id;
    }

    bool FBlueprintSelection::Remove(int32 Id)
    {
        if (!Ids.Remove(Id)) return false;
        if (Base == Id) Base = Ids.IsEmpty() ? 0 : Ids[0];
        return true;
    }

    bool FBlueprintSelection::TogglePart(const FPiece& Part, const AGHGalaxyGameState& Scene)
    {
        // 同一选区不能混合两次现场的接头数据。
        if (!Matches(Scene))
        {
            *this = {};
            RecordSite(Scene);
        }
        if (Remove(Part.Id))
            Source.Parts.RemoveAll([&Part](const FPiece& P){ return P.Id == Part.Id; });
        else
        {
            if (Source.Parts.Num() >= MaxDesignParts) return false;
            Source.Parts.Add(Part);
            Ids.Add(Part.Id);
            if (!Base) Base = Part.Id;
        }
        return true;
    }

    void FBlueprintSelection::ToggleMember(int32 Id, bool bMakeBase)
    {
        if (bMakeBase) Base = Id;
        else if (!Remove(Id))
        {
            Ids.Add(Id);
            if (!Base) Base = Id;
        }
    }

    void FBlueprintSelection::KeepSelected()
    {
        const TSet<int32> Included(Ids);
        Source.Parts.RemoveAll([&Included](const FPiece& P){ return !Included.Contains(P.Id); });
    }

    EPlacement FBlueprintSelection::Read(FBlueprintDesign& Design, const AGHGalaxyGameState* Scene) const
    {
        if (!FromSite())
        {
            if (Base == 1 && Ids.Num() == Source.Parts.Num())
            {
                Design = Source;
                return ValidateBlueprint(Design);
            }
            return Assembly::Subset(Source,Ids,Base,Design);
        }
        // 框外的宿主也参与采集。现场版本过期时只能读取冻结的选区。
        const bool bCurrent = Scene && Scene->Planet().Structures().IsReady() && Matches(*Scene);
        return CaptureBlueprint(bCurrent ? Scene->Planet().Structures().Pieces() : Source.Parts,Ids,Base,Design);
    }

    EPlacement FBlueprintSelection::Sample(const FPiece& Part, const AGHGalaxyGameState& Scene, FBlueprintDesign& Design)
    {
        const auto& Structures = Scene.Planet().Structures();
        const auto& Parts = Structures.Pieces();
        // 有设计切口的单件也走蓝图采集，直接按编号定位，无需遍历现场。
        if (Part.AssemblyPath.IsEmpty())
            return CaptureBlueprint(Parts,{&Part.Id,1},Part.Id,Design,nullptr,Structures.Grid());
        TArray<int32> Members;
        for (const auto& Piece : Parts)
        {
            if (!Piece.Fixed() || Piece.AssemblyPath.IsEmpty() || Piece.AssemblyPath[0] != Part.AssemblyPath[0]) continue;
            if (!Piece.Active()) return EPlacement::Stale;
            Members.Add(Piece.Id);
        }
        return CaptureBlueprint(Parts,Members,Part.Id,Design,nullptr,Structures.Grid());
    }

    void FAssemblyDraft::TogglePart(int32 Id)
    {
        Group = 0;
        if (!Marked.Remove(Id)) Marked.Add(Id);
    }

    void FAssemblyDraft::PickGroup(int32 Id, bool bAdd)
    {
        if (!bAdd)
        {
            Marked = Assembly::Members(Design,Id);
            Group = Id;
            return;
        }
        const auto Members = Assembly::Members(Design,Id);
        const bool bAll = !Members.ContainsByPredicate([this](int32 I){ return !Marked.Contains(I); });
        for (int32 I : Members)
            if (bAll) Marked.Remove(I);
            else Marked.AddUnique(I);
        Group = 0;
    }

    bool FAssemblyDraft::PickWhole()
    {
        // 只有唯一的顶层组才可能覆盖整个设计，避免依次展开每个顶层组。
        int32 Root = 0;
        for (int32 I = 0; I < Design.Groups.Num(); ++I)
        {
            if (Design.Groups[I].Parent) continue;
            if (Root) { Root = 0; break; }
            Root = I+1;
        }
        if (Root)
        {
            PickGroup(Root,false);
            if (Marked.Num() == Design.Parts.Num()) return true;
        }
        PickGroup(0,false);
        return false;
    }

    EPlacement FAssemblyDraft::Apply(EGroupEdit Edit, FIntVector Delta, int32 TurnsBy, const FBlueprintDesign* Child)
    {
        int32 Target = Group;
        EPlacement Result = EPlacement::Invalid;
        switch (Edit)
        {
        case EGroupEdit::Group:
            Result = Assembly::Group(Design,Marked,Target);
            break;
        case EGroupEdit::Ungroup:
            Result = Assembly::Ungroup(Design,Target);
            Target = 0;
            break;
        case EGroupEdit::Move:
            Result = Assembly::Transform(Design,Target,Delta,TurnsBy);
            break;
        case EGroupEdit::Remove:
            Result = Assembly::Remove(Design,Target);
            Target = 0;
            break;
        case EGroupEdit::Replace:
            if (Child) Result = Assembly::Replace(Design,Target,*Child);
            break;
        case EGroupEdit::Insert:
            if (Child) Result = Assembly::Append(Design,*Child,Target,Marked.Num() == 1 ? Marked[0] : 0);
            break;
        }
        if (Result == EPlacement::Ready)
        {
            Group = Target;
            if (Group) Marked = Assembly::Members(Design,Group);
            else Marked.Reset();
        }
        return Result;
    }
}
