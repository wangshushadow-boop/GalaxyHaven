#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Camera/GHPortraitCamera.h"

class UGHInventoryComponent;

namespace GH::Pack
{
    class SSuitPreview : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SSuitPreview) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, TWeakObjectPtr<UGHInventoryComponent> Inventory);
        virtual void Tick(const FGeometry&, double Now, float) override;
        virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
            int32, const FWidgetStyle&, bool) const override;
    private:
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        FGHPortraitCamera Camera;
        FSlateBrush Portrait;
        double LastFrame = 0;
        uint16 Worn = 0;
        uint8 Held = 0;
    };
}
