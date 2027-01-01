#pragma once

#include "CoreMinimal.h"
#include "Action/GHActorIntent.h"
#include "Widgets/SCompoundWidget.h"

struct FGHChartPlanet;
class APlayerController;
class SBox;
class SGHGalaxyCanvas;

class SGHGalaxyMap : public SCompoundWidget
{
public:
    DECLARE_DELEGATE_TwoParams(FOnVisit, const FGHChartPlanet&, bool);
    SLATE_BEGIN_ARGS(SGHGalaxyMap) {}
        SLATE_EVENT(FOnVisit, OnVisit)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, APlayerController* Controller);
    void SelectResidence();
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;

private:
    void UpdateDetails();
    TSharedRef<SWidget> HomeOptions(const FString& Id);
    TSharedRef<SWidget> PortOptions(const FString& Target);
    FGHActorIntent Viewer;
    int32 JournalRevision = -1;
    int32 InventoryRevision = -1;
    FReply EnterSelected();
    void VisitHome(bool bLand);
    FOnVisit OnVisit;
    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<SGHGalaxyCanvas> Canvas;
    TSharedPtr<SBox> Details;
};
