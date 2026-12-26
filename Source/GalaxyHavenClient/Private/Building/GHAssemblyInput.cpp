#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/SGHHotbar.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"

namespace GH::Building
{
    bool SBlueprintPanel::Prepare(const Pack::FBinding& Choice)
    {
        auto* Component = Service();
        if (!Choice.IsDesign() || Operation || Registering || !Component || View->Placements.Pending()) return false;
        FBlueprintEntry Entry;
        if (!Library.Read(Choice.Design,Choice.Revision,Choice.Digest,Entry))
        {
            View->Hotbar->ReloadDesigns();
            View->BagNotice = BuildText::Label(TEXT("设计已失效，请重新绑定"),TEXT("Design changed. Bind it again."));
            return false;
        }
        QuickSerial = Component->Register(Entry.Design);
        if (!QuickSerial) return false;
        RememberSetSize(Entry.Design);
        Registering = QuickSerial;
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        bMirror = false;
        Candidate.Reset();
        Alignment = {};
        Hint.Reset();
        Notice = BuildText::Label(TEXT("正在核对组合  ·  "),TEXT("Checking set  ·  ")).ToString() + Entry.Name;
        return true;
    }

    FReply SBlueprintPanel::Equip()
    {
        bQuick = true;
        return Switch(EMode::Place);
    }

}

FReply SGHPlanetView::UseDesign(const GH::Pack::FBinding& Choice)
{
    if (!Blueprints || !Walker.IsValid() || !Blueprints->Prepare(Choice))
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("组合不可用，请检查修订或等待上一笔确认"),
            TEXT("Check the design revision or wait for the previous request")));
    if (!bBagOpen) bResumeLook = IsMouseLook();
    bBagOpen = bBuilding = false;
    SelectedDesign = {};
    Hotbar->SetActiveDesign(Choice);
    Walker->Equip(EGHHeldItem::Empty);
    return Blueprints->Equip();
}
