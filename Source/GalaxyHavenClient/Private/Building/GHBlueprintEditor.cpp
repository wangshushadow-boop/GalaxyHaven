#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBuildText.h"
#include "Camera/CameraActor.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/SViewport.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    FReply SBlueprintPanel::Record()
    {
        MemberPage = 0;
        Selected = {};
        Edited = {};
        Title = BuildText::String(TEXT("新构件"),TEXT("New part"));
        Notice.Reset();
        return Switch(EMode::Capture);
    }

    FReply SBlueprintPanel::Customize(const FBlueprintEntry& Entry)
    {
        Edited = Entry.OverwriteTarget();
        Title = Edited.Name;
        Selected.Load(Entry.Design);
        MemberPage = 0;
        Notice = BuildText::String(TEXT("勾选要保留的零件，点「组合编辑」可整组移动、替换或加入其他设计。"),
            TEXT("Keep the parts you want, then edit groups to move, replace or insert a design."));
        return Switch(EMode::Edit);
    }

    void SBlueprintPanel::SelectBox(FVector2D A, FVector2D B)
    {
        const auto* Scene = State();
        if (!Scene || !Scene->Structures().IsReady() || !HasBuilder()) return;
        auto* Client = Player->GetWorld()->GetGameViewport();
        if (!Client || !Client->GetGameViewportWidget()) return;
        const auto& Geo = Client->GetGameViewportWidget()->GetCachedGeometry();
        FVector2D Size;
        Client->GetViewportSize(Size);
        if (Size.X <= 0 || Size.Y <= 0) return;
        const FBox2D Area(A.ComponentMin(B),A.ComponentMax(B));
        TArray<FPiece> Picked;
        for (const auto& Piece : Scene->Structures().Pieces())
        {
            if (!Piece.Fixed() || Piece.Kind != EPart::Module) continue;
            FVector2D Pixel;
            if (!Player->ProjectWorldLocationToScreen(Piece.Pose().GetLocation(),Pixel)) continue;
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
        Selected.SelectBox(MoveTemp(Picked),*Scene);
        MemberPage = 0;
        Notice = TEXT("已框选，请编辑选区并指定拼接基准");
    }

    FReply SBlueprintPanel::ToggleMember(int32 Id, bool bBase)
    {
        Notice.Reset();
        Selected.ToggleMember(Id,bBase);
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Save(bool bCopy)
    {
        FBlueprintDesign Selection;
        const auto Check = AssemblyDraft ? EPlacement::Ready : Selected.Read(Selection,State());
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
        if (!Library.Save(Item, Title, AssemblyDraft ? AssemblyDraft->Design : Selection, Notice)) return FReply::Handled();
        Notice = TEXT("已保存到构件列表");
        Tab = ETab::Parts;
        return Switch(EMode::Browse);
    }

    void SBlueprintPanel::Highlight(const AGHGalaxyGameState& Scene, int32 Hover)
    {
        const TSet<int32> Marked(Selected.Ids);
        for (const auto& Part : Scene.Structures().Pieces())
        {
            if (!Part.Fixed()) continue;
            if (Part.Id == Selected.Base)
                Preview.MarkOrigin(Part.Pose());
            if (Marked.Contains(Part.Id)) Preview.Add(Part, FLinearColor::Green);
            else if (Hover && Part.Id == Hover) Preview.Add(Part, FLinearColor::Yellow);
        }
        Preview.Show(*Camera.Get());
    }

    void SBlueprintPanel::UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FPiece Part;
        FGHBuildRequest Request;
        const auto Check = Walker->Construction().PreviewDismantle(Eye, Direction, Part, Request);
        const bool bValid = Check == EPlacement::Ready && Part.Fixed() && Part.Kind == EPart::Module;
        if (bClick)
        {
            if (bValid)
            {
                if (Selected.TogglePart(Part,Scene))
                {
                    MemberPage = 0;
                    Notice.Reset();
                }
                else Notice = TEXT("选区超出组合容量，请缩小范围");
            }
            else Notice = Check == EPlacement::Ready || Check == EPlacement::Invalid ?
                BuildText::String(TEXT("请选已固定的方材，避开残件"),TEXT("Select fixed stock. Skip debris.")) :
                BuildText::Reason(Check).ToString();
        }
        if (Selected.FromSite() && !Selected.Matches(Scene))
        {
            Hint = TEXT("现场已变化。左键重新选取，或保留旧草稿仅在本机保存");
            Preview.Clear();
            return;
        }
        Hint = Selected.Source.Parts.IsEmpty() ?
            BuildText::String(TEXT("单击选择一根方材，或拖框批量选择。绞盘和设施不记录"),
                TEXT("Click a piece or drag a box. Winches and facilities are excluded.")) :
            Summary(Selected.Source.Parts) + BuildText::String(TEXT("   ·   单击增减方材，拖框重新选择"),
                TEXT("   ·   Click to toggle a piece or drag a new box."));
        Highlight(Scene, bValid ? Part.Id : 0);
    }
}
