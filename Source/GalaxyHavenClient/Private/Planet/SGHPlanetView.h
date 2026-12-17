#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Async/Future.h"
#include "Planet/GHPlanetMesh.h"
#include "Planet/GHExplorerSuit.h"
#include "Building/GHBuildingView.h"

class ACameraActor;
class AGHPlanetCharacter;
class AGHFallenRock;
class APawn;
class APlayerController;
struct FGHChartPlanet;

class SGHPlanetView : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHPlanetView) : _AutoLand(false) {}
        SLATE_ARGUMENT(bool, AutoLand)
        SLATE_EVENT(FSimpleDelegate, OnReturn)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, APlayerController* Controller, const FGHChartPlanet& Home);
    virtual ~SGHPlanetView() override;
    // 地表视图只在左键拖动和环视时捕获鼠标。以 Slate 当前捕获为准。
    bool IsMouseLook() const { return bWalking && !bPressed && HasMouseCapture(); }
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
    virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
    virtual FReply OnKeyUp(const FGeometry&, const FKeyEvent&) override;
    virtual void OnFocusLost(const FFocusEvent&) override;
    virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
                          int32, const FWidgetStyle&, bool) const override;

private:
    friend class FGHHomeTest;
    friend class FGHBuildTest;
    friend class FGHArrivalTest;
    TSharedRef<SWidget> BuildHUD(const FGHChartPlanet& Home);
    void DrawInstruments(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool bAutoLand = false;
    FSimpleDelegate ReturnToChart;
    FReply LeaveHome();
    FReply MouseLook(bool bEnable);
    FVector2D AimPoint() const;
    void RotateView(FVector2D Delta);
    void UpdateCamera();
    FReply ToggleLanding();
    void FollowCharacter(double DeltaSeconds = 0);
    void ClearWalkInput();
    void AimBrush(FVector2D Position, bool bApply);
    FReply ToggleBuilding();
    void AimBuilding(FVector Eye, FVector Aim, bool bApply);
    GH::Building::FBuildingView Buildings;
    GH::Building::EPart Part = GH::Building::EPart::Foundation;
    bool bBuilding = false;
    bool bRemoving = false;
    int32 Turns = 0;
    GH::Planet::ETool Tool = GH::Planet::ETool::Dig;
    FVector2D PressPoint = FVector2D::ZeroVector;
    bool bDragging = false;
    bool bPressed = false;
    FText BrushHint;
    float PreviewRadius = 0;
    void CloseScene();
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<AActor> PreviousView;
    TWeakObjectPtr<ACameraActor> Camera;
    void InstallChunks(TArray<GH::Planet::FChunkMesh>&& Built);
    TArray<TWeakObjectPtr<AGHFallenRock>> Rocks;
    TMap<FIntVector, TWeakObjectPtr<UDynamicMeshComponent>> Chunks;
    TWeakObjectPtr<UMaterialInterface> TerrainMaterial;
    TWeakObjectPtr<APawn> PreviousPawn;
    TWeakObjectPtr<AGHPlanetCharacter> Walker;
    GH::Planet::FExplorerSuit Suit;
    TSet<FKey> HeldKeys;
    FVector Heading = FVector::ForwardVector;
    FVector PreviousUp = FVector::UpVector;
    static constexpr double DefaultDistance = 400;
    static constexpr double DefaultElevation = -10;
    double Elevation = DefaultElevation;
    double CameraDistance = DefaultDistance;
    double CurrentDistance = DefaultDistance;
    bool bWalking = false;
    bool bCharacterFailed = false;
    bool bLandingFailed = false;
    TSharedPtr<const GH::Planet::FHomeTerrain> Terrain;
    TFuture<TArray<GH::Planet::FChunkMesh>> Pending;
    FVector2D LastPoint = FVector2D::ZeroVector;
    double Yaw = -22;
    double Pitch = 17;
    double Altitude = 265;
    double Aspect = 1.6;
};
