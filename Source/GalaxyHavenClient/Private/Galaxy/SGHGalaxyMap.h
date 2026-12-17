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

private:
    void UpdateDetails();
    TWeakObjectPtr<APlayerController> Player;
    TSharedPtr<SGHGalaxyCanvas> Canvas;
    TSharedPtr<SBox> Details;
};
