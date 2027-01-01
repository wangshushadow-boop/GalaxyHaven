#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Building/GHBuildText.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/Building/SBuildSurface.h"
#include "Building/GHBuildingView.h"
#include "Camera/GHCamera.h"
#include "Camera/GHCameraProjection.h"
#include "Galaxy/GHGalaxyGameState.h"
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
        if (!Scene || !Scene->Planet().Structures().IsReady() || !HasBuilder()) return;
        const auto ScreenView = View->BuildCamera().Projection();
        if (!ScreenView) return;
        const FBox2D Area(A.ComponentMin(B),A.ComponentMax(B));
        TArray<FPiece> Picked;
        for (const auto& Piece : Scene->Planet().Structures().Pieces())
        {
            if (!Piece.Active() || Piece.Kind != EPart::Module) continue;
            FVector2D Screen;
            if (!ScreenView.ProjectAbsolute(Piece.Pose().GetLocation(), Screen) || !Area.IsInsideOrOn(Screen)) continue;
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
            Notice = BuildText::Reason(Check).ToString();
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

    void SBlueprintPanel::Highlight(const FPiece* Hover)
    {
        const TSet<int32> Marked(Selected.Ids);
        for (const auto& Part : Selected.Source.Parts)
        {
            if (!Part.Active()) continue;
            if (Part.Id == Selected.Base)
                Preview.MarkOrigin(Part.Pose());
            if (Marked.Contains(Part.Id)) Preview.Add(Part, FLinearColor::Green);
        }
        if (Hover && !Marked.Contains(Hover->Id)) Preview.Add(*Hover, FLinearColor::Yellow);
        View->BuildingView().ShowPreview(Preview);
    }

    void SBlueprintPanel::UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Direction, bool bClick)
    {
        FPiece Part;
        FGHBuildRequest Request;
        const auto Check = Walker->Construction()->PreviewDismantle(Eye, Direction, Part, Request);
        const bool bValid = Check == EPlacement::Ready && Part.Active() && Part.Kind == EPart::Module;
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
            Hint = Preferences->Hint(INVTEXT("现场已变化。左键重新选取，或保留旧草稿仅在本机保存"),true).ToString();
            Preview.Clear();
            return;
        }
        Hint = Selected.Source.Parts.IsEmpty() ?
            BuildText::String(TEXT("单击选择一根方材，或拖框批量选择。绞盘和设施不记录"),
                TEXT("Click a piece or drag a box. Winches and facilities are excluded.")) :
            Summary(Selected.Source.Parts) + BuildText::String(TEXT("   ·   单击增减方材，拖框重新选择"),
                TEXT("   ·   Click to toggle a piece or drag a new box."));
        Highlight(bValid ? &Part : nullptr);
    }
}
