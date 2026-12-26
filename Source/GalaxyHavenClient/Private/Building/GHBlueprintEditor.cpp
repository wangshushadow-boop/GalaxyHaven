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
        Source = {};
        MemberPage = 0;
        Selected = {};
        Edited = {};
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
        Source = Edited.Design;
        MemberPage = 0;
        Selected = {};
        Selected.Base = 1;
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

    void SBlueprintPanel::ToggleScenePart(const AGHGalaxyGameState& Scene,const FPiece& Part)
    {
        // 仅按本次命中的零件增减框选结果。版本变化时不混合两个现场的零件。
        if (SourceRevision != Scene.GetBuildRevision() || TerrainRevision != Scene.GetTerrainRevision())
        {
            Source = {};
            Selected = {};
        }
        if (Selected.Ids.Remove(Part.Id))
        {
            Source.Parts.RemoveAll([&Part](const FPiece& P){ return P.Id == Part.Id; });
            if (Selected.Base == Part.Id) Selected.Base = Selected.Ids.IsEmpty() ? 0 : Selected.Ids[0];
        }
        else
        {
            const bool bKnown = Source.Parts.ContainsByPredicate([&Part](const FPiece& P){ return P.Id == Part.Id; });
            if (!bKnown && Source.Parts.Num() >= MaxDesignParts)
            {
                Notice = TEXT("选区超出组合容量，请缩小范围");
                return;
            }
            if (!bKnown) Source.Parts.Add(Part);
            Selected.Ids.Add(Part.Id);
            if (!Selected.Base) Selected.Base = Part.Id;
        }
        SourceRevision = Scene.GetBuildRevision();
        TerrainRevision = Scene.GetTerrainRevision();
        MemberPage = 0;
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
            if (!Piece.Fixed() || Piece.Kind != EPart::Module) continue;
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
        Source.Parts = MoveTemp(Picked);
        SourceRevision = Scene->GetBuildRevision();
        TerrainRevision = Scene->GetTerrainRevision();
        MemberPage = 0;
        Selected = {};
        for (const auto& Part : Source.Parts) Selected.Ids.Add(Part.Id);
        const auto* Root = Source.Parts.FindByPredicate([](const FPiece& P)
            { return P.GroundModule(); });
        Selected.Base = Root ? Root->Id : Source.Parts[0].Id;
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
            Notice = TEXT("请确认修改「") + Edited.Name + TEXT("」，已安装的方材不变");
            Refresh();
            return FReply::Handled();
        }
        FBlueprintEntry Item = bCopy ? FBlueprintEntry{} : Edited;
        if (!Library.Save(Item, Title, Design, Notice)) return FReply::Handled();
        Notice = TEXT("已保存到我的组合");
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
                Preview.MarkOrigin(Part.Pose());
            if (Marked.Contains(Part.Id)) Preview.Add(Part, FLinearColor::Green);
            else if (Hover && Part.Id == Hover) Preview.Add(Part, FLinearColor::Yellow);
        }
        Preview.Show(*View->Camera.Get());
    }

    void SBlueprintPanel::UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FPiece Part;
        FGHBuildRequest Request;
        const auto Check = View->Walker->PreviewDismantle(Eye, Direction, Part, Request);
        const bool bValid = Check == EPlacement::Ready && Part.Fixed() && Part.Kind == EPart::Module;
        if (bClick)
        {
            if (bValid) ToggleScenePart(Scene,Part);
            else Notice = Check == EPlacement::Ready || Check == EPlacement::Invalid ?
                BuildText::Label(TEXT("请选已固定的方材，避开残件"),
                    TEXT("Select fixed stock. Skip debris.")).ToString() :
                BuildText::Reason(Check).ToString();
        }
        Hint = Source.Parts.IsEmpty() ?
            BuildText::Label(TEXT("单击选择一根方材，或拖框批量选择。绞盘和设施不记录"),
                TEXT("Click a piece or drag a box. Winches and facilities are excluded.")).ToString() :
            Summary(Source.Parts) + BuildText::Label(TEXT("   ·   单击增减方材，拖框重新选择"),
                TEXT("   ·   Click to toggle a piece or drag a new box.")).ToString();
        if (SourceRevision != INDEX_NONE && (Scene.GetBuildRevision() != SourceRevision ||
            Scene.GetTerrainRevision() != TerrainRevision))
        {
            Hint = TEXT("现场已变化。左键重新选取，或保留旧草稿仅在本机保存");
            Preview.Clear();
            return;
        }
        Highlight(Scene, bValid ? Part.Id : 0);
    }
}
