#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Record()
    {
        Roots.Reset();
        Source.Reset();
        Selected = {};
        Edited = {};
        Undo.Reset();
        MatchingSites.Reset();
        TargetSite.Invalidate();
        SourceRevision = INDEX_NONE;
        Title = TEXT("新建筑");
        Notice.Reset();
        return Switch(EMode::Capture);
    }

    FReply SBlueprintPanel::Customize(FBlueprintEntry Entry)
    {
        SourceRevision = INDEX_NONE;
        Edited = MoveTemp(Entry);
        Title = Edited.Name;
        Source = Edited.Design.Parts;
        Selected = {};
        Selected.Base = 1;
        Undo.Reset();
        for (const auto& Part : Source) Selected.Ids.Add(Part.Id);
        Notice = TEXT("可改名、取消构件或另存副本。增建请先在现场施工，再重新记录。");
        return Switch(EMode::Edit);
    }

    EPlacement SBlueprintPanel::ReadDraft(FBlueprintDesign& Design) const
    {
        TArray<FPiece> Original;
        return CaptureBlueprint(Source, Selected.Ids, Selected.Base, Design, Original);
    }

    void SBlueprintPanel::SelectRoot(int32 Root)
    {
        const auto* Scene = State();
        if (!Scene || !Scene->IsBuildingReady()) return;
        if (SourceRevision != Scene->GetBuildRevision() || TerrainRevision != Scene->GetTerrainRevision()) Roots.Reset();
        auto Next = Roots;
        if (!Next.Remove(Root)) Next.Add(Root);
        if (!Next.IsEmpty())
        {
            // 先仅检查地基网格。其余成员允许在编辑页显式排除后再校验。
            FBlueprintDesign Grid;
            TArray<FPiece> Built;
            const auto Check = CaptureBlueprint(Scene->GetHomePieces(), Next, Next[0], Grid, Built);
            if (Check != EPlacement::Ready)
            {
                Notice = TEXT("请选择同向、同高、四邻接的地基   ·   ") + PlacementMessage(Check).ToString();
                return;
            }
        }
        Roots = MoveTemp(Next);
        SourceRevision = Scene->GetBuildRevision();
        TerrainRevision = Scene->GetTerrainRevision();
        Source.Reset();
        Selected = {};
        Undo.Reset();
        if (Roots.Num()) Selected.Base = Roots[0];
        for (const auto& Part : Scene->GetHomePieces())
            if (Part.Fixed() && Roots.Contains(Part.FloorId))
            {
                Source.Add(Part);
                Selected.Ids.Add(Part.Id);
            }
        Notice.Reset();
    }

    FReply SBlueprintPanel::ToggleMember(int32 Id, bool bBase)
    {
        FSelection Next = Selected;
        Notice.Reset();
        if (bBase) Next.Base = Id;
        else if (Next.Ids.Remove(Id))
        {
            FString Children;
            for (const auto& Part : Source)
            {
                if ((Part.FloorId == Id || Part.HostId == Id) && Next.Ids.Remove(Part.Id))
                    Children += FString::Printf(TEXT(" #%d"), Part.Id);
            }
            if (!Children.IsEmpty() && ConfirmOmit != Id)
            {
                ConfirmOmit = Id;
                Notice = FString::Printf(TEXT("取消 #%d 将一并移除以下构件%s 。再次点击确认，或点击撤销。"), Id, *Children);
                return FReply::Handled();
            }
            if (Id == Next.Base)
            {
                Next.Base = 0;
                for (const auto& Part : Source)
                    if (Part.Kind == EPart::Foundation && Next.Ids.Contains(Part.Id)) { Next.Base = Part.Id; break; }
            }
        }
        else
        {
            Next.Ids.Add(Id);
            for (const auto& Part : Source)
                if (Part.Id == Id)
                {
                    Next.Ids.AddUnique(Part.FloorId);
                    if (Part.HostId) Next.Ids.AddUnique(Part.HostId);
                    if (!Next.Base) Next.Base = Part.FloorId;
                }
        }
        ConfirmOmit = 0;
        Undo = MoveTemp(Selected);
        Selected = MoveTemp(Next);
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Save(bool bCopy)
    {
        FBlueprintDesign Design;
        const auto Check = ReadDraft(Design);
        if (Check != EPlacement::Ready || ConfirmOmit)
        {
            Notice = ConfirmOmit ? TEXT("请先确认或撤销关联移除") : PlacementMessage(Check).ToString();
            return FReply::Handled();
        }
        if (!bCopy && Edited.Id.IsValid() && ConfirmOverwrite != Edited.Id)
        {
            ConfirmOverwrite = Edited.Id;
            Notice = TEXT("请确认修改「") + Edited.Name + TEXT("」，旧址保留原设计");
            Refresh();
            return FReply::Handled();
        }
        FBlueprintEntry Item = bCopy ? FBlueprintEntry{} : Edited;
        if (!Library.Save(Item, Title, Design, Notice)) return FReply::Handled();
        Notice = TEXT("已保存到我的蓝图");
        if (SourceRevision != INDEX_NONE)
        {
            const auto* Scene = State();
            auto* Component = Service();
            bool bSubmitted = false;
            if (!Operation && !Registering && Component && Scene && Scene->IsBuildingReady() &&
                Scene->GetBuildRevision() == SourceRevision && Scene->GetTerrainRevision() == TerrainRevision)
            {
                Registering = Component->Register(Design, Selected.Ids, Selected.Base);
                bSubmitted = bRecording = Registering != 0;
                Deadline = FPlatformTime::Seconds() + Debug::Read(Scene->GetWorld(), EGHParam::BuildReply);
            }
            Notice += bSubmitted ? TEXT("，正在核对原址") : TEXT("，原址需重新核对");
        }
        Tab = ETab::Personal;
        return Switch(EMode::Browse);
    }

    void SBlueprintPanel::Highlight(const AGHGalaxyGameState& Scene, int32 Hover)
    {
        for (const auto& Part : Scene.GetHomePieces())
        {
            if (!Part.Fixed()) continue;
            if (Part.Id == Selected.Base) Preview.MarkOrigin(Part.Floor);
            if (Selected.Ids.Contains(Part.Id)) Preview.Add(Part, FLinearColor::Green);
            else if (Hover && Part.FloorId == Hover) Preview.Add(Part, FLinearColor::Yellow);
        }
        Preview.Show(*View->Camera.Get());
    }

    void SBlueprintPanel::MatchSites(const TArray<FBuildSite>& Records, int32 PartId)
    {
        TArray<FGuid> Matches;
        if (PartId)
        {
            for (int32 I = Records.Num() - 1; I >= 0; --I)
                if (Records[I].Built.ContainsByPredicate([PartId](const FPiece& Built){ return Built.Id == PartId; }))
                    Matches.Add(Records[I].Id);
        }
        if (Matches == MatchingSites) return;
        MatchingSites = MoveTemp(Matches);
        TargetSite = MatchingSites.IsEmpty() ? FGuid() : MatchingSites[0];
    }

    FReply SBlueprintPanel::CycleSite()
    {
        if (MatchingSites.Num() < 2) Notice = TEXT("当前没有其他匹配原址");
        else
        {
            const int32 Next = (MatchingSites.IndexOfByKey(TargetSite) + 1) % MatchingSites.Num();
            TargetSite = MatchingSites[Next];
            Notice.Reset();
        }
        return FReply::Handled();
    }

    void SBlueprintPanel::UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FPiece Part;
        FGHBuildRequest Request;
        const auto Check = View->Walker->PreviewDismantle(Eye, Direction, Part, Request);
        const bool bValid = Check == EPlacement::Ready && Part.Fixed() && Part.Kind != EPart::Fence;
        if (bClick)
        {
            if (bValid) SelectRoot(Part.FloorId);
            else Notice = Check == EPlacement::Ready || Check == EPlacement::Invalid ?
                TEXT("仅记录静态地基及其结构，独立防御墙、积木和残件不支持") : PlacementMessage(Check).ToString();
        }
        // 放开准星后，光标移向工具栏时仍指向最后瞄准的原址。
        if (bValid || View->IsMouseLook() || bClick) MatchSites(Service()->Sites(), bValid ? Part.Id : 0);
        Hint = Source.IsEmpty() ? TEXT("瞄准构件，左键选取整座地基及上下层") :
            Summary(Source) + TEXT("   ·   左键增减地基，切换为自由指针后编辑选区");
        if (Source.IsEmpty()) Hint += TEXT("   ·   独立墙、积木、绞盘、设施和动态物体不记录");
        if (SourceRevision != INDEX_NONE && (Scene.GetBuildRevision() != SourceRevision ||
            Scene.GetTerrainRevision() != TerrainRevision))
        {
            Hint = TEXT("现场已变化。左键重新选取，或保留旧草稿仅在本机保存");
            Preview.Clear();
            return;
        }
        Highlight(Scene, bValid ? Part.FloorId : 0);
    }
}
