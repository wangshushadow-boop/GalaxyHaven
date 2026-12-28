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
    auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
    CloseScene();
    ReturnToChart.ExecuteIfBound();
    return Reply;
}

FReply SGHPlanetView::OpenSettings()
{
    Camera.Controls.OpenSettings(IsMouseLook(), Preferences->On(GH::Options::EId::Cursor));
    InterruptInput(EInputLoss::SwitchMode);
    Menu->Open();
    return FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock().SetUserFocus(Menu.ToSharedRef());
}

FReply SGHPlanetView::ResumeGame()
{
    const bool bCursor = Preferences->On(GH::Options::EId::Cursor);
    return MouseLook(Camera.Active() && Camera.OnSurface() && Camera.Controls.ResumeSettings(bCursor));
}

FReply SGHPlanetView::ToggleBag(GH::Pack::EPage Page)
{
    if (BlueprintControlsInput() || Modes.CampOpen()) return FReply::Handled();
    if (BlueprintActive()) Blueprints->Close();
    if (!Modes.BagOpen())
    {
        Camera.Controls.RememberLook(IsMouseLook());
        InterruptInput(EInputLoss::OpenBag);
        Modes.OpenPanel(FSurfaceInteraction::EPanel::Bag);
        if (auto Pack = PackWidget.Pin()) Pack->Open(Page);
        return SetViewCapture(false);
    }

    // 右键仍按住时也可以关包，恢复镜头前先结束临时转镜。
    Camera.Controls.Reset();
    ResetEntryDrag();
    if (!Hotbar || !Hotbar->Model().PendingDesign())
    {
        Modes.ClosePanel();
        return SetViewCapture(Camera.Controls.ResumeLook());
    }
    // 只有普通关包才应用待选组合，登记失败时留在背包显示原因。
    const auto Choice = Hotbar->Model().Selected();
    Hotbar->Model().CancelPending();
    return UseChoice(Choice);
}

FReply SGHPlanetView::ToggleCamp()
{
    if (BlueprintControlsInput() || !Camera.OnSurface() || !bNetworkPlayer || Modes.BagOpen() || !Player.IsValid()) return FReply::Handled();
    if (Modes.CampOpen())
    {
        Modes.ClosePanel();
        return MouseLook(Camera.Controls.ResumeLook());
    }
    auto* Journey = Player->FindComponentByClass<UGHJourney>();
    if (!Journey) return FReply::Handled();
    if (BlueprintActive()) Blueprints->Close();
    if (!IsValid(Journey->State().Camp)) Journey->Send(EGHAction::Open);
    Camera.Controls.RememberLook(IsMouseLook());
    Modes.OpenPanel(FSurfaceInteraction::EPanel::Camp);
    Construction.ResetIntent();
    return MouseLook(false,true);
}

void SGHPlanetView::PrepareDesignInput()
{
    if (!Modes.PanelOpen()) Camera.Controls.RememberLook(IsMouseLook());
    if (Hotbar) Hotbar->Model().CancelPending();
    Construction.ResetIntent(Modes.Placing());
}

FReply SGHPlanetView::SwitchBlueprintMode(bool bRestoreLook)
{
    if (bRestoreLook && BlueprintActive() && Blueprints->Quick()) PrepareDesignInput();
    if (Blueprints && Blueprints->Placing() && Walker.IsValid())
        Walker->Hands().EquipEntry(GH::Pack::EEntry::Empty);
    if (Modes.BagOpen()) ResetEntryDrag();
    // 仅开关目录时切换光标即可，保留正在按住的移动键及其松键映射。
    const bool bSwitchTool = Modes.Building() || BlueprintControlsInput();
    Modes.SetTool({});
    Modes.ClosePanel();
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
    if (!bNetworkPlayer || (!Modes.BagOpen() && !Modes.Building()) || !Walker.IsValid() || !Blueprints ||
        EntryDrag().Active() || Construction.Draft().Stroke || Placements.Pending()) return FReply::Handled();
    PrepareDesignInput();
    return Blueprints->Open(true);
}

FReply SGHPlanetView::ToggleConstruction()
{
    if (!bNetworkPlayer || !Camera.OnSurface() || !Walker.IsValid() || !Blueprints || EntryDrag().Active()) return FReply::Handled();
    if (BlueprintActive()) return Blueprints->Quick() ? Blueprints->Open() : Blueprints->Exit();

    PrepareDesignInput();
    Construction.Alignment.SelectAxis(GH::Building::FBuildAlignment::StockAxis);
    return Blueprints->Open();
}

// 每次只撤销当前操作。全景和设置菜单在进入地表按键分派前已处理返回。
FReply SGHPlanetView::HandleSurfaceBack(const FKeyEvent& Event)
{
    if (IsBuildFlying()) return MouseLook(false, true);
    if (Event.IsRepeat()) return FReply::Handled();
    if (IsBuildLocked() && RotationTarget())
    {
        UnlockPlacement();
        return IsMouseLook() ? MouseLook(false) : FReply::Handled();
    }
    // 有草稿时只取消这一笔。普通环视先释放鼠标，保留工具供光标操作。
    if (Modes.UsingTool() && Construction.Draft().Active()) return CancelConstruction();
    if (IsMouseLook() || Camera.Controls.IsOrbiting()) return MouseLook(false);
    if (Modes.UsingTool()) return CancelConstruction();
    if (BlueprintActive()) return Blueprints->Key(Event);
    if (EntryDrag().Pressed()) return CancelEntry();
    if (Modes.CampOpen()) return ToggleCamp();
    if (Modes.BagOpen())
    {
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
        return ToggleBag();
    }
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
    if (bNetworkPlayer && Key == EKeys::B && (!BlueprintActive() || !Blueprints->Typing()))
        return Event.IsRepeat() ? FReply::Handled() : ToggleConstruction();

    // 地表、背包和建造目录共用数字键映射。
    if (ShowsHotbar() && (!BlueprintActive() || !Blueprints->Typing()))
    {
        const int32 Slot = GH::Options::HotbarActions().IndexOfByPredicate(
            [Key](const GH::Options::FAction& Action) { return Action.Key == Key; });
        if (Slot != INDEX_NONE) return Event.IsRepeat() ? FReply::Handled() : UseHotbar(Slot);
    }

    const bool bBagKey = Key == EKeys::Tab || Key == EKeys::I;
    if (BlueprintActive())
    {
        if (!Blueprints->Browsing() && !Blueprints->Typing() && !Event.IsRepeat() && (bBagKey || Key == EKeys::J))
        {
            Blueprints->Close();
            return bBagKey ? ToggleBag() : ToggleCamp();
        }
        // 编辑和瞄准模式允许未消费的移动键传给角色，但不再触发其他面板。
        auto Reply = Blueprints->Key(Event);
        if (Reply.IsEventHandled() || BlueprintControlsInput()) return Reply;
    }

    if (bBagKey)
    {
        if (EntryDrag().Pressed()) return CancelEntry();
        return Event.IsRepeat() ? FReply::Handled() : ToggleBag();
    }
    if (Event.IsRepeat() || EntryDrag().Pressed() || Modes.BagOpen()) return FReply::Unhandled();
    if (Key == EKeys::J && bNetworkPlayer) return ToggleCamp();
    if (Modes.CampOpen()) return FReply::Unhandled();
    if (Key == EKeys::M) return LeaveHome();
    if (Key == EKeys::E)
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && Bag->CanAccessChest()) return ToggleBag(GH::Pack::EPage::Chest);
    }
    return FReply::Unhandled();
}
