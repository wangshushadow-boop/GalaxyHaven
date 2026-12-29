#pragma once

#include "CoreMinimal.h"

class UGHJourney;
class SWidget;

namespace GH::Camp
{
    struct FWorkPreview;
    TSharedRef<SWidget> WorkStatus(TWeakObjectPtr<UGHJourney> Journal, TSharedRef<FWorkPreview> Work);
    TSharedRef<SWidget> WorkControls(TWeakObjectPtr<UGHJourney> Journal, TSharedRef<FWorkPreview> Work);
}
