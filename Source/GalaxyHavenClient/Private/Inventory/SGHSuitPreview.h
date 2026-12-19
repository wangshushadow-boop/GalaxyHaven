#pragma once

#include "Widgets/SCompoundWidget.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/TextureRenderTarget2D.h"

class UGHInventoryComponent;
class UTextureRenderTarget2D;
class USceneCaptureComponent2D;

namespace GH::Pack
{
    class SSuitPreview : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SSuitPreview) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, TWeakObjectPtr<UGHInventoryComponent> Inventory);
        virtual ~SSuitPreview() override;
        virtual void Tick(const FGeometry&, double Now, float) override;
        virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
            int32, const FWidgetStyle&, bool) const override;
    private:
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TWeakObjectPtr<USceneCaptureComponent2D> Camera;
        TStrongObjectPtr<UTextureRenderTarget2D> Target;
        FSlateBrush Portrait;
        double LastFrame = 0;
        uint16 Worn = 0;
        uint8 Held = 0;
    };
}
