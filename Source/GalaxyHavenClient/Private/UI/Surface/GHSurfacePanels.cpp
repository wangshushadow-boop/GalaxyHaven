#include "UI/Surface/SGHPlanetView.h"
#include "Planet/GHPlanetCatalog.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHCampView.h"
#include "Journey/GHCampActions.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Building/GHBuildText.h"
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

FReply SGHPlanetView::LeaveHome(bool bSelectHome)
{
    CloseScene();
    return ReturnToChart.IsBound() ? ReturnToChart.Execute(bSelectHome) : FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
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
    if (BlueprintActive())
    {
        Blueprints->Close();
        SyncBuildSession();
    }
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
    if (Modes.CampOpen()) CampPanel->SetContent(SNullWidget::NullWidget);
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
    PointerInput.Reset();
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
    return Modes.CampOpen() ? ClosePanel() : OpenCamp(EGHHubService::None);
}

FReply SGHPlanetView::OpenCamp(EGHHubService Service)
{
    if (!CanSwitchPanel() || Modes.PanelOpen() || !Player.IsValid()) return FReply::Handled();
    auto* Journey = Player->FindComponentByClass<UGHJourney>();
    if (!Journey || !Walker.IsValid() || !WalkerEpoch.Matches(*Walker.Get())) return FReply::Handled();
    const GH::Camp::FVisit Visit{Journey, FGHActorIntent(*Walker.Get())};
    if (!Visit.Resolve()) return FReply::Handled();
    if (!AGHFieldStation::Nearby(*Walker.Get()))
    {
        Walker->ShowToolFeedback(false, GH::Planet::Role(*Walker->GetWorld()) == EGHPlanetRole::Resource ?
            INVTEXT("请靠近服务站或训练场，并避开遮挡") : INVTEXT("请靠近公共服务站，并避开遮挡"), 1.5);
        return FReply::Handled();
    }
    CampService = Service;
    CampPage = ECampPage::Services;
    CampPanel->SetContent(BuildCampPanel(Visit));
    OpenPanel(FSurfaceInteraction::EPanel::Camp);
    if (!IsValid(Journey->State().Camp) && Visit.Resolve()) Journey->Send(EGHAction::Open);
    return MouseLook(false, true);
}

FReply SGHPlanetView::SwitchBlueprintMode(bool bEntering)
{
    // 首次进入才记录镜头。切换快捷组合或编辑页时沿用原来的环视选择。
    if (bEntering && !Modes.PanelOpen()) Camera.Controls.RememberLook(IsMouseLook());
    // 仅开关目录时切换光标即可，保留正在按住的移动键及其松键映射。
    const bool bSwitchTool = Modes.Building() || BlueprintControlsInput();
    DismissPanel();
    ChangeTool({});
    const bool bLook = !BlueprintActive() && Camera.Controls.ResumeLook();
    if (bSwitchTool) return MouseLook(bLook,true);
    if (!bLook && !HasMouseCapture()) return SetViewCapture(false);
    return MouseLook(bLook);
}

FReply SGHPlanetView::OpenBlueprints()
{
    if (!CanSwitchPanel() || (!Modes.BagOpen() && !Modes.Building()) || !HasBuildAccess() ||
        !Blueprints || EntryDrag().Active() || Construction.Draft().Stroke || Placements.Pending()) return FReply::Handled();
    return Blueprints->Open(true);
}

FReply SGHPlanetView::ToggleConstruction()
{
    if (!CanSwitchPanel() || !Walker.IsValid() || !Blueprints || EntryDrag().Active()) return FReply::Handled();
    if (BlueprintActive() && !Blueprints->Quick()) return Blueprints->Exit();
    if (!Walker->IsLocallyControlled()) return FReply::Handled();
    const auto Access = GH::Building::CheckBuildAccess(*Walker.Get(), EGHBuildAction::Place);
    if (Access != GH::Building::EPlacement::Ready)
    {
        Walker->ShowToolFeedback(false, GH::Building::BuildText::Reason(Access), 1.5);
        return FReply::Handled();
    }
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
    if (Key == EKeys::J)
        return Event.IsRepeat() ? FReply::Handled() : ToggleCamp();
    if (Key == EKeys::B)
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
        if (Walker.IsValid() && CanSwitchPanel() && GH::Planet::Role(*Walker->GetWorld()) == EGHPlanetRole::Hub)
        {
            // 名牌只提示。按键时重新选择，并沿用站点视线及服务端各业务提交检查。
            for (auto Site : {EGHStationSite::Service, EGHStationSite::Port})
            {
                const auto* Station = AGHFieldStation::StationAt(*Walker->GetWorld(), Site);
                const auto* Person = Station ? GH::Camp::Nearest(*Walker.Get(), *Station) : nullptr;
                if (!Person) continue;
                if (Person->Service != EGHHubService::Flights && Person->Service != EGHHubService::Homes)
                    return OpenCamp(Person->Service);
                if (Station->InReach(*Walker.Get())) return LeaveHome(Person->Service == EGHHubService::Homes);
                Walker->ShowToolFeedback(false, INVTEXT("请靠近服务人员并避开遮挡"), 1.5);
                return FReply::Handled();
            }
            Walker->ShowToolFeedback(false, INVTEXT("请靠近服务人员交谈"), 1.5);
            return FReply::Handled();
        }
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (Bag && Walker.IsValid())
        {
            const auto Option = Bag->ChestOption();
            if (Option.Available()) return ToggleBag(GH::Pack::EPage::Chest);
            Walker->ShowToolFeedback(false, GH::Interaction::Failure(Option.Verb, Option.Status()), 2.);
            return FReply::Handled();
        }
    }
    return FReply::Unhandled();
}
