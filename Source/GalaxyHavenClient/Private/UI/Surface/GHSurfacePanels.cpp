#include "UI/Surface/SGHPlanetView.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Settings/SGHSettingsMenu.h"

using GH::Planet::EInputLoss;
using GH::Planet::FSurfaceInteraction;

bool SGHPlanetView::BlueprintActive() const
{
    return Blueprints && Blueprints->Active();
}

bool SGHPlanetView::BlueprintControlsInput() const
{
    // 浏览目录时只有面板内的控件处理输入，场景仍沿用原有操作。
    return BlueprintActive() && (!Blueprints->Browsing() || Blueprints->Typing());
}

FReply SGHPlanetView::LeaveHome()
{
    CloseScene();
    return ReturnToChart.IsBound() ? ReturnToChart.Execute() : FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
}

FReply SGHPlanetView::OpenSettings()
{
    if (Menu->Active()) return FReply::Handled();
    Camera.Controls.OpenSettings(IsMouseLook(), Preferences->On(GH::Options::EId::Cursor));
    InterruptInput(EInputLoss::SwitchMode);
    return Menu->Open();
}

FReply SGHPlanetView::ResumeGame()
{
    const bool bCursor = Preferences->On(GH::Options::EId::Cursor);
    return MouseLook(Camera.Active() && Camera.OnSurface() && Camera.Controls.ResumeSettings(bCursor));
}

bool SGHPlanetView::CanSwitchPanel() const
{
    return Camera.Active() && Camera.OnSurface() && !Menu->Active() &&
        (!BlueprintActive() || !Blueprints->Typing());
}

void SGHPlanetView::OpenPanel(FSurfaceInteraction::EPanel Panel)
{
    // 从蓝图转入另一面板时沿用进入蓝图前的环视选择。
    if (BlueprintActive()) Blueprints->Close();
    else Camera.Controls.RememberLook(IsMouseLook());

    if (Panel == FSurfaceInteraction::EPanel::Bag) InterruptInput(EInputLoss::OpenBag);
    else Construction.ResetIntent();
    Modes.OpenPanel(Panel);
}

void SGHPlanetView::DismissPanel()
{
    if (Modes.BagOpen())
    {
        ResetEntryDrag();
        if (Hotbar) Hotbar->Model().CancelPending();
    }
    Modes.ClosePanel();
}

FReply SGHPlanetView::CloseForTool(bool bLook)
{
    DismissPanel();
    return MouseLook(bLook);
}

FReply SGHPlanetView::ClosePanel()
{
    const bool bBag = Modes.BagOpen();
    if (bBag && EntryDrag().Pressed()) return CancelEntry();

    // 右键仍按住时也可以关包，恢复镜头前先结束临时转镜。
    Camera.Controls.Reset();
    if (bBag && Hotbar && Hotbar->Model().PendingDesign())
    {
        // 只有普通关包才尝试登记。成功时由蓝图接管输入，失败时留在背包显示原因。
        const auto Choice = Hotbar->Model().Selected();
        Hotbar->Model().CancelPending();
        auto Reply = UseChoice(Choice);
        if (!Modes.BagOpen()) return Reply;
        ResetEntryDrag();
        return SetViewCapture(false);
    }
    DismissPanel();
    const bool bLook = Camera.Controls.ResumeLook();
    return bBag ? SetViewCapture(bLook) : MouseLook(bLook);
}

