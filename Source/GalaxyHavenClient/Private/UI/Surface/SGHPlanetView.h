#pragma once
#include "Action/GHActorIntent.h"
#include "Building/GHBuildFocus.h"
#include "Framework/SlateDelegates.h"

#include "UI/Building/SBuildSurface.h"
#include "UObject/StrongObjectPtr.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHBrushInput.h"
#include "Building/GHPlacementSequence.h"
#include "Building/GHConstructionTool.h"
#include "Planet/GHExplorerSuit.h"
#include "Facility/GHHubStaff.h"
#include "Interaction/GHInteraction.h"
#include "Planet/GHSurfaceInteraction.h"
#include "Camera/GHCamera.h"
#include "Camera/GHCameraProjection.h"
#include "Building/GHBuildingView.h"
#include "UI/Inventory/GHFieldPack.h"
#include "UI/Inventory/GHHotbar.h"
#include "Settings/GHPlayerSettings.h"

namespace GH::Building { class SBlueprintPanel; struct FConstructionTarget; }
namespace GH::Building::FreeBuildTest { struct FRun; }

namespace GH::Camp { struct FVisit; }
namespace GH::Pack { class SFieldPack; class SHotbar; }
class SGHSettingsMenu;
class SBox;
class AGHPlanetCharacter;
class UGHDistantPlanet;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class APlayerController;
struct FGHChartPlanet;

class SGHPlanetView : public GH::Building::SBuildSurface
{
public:
    DECLARE_DELEGATE_RetVal_OneParam(FReply, FOnReturn, bool /*选择家园*/);
    SLATE_BEGIN_ARGS(SGHPlanetView) {}
        SLATE_EVENT(FOnReturn, OnReturn)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home,
        const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings);
    virtual ~SGHPlanetView() override;
    static constexpr float RangedReticleY = .45f;
    bool IsMouseLook() const
    {
        return Camera.OnSurface() && !Modes.PanelOpen() && !bBuildCapture &&
            !PointerInput.IsPressed() && Camera.Controls.IsLook(HasMouseCapture());
    }
    const FGHCamera& BuildCamera() const override { return Camera; }
    const GH::Building::FBuildingView& BuildingView() const override { return Buildings; }
    bool IsBuildAdjusting(const FKey& Key) const override { return BuildAdjustment && BuildAdjustment->Key == Key; }
    FReply ToggleBag(GH::Pack::EPage Page = GH::Pack::EPage::Resume);
    GH::Pack::EEntry HeldEntry() const;
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
    FReply OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Mouse) override;
    virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
    virtual FReply OnKeyUp(const FGeometry&, const FKeyEvent&) override;
    virtual void OnFocusLost(const FFocusEvent&) override;
    virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
    virtual TOptional<TSharedRef<SWidget>> OnMapCursor(const FCursorReply& Reply) const override;
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
                          int32, const FWidgetStyle&, bool) const override;

