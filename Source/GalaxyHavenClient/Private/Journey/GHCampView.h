#pragma once
#include "Facility/GHHubStaff.h"

class APawn;
namespace GH::Camp
{
    void DrawStation(AGHFieldStation& Station, bool bOperationOnly);
    const FGHAttendant* Nearest(const APawn& Player, const AGHFieldStation& Station);
    FText Title(EGHHubService Service);
}