FReply SGHPlanetView::ToggleBag(GH::Pack::EPage Page)
{
    if (Modes.BagOpen()) return ClosePanel();
    const auto Pack = PackWidget.Pin();
    if (!CanSwitchPanel() || Modes.PanelOpen() || !Pack) return FReply::Handled();
    const bool bTurning = Camera.Controls.IsOrbiting();
    OpenPanel(FSurfaceInteraction::EPanel::Bag);
    Pack->Open(Page);
    auto Reply = SetViewCapture(false);
    if (bTurning && !FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
    return Reply;
}

FReply SGHPlanetView::ToggleCamp()
{
    if (Modes.CampOpen()) return ClosePanel();
    if (!CanSwitchPanel() || Modes.PanelOpen() || !bNetworkPlayer || !Player.IsValid()) return FReply::Handled();
    auto* Journey = Player->FindComponentByClass<UGHJourney>();
    if (!Journey) return FReply::Handled();
    OpenPanel(FSurfaceInteraction::EPanel::Camp);
    if (!IsValid(Journey->State().Camp)) Journey->Send(EGHAction::Open);
    return MouseLook(false, true);
}

void SGHPlanetView::PrepareDesignInput()
{
    if (!Modes.PanelOpen()) Camera.Controls.RememberLook(IsMouseLook());
    Construction.ResetIntent(Modes.Placing());
}

FReply SGHPlanetView::SwitchBlueprintMode(bool bRestoreLook)
{
    if (bRestoreLook && BlueprintActive() && Blueprints->Quick()) PrepareDesignInput();
    if (Blueprints && Blueprints->Placing() && Walker.IsValid())
        Walker->Hands().EquipEntry(GH::Pack::EEntry::Empty);
    // 仅开关目录时切换光标即可，保留正在按住的移动键及其松键映射。
    const bool bSwitchTool = Modes.Building() || BlueprintControlsInput();
    Modes.SetTool({});
    DismissPanel();
    const bool bLook = bRestoreLook && Camera.Controls.ResumeLook();
    SyncBuildSession();
    if (bSwitchTool)
    {
        BlockGun = {};
        return MouseLook(bLook,true);
    }
    ResetBuildView();
    if (!bLook && !HasMouseCapture()) return SetViewCapture(false);
    return MouseLook(bLook);
}

FReply SGHPlanetView::OpenBlueprints()
{
    if (!CanSwitchPanel() || !bNetworkPlayer || (!Modes.BagOpen() && !Modes.Building()) || !Walker.IsValid() || !Blueprints ||
        EntryDrag().Active() || Construction.Draft().Stroke || Placements.Pending()) return FReply::Handled();
    PrepareDesignInput();
    return Blueprints->Open(true);
}

FReply SGHPlanetView::ToggleConstruction()
{
    if (!CanSwitchPanel() || !bNetworkPlayer || !Walker.IsValid() || !Blueprints || EntryDrag().Active()) return FReply::Handled();
    if (BlueprintActive()) return Blueprints->Quick() ? Blueprints->Open() : Blueprints->Exit();

    PrepareDesignInput();
    return Blueprints->Open();
}

// 每次只撤销当前操作。全景和设置菜单在进入地表按键分派前已处理返回。
FReply SGHPlanetView::HandleSurfaceBack(const FKeyEvent& Event)
{
    if (Event.IsRepeat()) return FReply::Handled();
    // Esc 先取消手上的一笔，右键观察期间也不需要先退出环视。
    if (Modes.UsingTool()) return CancelConstruction();
    if (BlueprintActive() && Blueprints->Held()) return MouseLook(false);
    if (BlueprintActive()) return Blueprints->Key(Event);
    if (IsMouseLook() || Camera.Controls.IsOrbiting()) return MouseLook(false);
    if (Modes.BagOpen())
    {
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return SetViewCapture(false);
    }
    if (Modes.PanelOpen()) return ClosePanel();
    if (LockedEncounter)
    {
        SetCombatTarget(nullptr);
        return FReply::Handled();
    }
    if (Construction.Draft().Stroke) return MouseLook(IsMouseLook());
    return OpenSettings();
}

FReply SGHPlanetView::RoutePanelKey(const FKeyEvent& Event)
{
    const FKey Key = Event.GetKey();
    if (Key == EKeys::Tab)
        return Event.IsRepeat() ? FReply::Handled() : ToggleBag();
    if (bNetworkPlayer && Key == EKeys::J)
        return Event.IsRepeat() ? FReply::Handled() : ToggleCamp();
    if (bNetworkPlayer && Key == EKeys::B)
        return Event.IsRepeat() ? FReply::Handled() : ToggleConstruction();

    // 地表、背包和建造目录共用数字键映射。
    if (ShowsHotbar())
    {
        const int32 Slot = GH::Options::HotbarActions().IndexOfByPredicate(
            [Key](const GH::Options::FAction& Action) { return Action.Key == Key; });
        if (Slot != INDEX_NONE) return Event.IsRepeat() ? FReply::Handled() : UseHotbar(Slot);
    }

    if (BlueprintActive())
    {
        // 编辑和瞄准模式允许未消费的移动键传给角色，但不再触发其他面板。
        auto Reply = Blueprints->Key(Event);
        if (Reply.IsEventHandled() || BlueprintControlsInput()) return Reply;
    }

    if (Event.IsRepeat() || EntryDrag().Pressed() || Modes.PanelOpen()) return FReply::Unhandled();
    if (Key == EKeys::M) return LeaveHome();
    if (Key == EKeys::E)
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && Bag->CanAccessChest()) return ToggleBag(GH::Pack::EPage::Chest);
    }
    return FReply::Unhandled();
}
