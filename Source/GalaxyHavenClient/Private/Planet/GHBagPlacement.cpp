#include "UI/Surface/SGHPlanetView.h"
#include "Home/GHHome.h"
#include "UI/Building/GHBuildText.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "GameFramework/PlayerController.h"

bool SGHPlanetView::HasBuildAccess() const
{
    return Walker.IsValid() && Walker->Construction() && Walker->IsLocallyControlled() &&
        GH::Building::CheckBuildAccess(*Walker.Get(), EGHBuildAction::Place) == GH::Building::EPlacement::Ready;
}

bool SGHPlanetView::CanBuild() const
{
    return HasBuildAccess() && Walker->Actions().Allows(EGHMotion::Tool);
}

bool SGHPlanetView::CanUseEntry(GH::Pack::EEntry Entry) const
{
    using namespace GH::Pack;
    if (!Walker.IsValid() || !Walker->IsLocallyControlled()) return false;
    if (Entry == EEntry::Empty) return true;
    if (Entry == EEntry::Chest && !GH::Home::Allowed(*Walker.Get(), EGHHomeRight::Manage)) return false;
    if (Entry == EEntry::Stock) return CanBuild();
    if (Entry == EEntry::Winch && !Walker->WinchTool()) return false;
    if ((Entry == EEntry::Winch || Entry == EEntry::Blast) && !Walker->Construction()) return false;
    if (Entry == EEntry::Soil) Entry = EEntry::Fill;
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || !FBinding{Entry}.InBag(Bag->GetSnapshot().Layout)) return false;
    const auto Hand = HandItem(Entry);
    return Hand == EGHHeldItem::Empty ? Walker->Actions().Allows(EGHMotion::Tool) : Walker->Hands().CanEquip(Hand);
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen, TOptional<FGHPartSpec> Fixed)
{
    using namespace GH::Pack;
    const auto Blocked = [this]
    {
        auto Reply = SelectUnavailable(GH::Building::BuildText::Label(TEXT("暂时无法切换，请稍后重试"),TEXT("Cannot switch right now.")));
        if (Modes.BagOpen() && HasMouseCapture()) Reply.ReleaseMouseCapture();
        return Reply;
    };
    if (Entry == EEntry::Assembly || !CanUseEntry(Entry) ||
        (Entry == EEntry::Stock && (!Fixed || !FBinding::Stock(Fixed->Material, Fixed->Shape).Valid())))
        return Blocked();

    const bool bUseSoil = Entry == EEntry::Soil;
    if (bUseSoil) Entry = EEntry::Fill;
    const auto Hand = HandItem(Entry);
    // 手持物还会核对目录版本。只有本地换装确实生效才退出当前蓝图或工具。
    if ((Entry == EEntry::Empty || Hand != EGHHeldItem::Empty) && HeldEntry() != Entry)
    {
        Walker->Hands().EquipEntry(Entry);
        if (HeldEntry() != Entry) return Blocked();
    }
    if (bUseSoil && EntryDrag().Pulling()) SubmitBrush();
    // 拖出泥土后保留落点处的光标，点击选择则恢复开包前的镜头。
    const bool bLook = !EntryDrag().Pulling() && UsesLookCamera();
    if (Entry == EEntry::Blast) return SelectAction(EGHBuildAction::Blast,bKeepBagOpen);
    if (Entry == EEntry::Winch) return SelectAction(EGHBuildAction::Winch,bKeepBagOpen);
    if (Entry == EEntry::Stock)
    {
        const bool bChange = ActiveEntry() != Entry || Construction.Part() != *Fixed || BlueprintActive();
        if (bChange) SetBuildAction(EGHBuildAction::Place, Fixed);
        else ClearSelection();
        if (Blueprints) Blueprints->SetStock(*Fixed);
        if (bKeepBagOpen) return FReply::Handled();
        return CloseForTool(bLook);
    }

    SetBuildAction({});
    if (bKeepBagOpen || (Modes.BagOpen() && !bUseSoil))
        return FReply::Handled().ReleaseMouseCapture();
    return CloseForTool(bLook || Hand == EGHHeldItem::Sword || HasAimWeapon());
}

void SGHPlanetView::ClearSelection()
{
    if (Hotbar) Hotbar->Model().Select({});
    if (auto Pack = PackWidget.Pin()) Pack->Notify(FText::GetEmpty());
    if (Bow.Held() || Bow.Pending()) CancelBowInput();
    SelectionNoticeUntil = 0.;
}

GH::Pack::EEntry SGHPlanetView::HeldEntry() const
{
    using GH::Pack::EEntry;
    if (!Walker.IsValid()) return EEntry::Empty;
    return EEntry(Walker->Hands().HeldEntry());
}

GH::Pack::EEntry SGHPlanetView::ActiveEntry() const
{
    using GH::Pack::EEntry;
    if (!Modes.Building()) return HeldEntry();
    switch (Modes.Action())
    {
    case EGHBuildAction::Place: return EEntry::Stock;
    case EGHBuildAction::Shorten: return EEntry::Trim;
    case EGHBuildAction::Blast: return EEntry::Blast;
    case EGHBuildAction::Winch: return EEntry::Winch;
    default: return EEntry::Empty;
    }
}
