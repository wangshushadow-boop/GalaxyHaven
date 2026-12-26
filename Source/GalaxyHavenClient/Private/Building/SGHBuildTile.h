#pragma once

#include "Widgets/Input/SButton.h"

namespace GH::Building
{
    class SBuildTile final : public SButton
    {
    public:
        DECLARE_DELEGATE_RetVal_OneParam(FReply, FTilePress, const FPointerEvent&)

        SLATE_BEGIN_ARGS(SBuildTile) : _Selected(false) {}
            SLATE_ARGUMENT(FText, Label)
            SLATE_ARGUMENT(bool, Selected)
            SLATE_DEFAULT_SLOT(FArguments, Icon)
            SLATE_NAMED_SLOT(FArguments, Detail)
            SLATE_EVENT(FTilePress, OnPress)
            SLATE_EVENT(FOnClicked, OnClicked)
            SLATE_EVENT(FOnClicked, OnRightClick)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args);
        virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Mouse) override;

    private:
        FTilePress Pick;
        FOnClicked RightClick;
    };
}
