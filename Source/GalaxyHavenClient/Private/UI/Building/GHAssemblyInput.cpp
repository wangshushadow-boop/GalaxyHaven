#include "UI/Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHBuildPresets.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Building/SBuildSurface.h"

namespace GH::Building
{
    bool SBlueprintPanel::CanReuseDesign() const
    {
        const auto* Component = Service();
        return Quick() && Component && Session.Reusable(*Component);
    }

    bool SBlueprintPanel::Prepare(const Pack::FBinding& Choice)
    {
        if (!Choice.Valid()) return false;
        if (Choice.IsPreset())
            return PrepareDesign(BuildPresets::Make(Choice.PresetIndex,Choice.Spec.Material),
                BuildPresets::Name(Choice.PresetIndex).ToString(),EPrepare::Replace);
        if (!Choice.IsDesign()) return false;
        FBlueprintEntry Entry;
        if (!Library.Read(Choice.Design,Choice.Revision,Choice.Digest,Entry))
        {
            Hotbar->ReloadDesigns();
            return false;
        }
        return PrepareDesign(Entry.Design,Entry.Name,EPrepare::Replace);
    }

    bool SBlueprintPanel::PrepareDesign(const FBlueprintDesign& Design, const FString& Name, EPrepare How)
    {
        auto* Component = Service();
        if (!Component || !View->CanPlace() ||
            !Session.Register(*Component,*Placements,Design,How)) return false;
        ShowSet(Design,Name);
        Hint.Reset();
        Notice = BuildText::String(TEXT("正在核对组合  ·  "),TEXT("Checking set  ·  ")) + Name;
        return true;
    }

    FReply SBlueprintPanel::SampleGroup(const FPiece& Base)
    {
        const auto* Scene = State();
        if (!Scene || !Scene->Planet().Structures().IsReady() ||
            (Active() && !Quick()) || Held() || Session.Volume()) return FReply::Handled();

        FBlueprintDesign Design;
        const auto Result = FBlueprintSelection::Sample(Base,*Scene,Design);
        if (Result != EPlacement::Ready) return View->SelectUnavailable(BuildText::Reason(Result));
        if (!PrepareDesign(Design,BuildText::String(TEXT("现场取样"),TEXT("Sampled set"))))
            return View->SelectUnavailable(BuildText::Label(TEXT("暂时无法取样，请稍后重试"),TEXT("Cannot sample yet. Try again shortly.")));
        Session.Alignment.SetHeading(Base.Floor.GetRotation());
        return Equip();
    }

    FReply SBlueprintPanel::Equip(const Pack::FBinding& Choice)
    {
        LastChoice = Choice;
        Hotbar->Model().Select(Choice);
        return Switch(EMode::Place);
    }
}