private:
    bool CanUseEntry(GH::Pack::EEntry Entry) const;
    FReply UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen = false, TOptional<FGHPartSpec> Fixed = {});
    bool HasBuildAccess() const;
    bool CanBuild() const override;
    FReply UseChoice(const GH::Pack::FBinding& Choice) override;
    FReply SelectUnavailable(FText Reason) override;
    FReply SwitchBlueprintMode(bool bEntering) override;
    FVector2D AimPoint() const override;
    void SampleDrag(GH::Building::FBuildGesture& Gesture, FVector2D Position) const override;
    bool PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bBox = false) const override;
    void ResetBuildView();
    void UnlockPlacement() override { BuildFocus.Unlock(); }

    GH::Planet::FSurfaceInteraction Modes;
    void ChangeTool(TOptional<EGHBuildAction> Action, TOptional<FGHPartSpec> Part = {});
    void SyncBuildSession() const;
    TSharedPtr<GH::Building::SBlueprintPanel> Blueprints;
    bool BlueprintActive() const;
    bool BlueprintControlsInput() const;
    bool HoldingStroke() const;
    // 左键松开后仍可能按着右键。捕获持续到最后一个按键释放或窗口失焦。
    bool bBuildCapture = false;
    FReply OpenBlueprints();
    FReply ToggleConstruction();
    FReply CancelConstruction();
    friend class FGHSettingsTest;
    float SmoothedFPS = 0.f;
    UGHPlayerSettings* Preferences = nullptr;
    TSharedPtr<SGHSettingsMenu> Menu;
    GH::Planet::FInputBindings InputBindings;
    GH::Planet::FPointerInput PointerInput;
    FReply HandleSurfaceBack(const FKeyEvent& Event);
    FReply RoutePanelKey(const FKeyEvent& Event);
    bool CanSwitchPanel() const;
    void OpenPanel(GH::Planet::FSurfaceInteraction::EPanel Panel);
    FReply ClosePanel();
    void DismissPanel();
    FReply OpenSettings();
    FReply ResumeGame();
    FReply Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse=nullptr);
    FReply KeyDown(const FKeyEvent& Event);
    FReply KeyUp(FKey Key);
    bool CanAttackWithPointer() const;
    bool IsAttackHeld() const { return Bow.Held() || Melee.IsHeld(); }
    void BeginAttack();
    void EndAttack(bool bValidAim);
    FReply ReloadWeapon();
    void CancelAttacks(GH::Planet::EInputLoss Reason);
    FReply CapturePress();
    FReply FinishToolPress(bool bFreeze);
    bool HandleMovementKey(const FKeyEvent& Event);
    FReply PointerDown(const FPointerEvent& Mouse);
    FReply PointerUp(const FPointerEvent& Mouse);
    bool AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const;
    TWeakPtr<GH::Pack::SFieldPack> PackWidget;
    TSharedPtr<GH::Pack::SHotbar> Hotbar;
    const GH::Pack::FBagDrag& EntryDrag() const;
    bool ShowsHotbar() const;
    void UpdateEntryDrag(FVector2D Point);
    void ResetEntryDrag();
    void AbortEntryDrag();
    friend class FGHNetworkTerrainTest;
    friend class FGHUnifiedGUITest;
    friend struct FGHStockUITestRun;
    friend class FGHStockHouseFullTest;
    friend class FGHBuildingInputTest;
    friend class FGHBatchPlacementTest;
    friend class FGHContinuousPlacementTest;
    friend struct GH::Building::FreeBuildTest::FRun;
    friend class FGHFieldPackTest;
    friend class FGHPackActionsTest;
    friend class FGHHotbarTest;
    friend class FGHBrushTargetTest;
    friend class FGHArrivalTest;
    friend class FGHTraversalTest;
    void BuildSurfaceLayout(const FGHChartPlanet& Home,
        const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings);
    TSharedRef<SWidget> BuildHUD(const FGHChartPlanet& Home,
        const TSharedRef<GH::Pack::FPackMemory>& Memory, const TSharedRef<GH::Pack::FHotbar>& Bindings);
    TSharedRef<SWidget> BuildPartBar();
    TSharedRef<SWidget> BuildConstructionBar();
    TSharedRef<SWidget> BuildVitals(bool bHealth);
    FText HeldItemLabel() const;
    FText HeldItemHint() const;
    FText BowHint() const;
    FText SurfaceStatus() const;
    bool WaitingForOrbit() const;
    FText ResourceGuide() const;
    FText BuildFeedback() const;
    FLinearColor BuildFeedbackColor() const;
    FLinearColor StrokeColor() const;
    enum class ECampPage : uint8 { Services, Commerce, Coop };
    ECampPage CampPage = ECampPage::Services;
    TSharedPtr<SBox> CampPanel;
    TSharedRef<SWidget> BuildCampPanel(const GH::Camp::FVisit& Visit);
    TSharedRef<SWidget> BuildCampShortcut();
    EGHHubService CampService = EGHHubService::None;
    FReply ToggleCamp(bool bTalk = false);
    void DrawInstruments(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    FDelegateHandle SpawnHandle;
    void DecorateActor(AActor* Actor);
    FOnReturn ReturnToChart;
    TWeakPtr<SWidget> NavigationBar, ConstructionBar, EditingBar;
    TSharedPtr<SWidget> CampButton;
    TSharedPtr<SWidget> PointerIcon, LinkIcon;
    FReply LeaveHome(bool bSelectHome = false);
    FReply UseHotbar(int32 Slot);

    FReply CancelEntry();
    FReply DropEntry(FVector2D Point);
    void AimEntry(FVector2D Point);
    GH::Pack::EEntry ActiveEntry() const;
    FText ActiveTool() const;
    bool CanInteract() const;
    void UpdateInteractionHints();
    struct FInteractionHints
    {
        GH::Interaction::FOption Pickup{GH::Interaction::EVerb::PickUp};
        GH::Interaction::FOption Chest{GH::Interaction::EVerb::OpenChest};
        int32 AttendantId = 0;
        double NextScan = 0.;
    } InteractionHints;
    FText SelectionNotice;
    double SelectionNoticeUntil = 0.;
    struct FBuildAdjustment
    {
        FKey Key;
        FVector2D Point;
        double TapUntil;
        double TiltDegrees;
        int32 TurnDegrees = 0;
        FVector2D Travel = FVector2D::ZeroVector;
        double Wheel = 0.;
        TOptional<GH::Building::FGripDrag> GripDrag{};
    };
    TOptional<FBuildAdjustment> BuildAdjustment;
    bool UsingBuildView() const;
    GH::Building::FBuildAlignment* AlignmentTarget();
    bool HandleAlignmentKey(const FKeyEvent& Event);
    void EndBuildAdjustment();
    void MoveBuildAdjustment(FVector2D Delta, bool bFine, double Wheel = 0.);
    void DrawBuildAngle(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    void RefreshAlignment();
    TWeakObjectPtr<AActor> LockedTarget;
    int32 LockedEncounter = 0;
    FGHActorIntent GuardActor;
    uint8 GuardEntry = 0;
    int32 GuardPress = 0;
    bool bGuardConfirmed = false;
    void SetSwordGuard(bool bRaised);
    void UpdateSwordGuard();
    void ClearSwordGuard();
    void SetCombatTarget(AActor* Target);
    bool CycleCombatTarget();
    void UpdateCombatFocus();
    void UpdateCombatInput();
    void UpdateAimFeedback(float DeltaSeconds);
    FVector CombatForward() const;
    GH::Planet::FMeleeInput Melee;
    FDelegateHandle ReleaseTick;
    FText MeleeNotice;
    double MeleeNoticeUntil = 0.;
    GH::Planet::FBowInput Bow;
    void UpdateQueuedBow();
    void ReleaseArrow(FVector TargetPoint);
    bool bOutsideBowSeat = false;
    void CancelBowInput();
    enum class EBowSound { Draw, Release, Hit };
    void BowSound(EBowSound Cue) const;
    float RangedFlash = 0.f, RangedFlashDuration = 0.f;
    void CancelMelee();
    void UpdateMelee();
    void NotifyMelee(const FText& Notice);
    void DrawImpacts(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    void DrawWildlife(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool UsesLookCamera() const { return Modes.BagOpen() ? Camera.Controls.ResumeLook() : IsMouseLook(); }
    bool bAiming = false;
    bool HasAimWeapon() const;
    bool UsingBlockGun() const;
    TWeakObjectPtr<AActor> RangedTarget;
    TOptional<FVector> RangedAimPoint(AActor** OutHit = nullptr) const;
    bool IsWorldPoint(FVector2D Position) const;
    bool HasRangedAimPoint() const;
    void SetAim(bool bEnable);
    void ResetPointerInput();
    FReply SetViewCapture(bool bEnable);
    void ApplyViewReply(const FReply& Reply);
    void ReleaseViewCapture();
    FReply MouseLook(bool bEnable, bool bSwitchMode = false);
    // 指针事件使用桌面坐标，OnPaint 的几何原点在窗口内。先经桌面几何转回控件局部坐标。
    FVector2f LocalPointer(FVector2D Point) const { return FVector2f(GetTickSpaceGeometry().AbsoluteToLocal(Point)); }
    void RotateView(FVector2D Delta);
    void UpdateSceneCamera(const FGeometry& Geometry);
    FReply ZoomCamera(double Delta);
    FReply ToggleLanding();
    FReply RestoreFollow();
    FReply ShowPlanet();
    void UpdateFollowCamera(double DeltaSeconds = 0);
    void UpdateWalking(float DeltaSeconds);
    void ApplyWalkInput();
    void TryRoll(bool bPressed);
    void StopWalkInput();
    void InterruptInput(GH::Planet::EInputLoss Reason);
    void AimBrush(FVector2D Position, FGHBuildRequest* Start = nullptr, bool bPassive = false);
    void ApplyTool(FVector2D Position);
    void SetBuildAction(TOptional<EGHBuildAction> Action, TOptional<FGHPartSpec> Part = {});
    void ClearSelection();
    FReply CloseForTool(bool bLook);
    FReply SelectAction(EGHBuildAction Action, bool bKeepBagOpen = false) override;
    FReply ControlWinch(EGHBuildAction Action);
    bool IsDestructive() const
    {
        return UsingBlockGun() || Modes.Action() == EGHBuildAction::Dismantle;
    }
    FReply NextJoint();
    GH::Building::FBlockGun BlockGun;
    GH::Building::FBuildFocus BuildFocus;
    GH::Building::FConstructionTool Construction;
    FReply SampleConstruction();
    GH::Building::FConstructionTarget BuildTarget(bool bPassive = false);
    FReply BeginConstruction();
    FReply EndConstruction();
    FReply ConfirmStock();
    TSharedRef<SWidget> BuildAdjustments();
    TSharedPtr<class SHorizontalBox> SpanControls;
    void RefreshSpanControls();
    GH::Building::FPlacementSequence Placements;
    int32 SubmitPlacement(const FGHBuildRequest& Request);
    static void ConfigureBuildTools(UWorld& World);
    void ClearBuildPreview();
    GH::Building::FBuildingView Buildings;
    GH::Planet::FBrushInput BrushInput;
    bool HasTerrainTool() const;
    void ClearBrush();
    void UpdateBrushMaterial();
    void SubmitBrush();
    FGHCameraProjection DragView;
    uint64 DragViewFrame = MAX_uint64;
    FText BrushHint;
    TStrongObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    TStrongObjectPtr<UMaterialInterface> SceneryMaterial;
    void DrawTarget(const FGHCameraProjection& Projection, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    void ReleaseCamera();
    void OpenScene(APlayerController& Controller);
    void CloseScene();
    TWeakObjectPtr<APlayerController> Player;
    FGHCamera Camera;
    TWeakObjectPtr<AGHHomeScene> Scene;
    TWeakObjectPtr<UGHDistantPlanet> DistantPlanet;
    TStrongObjectPtr<UMaterialInterface> TerrainMaterial;
    TWeakObjectPtr<AGHPlanetCharacter> Walker;
    FGHActionEpoch WalkerEpoch;
    GH::Planet::FExplorerSuit Suit;
    GH::Planet::FWalkInput Walk;
    bool bCharacterFailed = false;
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain;
    FVector2D LastPoint = FVector2D::ZeroVector;
};
