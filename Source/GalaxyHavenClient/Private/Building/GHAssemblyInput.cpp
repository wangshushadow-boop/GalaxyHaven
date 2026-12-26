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
        if (!Choice.IsDesign()) return false;
        FBlueprintEntry Entry;
        if (!Library.Read(Choice.Design,Choice.Revision,Choice.Digest,Entry))
        {
            View->Hotbar->ReloadDesigns();
            View->BagNotice = BuildText::Label(TEXT("设计已失效，请重新绑定"),TEXT("Design changed. Bind it again."));
            return false;
        }
        return PrepareDesign(Entry.Design,Entry.Name);
    }

    bool SBlueprintPanel::PrepareDesign(const FBlueprintDesign& Design, const FString& Name)
    {
        auto* Component = Service();
        if (!Component || Operation || Registering || View->Placements.Pending()) return false;
        const int32 Serial = Component->Register(Design);
        if (!Serial) return false;
        ShowSet(Design,Name);
        Registering = QuickSerial = Serial;
        RememberSetSize(Design);
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        bMirror = false;
        Candidate.Reset();
        Alignment = {};
        Hint.Reset();
        Notice = BuildText::Label(TEXT("正在核对组合  ·  "),TEXT("Checking set  ·  ")).ToString() + Name;
        return true;
    }

    FReply SBlueprintPanel::SampleGroup(const FPiece& Base)
    {
        const auto* Scene = State();
        if (!Scene || !Scene->IsBuildingReady() || !View->Walker.IsValid() || Base.AssemblyPath.IsEmpty() ||
            (Active() && !Quick()) || bPressed || VolumeBase) return FReply::Handled();

        // 只采集这个现场实例仍在位的成员。沿用蓝图采集规则保留内部子组，不改个人设计库。
        const auto& Parts = Scene->GetHomePieces();
        TArray<int32> Ids;
        for (const auto& Part : Parts)
            if (Part.Fixed() && !Part.AssemblyPath.IsEmpty() && Part.AssemblyPath[0] == Base.AssemblyPath[0])
                Ids.Add(Part.Id);
        FBlueprintDesign Design;
        TArray<FPiece> Original;
        const auto Result = CaptureBlueprint(Parts,Ids,Base.Id,Design,Original);
        if (Result != EPlacement::Ready) return View->SelectUnavailable(BuildText::Reason(Result));
        if (!PrepareDesign(Design,BuildText::Label(TEXT("现场取样"),TEXT("Sampled set")).ToString()))
            return View->SelectUnavailable(BuildText::Label(TEXT("暂时无法取样，请稍后重试"),TEXT("Cannot sample yet. Try again shortly.")));
        if (View->Hotbar) View->Hotbar->SetActiveDesign({});
        return Equip();
    }

    FReply SBlueprintPanel::Equip()
    {
        if (!Browsing())
        {
            if (!View->bBagOpen) View->bResumeLook = View->IsMouseLook();
            View->bBagOpen = View->bBuilding = false;
            View->SelectedDesign = {};
            View->Construction.ResetIntent();
            View->Walker->Equip(EGHHeldItem::Empty);
        }
        bQuick = true;
        return Switch(EMode::Place);
    }

}

FReply SGHPlanetView::UseDesign(const GH::Pack::FBinding& Choice)
{
    if (!Blueprints || !Walker.IsValid() || !Blueprints->Prepare(Choice))
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("组合不可用，请检查修订或等待上一笔确认"),
            TEXT("Check the design revision or wait for the previous request")));
    Hotbar->SetActiveDesign(Choice);
    return Blueprints->Equip();
}
