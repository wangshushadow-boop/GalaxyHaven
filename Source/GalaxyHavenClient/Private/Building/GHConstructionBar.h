#pragma once

#include "Building/GHBuildGesture.h"
#include "Input/Reply.h"

class SWidget;
class UGHPlayerSettings;

namespace GH::Building
{
    class SBuildSurface;
    TSharedRef<SWidget> AlignmentControls(FBuildAlignment& Alignment, bool bStock,
        TFunction<FReply(EAlignmentCommand)> Align, TFunction<void()> Update);
    TSharedRef<SWidget> AlignmentToolbar(FBuildAlignment& Alignment, const SBuildSurface* View,
        const UGHPlayerSettings* Preferences, TFunction<FText()> Item, TSharedRef<SWidget> Tools);
}
