#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;
class SBox;
class SGHGalaxyCanvas;

class SGHGalaxyMap : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHGalaxyMap) {}
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, APlayerController* Controller);
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
    bool IsVisiting() const { return ChartPage.IsValid(); }

private:
    void UpdateDetails();
    FReply EnterHome();
    void VisitHome(bool bLand);
    void ReturnToChart();
    TSharedPtr<SWidget> ChartPage;
    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<SGHGalaxyCanvas> Canvas;
    TSharedPtr<SBox> Details;
};
