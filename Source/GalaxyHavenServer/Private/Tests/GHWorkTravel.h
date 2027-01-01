#pragma once

class AGHFieldStation;
class AGHPlanetCharacter;
class FAutomationTestBase;

namespace GH::WorkTests
{
    bool CheckTravel(FAutomationTestBase& Test, AGHFieldStation& Camp, AGHPlanetCharacter& Owner);
}
