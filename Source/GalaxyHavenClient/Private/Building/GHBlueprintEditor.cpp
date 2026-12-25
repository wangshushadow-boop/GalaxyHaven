#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHAssemblyEdit.h"
#include "Building/GHBuildText.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/SViewport.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Record()
    {
        Roots.Reset();
        bSaveSite = false;
        Source = {};
        MemberPage = 0;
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
        bSaveSite = false;
        Edited = MoveTemp(Entry);
        Title = Edited.Name;
        Source = Edited.Design;
        MemberPage = 0;
        Selected = {};
        Selected.Base = 1;
        Undo.Reset();
        for (const auto& Part : Source.Parts) Selected.Ids.Add(Part.Id);
        Notice = BuildText::Label(TEXT("勾选要保留的零件，点「组合编辑」可整组移动、替换或加入其他设计。"),
            TEXT("Keep the parts you want, then edit groups to move, replace or insert a design.")).ToString();
        return Switch(EMode::Edit);
    }

    EPlacement SBlueprintPanel::ReadDraft(FBlueprintDesign& Design) const
    {
        if (AssemblyDraft)
        {
            Design = AssemblyDraft->Design;
            return EPlacement::Ready;
        }
        if (SourceRevision == INDEX_NONE)
        {
            if (Selected.Base == 1 && Selected.Ids.Num() == Source.Parts.Num())
            {
                Design = Source;
                return ValidateBlueprint(Design);
            }
            return Assembly::Subset(Source, Selected.Ids, Selected.Base, Design);
        }
        // 框外的桥墩、梁柱等宿主也参与采集。版本改变后禁止混用新旧两份接头数据。
        const auto* Scene = State();
        const bool bCurrent = Scene && Scene->IsBuildingReady() &&
            Scene->GetBuildRevision() == SourceRevision && Scene->GetTerrainRevision() == TerrainRevision;
        TArray<FPiece> Original;
        return CaptureBlueprint(bCurrent ? Scene->GetHomePieces() : Source.Parts,
            Selected.Ids, Selected.Base, Design, Original);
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
                Notice = TEXT("请检查落地构件的朝向和连接   ·   ") + PlacementMessage(Check).ToString();
                return;
            }
        }
        Roots = MoveTemp(Next);
        SourceRevision = Scene->GetBuildRevision();
        TerrainRevision = Scene->GetTerrainRevision();
        Source = {};
        MemberPage = 0;
        Selected = {};
        Undo.Reset();
        if (Roots.Num()) Selected.Base = Roots[0];
        for (const auto& Part : Scene->GetHomePieces())
            if (Part.Fixed() && Roots.Contains(Part.FloorId))
            {
                Source.Parts.Add(Part);
                Selected.Ids.Add(Part.Id);
            }
        Notice.Reset();
    }

    void SBlueprintPanel::SelectBox(FVector2D A, FVector2D B)
    {
        const auto* Scene = State();
        if (!Scene || !Scene->IsBuildingReady() || !View->Player.IsValid()) return;
        auto* Client = View->Player->GetWorld()->GetGameViewport();
        if (!Client || !Client->GetGameViewportWidget()) return;
        const auto& Geo = Client->GetGameViewportWidget()->GetCachedGeometry();
        FVector2D Size;
        Client->GetViewportSize(Size);
        if (Size.X <= 0 || Size.Y <= 0) return;
        const FBox2D Area(A.ComponentMin(B),A.ComponentMax(B));
        TArray<FPiece> Picked;
        for (const auto& Piece : Scene->GetHomePieces())
        {
            if (!Piece.Fixed() || Piece.Kind == EPart::Block || Piece.Kind == EPart::Fence) continue;
            FVector2D Pixel;
            if (!View->Player->ProjectWorldLocationToScreen(Piece.Pose().GetLocation(),Pixel)) continue;
            const FVector2D Screen = Geo.LocalToAbsolute(Pixel * FVector2D(Geo.GetLocalSize()) / Size);
            if (!Area.IsInsideOrOn(Screen)) continue;
            if (Picked.Num() == MaxDesignParts)
            {
                Notice = TEXT("选区超出组合容量，请缩小范围");
                return;
            }
            Picked.Add(Piece);
        }
        if (Picked.IsEmpty())
        {
            Notice = TEXT("未框到可记录的构件");
            return;
        }
        Roots.Reset();
        Source.Parts = MoveTemp(Picked);
        SourceRevision = Scene->GetBuildRevision();
        TerrainRevision = Scene->GetTerrainRevision();
        MemberPage = 0;
        Selected = {};
        for (const auto& Part : Source.Parts) Selected.Ids.Add(Part.Id);
        const auto* Root = Source.Parts.FindByPredicate([](const FPiece& P)
            { return P.Kind == EPart::Foundation || P.GroundModule(); });
        Selected.Base = Root ? Root->Id : Source.Parts[0].Id;
        Undo.Reset();
        Notice = TEXT("已框选，请编辑选区并指定拼接基准");
    }

    FReply SBlueprintPanel::ToggleMember(int32 Id, bool bBase)
    {
        FSelection Next = Selected;
        Notice.Reset();
        if (bBase) Next.Base = Id;
        else if (Next.Ids.Remove(Id))
        {
            if (Id == Next.Base) Next.Base = Next.Ids.IsEmpty() ? 0 : Next.Ids[0];
        }
        else
        {
            Next.Ids.Add(Id);
            if (!Next.Base) Next.Base = Id;
        }
        Undo = MoveTemp(Selected);
        Selected = MoveTemp(Next);
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Save(bool bCopy)
    {
        FBlueprintDesign Design;
        const auto Check = ReadDraft(Design);
        if (Check != EPlacement::Ready)
        {
            Notice = PlacementMessage(Check).ToString();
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
        if (SourceRevision != INDEX_NONE && bSaveSite && !AssemblyDraft)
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
        const TSet<int32> Marked(Selected.Ids);
        for (const auto& Part : Scene.GetHomePieces())
        {
            if (!Part.Fixed()) continue;
            if (Part.Id == Selected.Base)
                Preview.MarkOrigin(Part.Kind == EPart::Module || Part.LinkId ? Part.Pose() : Part.Floor);
            if (Marked.Contains(Part.Id)) Preview.Add(Part, FLinearColor::Green);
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
                TEXT("仅记录静态落地结构，独立防御墙、积木和残件不支持") : PlacementMessage(Check).ToString();
        }
        // 放开准星后，光标移向工具栏时仍指向最后瞄准的原址。
        if (bValid || View->IsMouseLook() || bClick) MatchSites(Service()->Sites(), bValid ? Part.Id : 0);
        Hint = Source.Parts.IsEmpty() ? TEXT("单击选取整组落地结构，拖框选取局部构件") :
            Summary(Source.Parts) + TEXT("   ·   单击增减落地结构，拖动重选局部构件");
        if (Source.Parts.IsEmpty()) Hint += TEXT("   ·   独立墙、积木、绞盘、设施和动态物体不记录");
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
