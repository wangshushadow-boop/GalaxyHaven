#pragma once

#include "Widgets/SCompoundWidget.h"
#include "UObject/StrongObjectPtr.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Building/GHPlacementSequence.h"
#include "Building/GHConstructionTool.h"
#include "Building/GHWallCatalog.h"
#include "Building/GHBlockTypes.h"
#include "Planet/GHExplorerSuit.h"
#include "Planet/GHPlanetInput.h"
#include "Building/GHBuildingView.h"
#include "Inventory/GHFieldPack.h"
#include "Inventory/GHHotbar.h"
#include "Settings/GHPlayerSettings.h"

namespace GH::Building { class SBlueprintPanel; }
namespace GH::Building::FreeBuildTest { struct FRun; }
namespace GH::Planet { enum class EBrushResult; }

namespace GH::Pack { class FHotbar; class SHotbar; }
class SGHSettingsMenu;
class ACameraActor;
class AGHBeast;
class AGHGroundItem;
class AGHPlanetCharacter;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class APlayerController;
struct FGHChartPlanet;

class SGHPlanetView : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHPlanetView) : _AutoLand(false) {}
        SLATE_ARGUMENT(bool, AutoLand)
        SLATE_ARGUMENT(TSharedPtr<GH::Pack::FHotbar>, Hotbar)
        SLATE_EVENT(FSimpleDelegate, OnReturn)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home);
    virtual ~SGHPlanetView() override;
    static constexpr float BowReticleY = .45f;
    bool IsMouseLook() const { return bWalking && !bBagOpen && !bCampOpen && PointerState.IsLook(HasMouseCapture()); }
    FReply PressEntry(GH::Pack::EEntry Entry, const FPointerEvent& Mouse);
    FReply ToggleBag(GH::Pack::EPage Page = GH::Pack::EPage::Resume);
    FText PackNotice() const { return BagNotice; }
    GH::Pack::EEntry HeldEntry() const;
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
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
    friend class GH::Building::SBlueprintPanel;
    TSharedPtr<GH::Building::SBlueprintPanel> Blueprints;
    bool BlueprintActive() const;
    FReply OpenBlueprints();
    friend class FGHSettingsTest;
    float SmoothedFPS = 0.f;
    UGHPlayerSettings* Preferences = nullptr;
    TSharedPtr<SGHSettingsMenu> Menu;
    bool bMenuLook=false, bInitialCursor=false, bRunLocked=false, bSprintLocked=false;
    double LastForward=-1;
    GH::Planet::FInputBindings InputBindings;
    GH::Planet::FPointerCapture PointerState;
    FReply ResumeGame();
    FReply Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse=nullptr);
    FReply KeyDown(const FKeyEvent& Event);
    FReply KeyUp(FKey Key);
    void CancelAttacks(GH::Planet::EInputLoss Reason);
    FReply CapturePress();
    bool HandleMovementKey(const FKeyEvent& Event);
    FReply PointerDown(const FPointerEvent& Mouse);
    FReply PointerUp(const FPointerEvent& Mouse);
    bool SnapHeld() const { return Preferences->Snapping(HeldKeys.Contains(EKeys::LeftAlt)); }
    int32 TurnStep(GH::Building::EPart Kind) const;
    bool AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const;
    friend class GH::Pack::SFieldPack;
    TWeakPtr<GH::Pack::SFieldPack> PackWidget;
    TSharedPtr<GH::Pack::SHotbar> Hotbar;
    void UpdateEntryDrag(FVector2D Point);
    void ResetEntryDrag();
    void AbortEntryDrag();
    friend class FGHHomeTest;
    friend class FGHNetworkTerrainTest;
    friend class FGHBuildingInputTest;
    friend class FGHBatchPlacementTest;
    friend class FGHModuleFitTest;
    friend class FGHMultiSupportNetworkTest;
    friend class FGHAssemblyRecoveryTest;
    friend class FGHContinuousPlacementTest;
    friend struct GH::Building::FreeBuildTest::FRun;
    friend class FGHFieldPackTest;
    friend class FGHPackActionsTest;
    friend class FGHHotbarTest;
    friend class FGHBrushTargetTest;
    friend class FGHBuildTest;
    friend class FGHArrivalTest;
    friend class FGHTraversalTest;
    TSharedRef<SWidget> BuildHUD(const FGHChartPlanet& Home, TSharedPtr<GH::Pack::FHotbar> Bindings);
    TSharedRef<SWidget> BuildOpeningBar();
    TSharedRef<SWidget> BuildBlockBar();
    TSharedRef<SWidget> BuildPartBar();
    TSharedRef<SWidget> BuildConstructionBar();
    TSharedRef<SWidget> BuildVitals(bool bHealth);
    FText HeldItemLabel() const;
    FText HeldItemHint() const;
    FText BowHint() const;
    FText SurfaceStatus() const;
    FText BuildFeedback() const;
    FLinearColor BuildFeedbackColor() const;
    FLinearColor StrokeColor() const;
    TSharedRef<SWidget> BuildCampPanel();
    TSharedRef<SWidget> BuildCampShortcut();
    FReply ToggleCamp();
    void DrawInstruments(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool bAutoLand = false;
    bool bNetworkPlayer = false;
    FDelegateHandle SpawnHandle;
    void DressExplorer(AActor* Actor);
    FSimpleDelegate ReturnToChart;
    TWeakPtr<SWidget> NavigationBar, ConstructionBar;
    TSharedPtr<SWidget> CampButton;
    TSharedPtr<SWidget> PointerIcon, LinkIcon;
    FReply LeaveHome();
    FReply UseHotbar(int32 Slot);
    FReply UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen = false, TOptional<FGHPartSpec> Fixed = {});
    FGHPartSpec PartSpec, DragSpec;
    GH::Pack::FBinding DragDesign, SelectedDesign;
    FReply UseDesign(const GH::Pack::FBinding& Choice);
    FReply DropDesign(FVector2D Point);

    FReply CancelEntry();
    FReply DropEntry(FVector2D Point);
    void AimEntry(FVector2D Point);
    GH::Pack::EEntry ActiveEntry() const;
    FText ActiveTool() const;
    TOptional<GH::Pack::EEntry> PressedEntry;
    FText BagNotice;
    TWeakObjectPtr<AGHGroundItem> NearbyItem;
    double NextPickupScan = 0;
    bool bPulling = false;
    // 拖出预览不覆盖当前工具的角度和手选接点，取消后仍可继续原工具。
    struct FPlacementInput
    {
        int32 Turns = 0;
        int32 LiftSteps = 0;
        int32 Rotation = 0;
        int32 GuideId = 0;
        int32 PreferredSlot = INDEX_NONE;
        int32 LastSlot = INDEX_NONE;
        int32 FloorId = 0;
        int32 TargetId = 0;
        int32 HostId = 0;
        int32 Level = 0;
        bool ChangedAnchor(const GH::Building::FPiece& Plan) const;
        bool Track(const GH::Building::FPiece& Plan, const FGHBuildRequest& Request, bool bFree);
        void ReleaseSnap()
        {
            GuideId = TargetId = FloorId = HostId = Level = 0;
            LastSlot = PreferredSlot = INDEX_NONE;
        }
    };
    FPlacementInput Placement, DragPlacement;
    FPlacementInput& ActivePlacement() { return bPulling ? DragPlacement : Placement; }
    void AdjustPlacement(GH::Building::EPart Kind, int32 Step, bool bRotate, bool bLift);
    static int32 SlotCount(GH::Building::EPart Kind);
    static bool FreePlacement(GH::Building::EPart Kind);
    bool bBagOpen = false;
    bool bCampOpen = false;
    TWeakObjectPtr<AGHBeast> LockedTarget;
    int32 LockedEncounter = 0;
    int32 GuardLife = 0;
    uint8 GuardEntry = 0;
    bool bGuardSent = false;
    bool bGuardConfirmed = false;
    void SetSwordGuard(bool bRaised);
    void SendSwordGuard();
    void SetCombatTarget(AGHBeast* Target);
    bool CycleCombatTarget();
    void UpdateCombatFocus();
    void UpdateCombatInput();
    void UpdateAimFeedback(float DeltaSeconds);
    FVector CombatForward() const;
    GH::Planet::FMeleeInput Melee;
    FDelegateHandle ReleaseTick;
    uint64 SlideInputFrame = MAX_uint64;
    FText MeleeNotice;
    double MeleeNoticeUntil = 0.;
    bool bBowHeld = false;
    struct FQueuedBow
    {
        int32 Life;
        int32 Seat;
        bool bLook;
        TOptional<FVector> ReleasedAim;
        int32 Request = 0;
    };
    TOptional<FQueuedBow> QueuedBow;
    void UpdateQueuedBow();
    void ReleaseArrow(FVector Direction);
    TWeakObjectPtr<AGHBeast> BowTarget;
    bool bOutsideBowSeat = false;
    FVector BowAim(AGHBeast** OutHit = nullptr, FVector* OutPoint = nullptr) const;
    void CancelBowInput();
    enum class EBowSound { Draw, Release, Hit };
    void BowSound(EBowSound Cue) const;
    float RangedFlash = 0.f, RangedFlashDuration = 0.f;
    void CancelMelee();
    void UpdateMelee();
    void NotifyMelee(const FText& Notice);
    void DrawWildlife(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool bResumeLook = false;
    // 背包临时释放鼠标，镜头和已松键的动作仍沿用打开前的视角。
    bool UsesLookCamera() const { return bBagOpen ? bResumeLook : IsMouseLook(); }
    bool bAiming = false;
    double AimAlpha = 0;
    double RangedAlpha = 0;
    double ArmFraction = 1;
    bool HasAimWeapon() const;
    bool CanAttackWithPointer() const;
    bool IsWorldPoint(FVector2D Position) const;
    bool HasFreeAimPoint() const;
    void SetAim(bool bEnable);
    void ResetPointerInput();
    FReply SetViewCapture(bool bEnable);
    FReply MouseLook(bool bEnable);
    FVector2D AimPoint() const;
    // 指针事件使用桌面坐标，OnPaint 的几何原点在窗口内。先经桌面几何转回控件局部坐标。
    FVector2f LocalPointer(FVector2D Point) const { return FVector2f(GetTickSpaceGeometry().AbsoluteToLocal(Point)); }
    void RotateView(FVector2D Delta);
    void UpdateSceneCamera(const FGeometry& Geometry);
    void UpdateCamera();
    FReply ZoomCamera(double Delta);
    FReply ToggleLanding();
    void FollowCharacter(double DeltaSeconds = 0);
    void UpdateWalking(float DeltaSeconds);
    void ApplyWalkInput();
    void UpdateBuildFeedback(float DeltaSeconds);
    void ClearWalkInput();
    void AimBrush(FVector2D Position, bool bApply, FGHBuildRequest* Start = nullptr);
    void PreviewTarget(FVector2D Position, bool bShot, FGHBuildRequest* Start = nullptr);
    FReply SelectPart(GH::Building::EPart Kind);
    void SetBuildAction(EGHBuildAction Action);
    FReply SelectAction(EGHBuildAction Action);
    FReply ControlWinch(EGHBuildAction Action);
    FReply ToggleBlockMode();
    FReply SelectBlockTool(GH::Building::Block::ETool Mode);
    FReply SwitchBlockMaterial();
    bool IsBlockDrag() const;
    void AimBlock(FVector Eye, FVector Aim, FVector2D Position, FGHBuildRequest* Start);
    GH::Building::Block::ETool BlockTool = GH::Building::Block::ETool::Place;
    uint8 BlockMaterial = GH::Building::Block::Wood;
    bool bPinnedBlockMaterial = false;
    bool bShell = false;
    int32 PendingShot = 0;
    float HitFlash = 0;
    bool IsGridTool() const
    {
        return ActionMode == EGHBuildAction::Line || ActionMode == EGHBuildAction::Fill || ActionMode == EGHBuildAction::Erase;
    }
    bool IsWallTool() const { return ActionMode == EGHBuildAction::Cut || ActionMode == EGHBuildAction::Patch || IsGridTool(); }
    bool RemovesCells() const
    {
        using GH::Building::Block::ETool;
        return IsShooting() || ActionMode == EGHBuildAction::Cut || ActionMode == EGHBuildAction::Erase ||
            (ActionMode == EGHBuildAction::Block && BlockTool == ETool::Erase);
    }
    bool CanRotate() const
    {
        return ActionMode == EGHBuildAction::Cut || ActionMode == EGHBuildAction::StrikeJoint || IsGridTool() ||
            ActionMode == EGHBuildAction::Place;
    }
    FText GridModeName() const;
    void AimWall(FVector Eye, FVector Aim, FGHBuildRequest* Start);
    using EOpening = GH::Building::Wall::EOpening;
    EOpening Opening = EOpening::Door;
    bool IsOpening() const { return ActionMode == EGHBuildAction::Cut && Opening != EOpening::Free; }
    FReply SelectOpening(EOpening Shape);
    FReply RotatePart(int32 Step = 1, bool bRotate = false, bool bLift = false);
    GH::Building::FConstructionTool Construction;
    FReply SelectConstruction(EGHBuildRecipe Mode, GH::Building::EPart Kind);
    FReply SampleConstruction();
    void AimBatch(FVector Eye, FVector Aim, FGHBuildRequest* Start);
    void UpdateSection();
    GH::Building::FPlacementSequence Placements;
    int32 SubmitPlacement(const FGHBuildRequest& Request);
    static void ConfigureBuildTools(UWorld& World);
    void ClearBuildPreview();
    void AimBuilding(FVector Eye, FVector Aim, FVector2D Position);
    void AimWinch(FVector Eye, FVector Aim);
    void AimJoint(FVector Eye, FVector Aim);
    void AimReplacement(FVector Eye, FVector Aim);
    void AimMaterialSwap(FVector Eye, FVector Aim);
    void AimBlast(FVector Eye, FVector Aim);
    void AimPart(FVector Eye, FVector Aim);
    GH::Building::FBuildingView Buildings;
    TOptional<FGHBuildRequest> BuildPreview;
    TOptional<FGHBuildRequest> StrokeStart;
    FVector2D PreviewPoint = FVector2D::ZeroVector;
    GH::Building::EPart Part = GH::Building::EPart::Foundation;
    bool bBuilding = false;
    EGHBuildAction ActionMode = EGHBuildAction::Place;
    int32 WallDefinitionId = GH::Building::DefaultStoneWall;
    const FGHWallCatalog* WallOptions() const;
    int32 JointIndex = 0;
    int32 JointCount = 2;
    using FTerrainBrush = GH::Planet::FTerrainBrush;
    FTerrainBrush Brushes[2] = {GH::Planet::ETool::Dig, GH::Planet::ETool::Fill};
    bool bDrillHeld = false;
    double NextDrill = 0.;
    bool HasTerrainTool() const;
    GH::Planet::EBrushResult TraceTerrain(FVector& Eye, FVector Aim, const FTerrainBrush& Settings, FHitResult& Hit) const;
    void AimTerrain(FVector Eye, FVector Aim, FVector2D Position, FTerrainBrush Settings);
    struct FBrushTarget
    {
        FVector Eye, Aim, ImpactPoint;
        FVector2D Pointer;
        FTerrainBrush Brush;
        bool bTerrain;
        uint8 Material;
        int32 InventoryRevision;
        int32 TargetPiece = 0;
        int32 BuildVersion = 0;
        TWeakObjectPtr<AActor> MovingTarget = nullptr;
    };
    void ClearBrush();
    void UpdateBrushMaterial();
    void SubmitBrush();
    bool IsShooting() const;
    FVector2D PressPoint = FVector2D::ZeroVector;
    FText BrushHint;
    TOptional<FBrushTarget> BrushHit;
    TStrongObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    bool bCanBrush = false;
    FVector LastClick = FVector::ZeroVector;
    double ClickUntil = 0;
    void DrawTarget(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    void CloseScene();
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<AActor> PreviousView;
    TWeakObjectPtr<ACameraActor> Camera;
    TWeakObjectPtr<AGHHomeScene> Scene;
    TStrongObjectPtr<UMaterialInterface> TerrainMaterial;
    TWeakObjectPtr<AGHPlanetCharacter> Walker;
    GH::Planet::FExplorerSuit Suit;
    TSet<FKey> HeldKeys;
    FVector Heading = FVector::ForwardVector;
    FVector PreviousUp = FVector::UpVector;
    static constexpr double DefaultDistance = 400;
    static constexpr double DefaultElevation = -10;
    double Elevation = DefaultElevation;
    static constexpr double NearCameraCm = 850.;
    double CameraDistance = DefaultDistance;
    double CurrentDistance = DefaultDistance;
    bool bWalking = false;
    bool bCharacterFailed = false;
    bool bLandingFailed = false;
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain;
    FVector2D LastPoint = FVector2D::ZeroVector;
    double Yaw = -22;
    double Pitch = 17;
    double Altitude = 265;
    double Aspect = 1.6;
};
