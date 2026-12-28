#pragma once

#include "CoreMinimal.h"

class AGHGroundItem;
class AGHPlanetCharacter;
enum class EGHShape : uint8;
namespace GH::Pack { enum class EEntry : uint8; }

namespace GH::Planet
{
    class FNearbyPickup
    {
    public:
        struct FCandidate
        {
            Pack::EEntry Item;
            int32 Count;
            uint8 StockMaterial;
            EGHShape StockShape;
        };

        void Update(const AGHPlanetCharacter& Pawn);
        TOptional<FCandidate> Candidate() const;
        void Request(AGHPlanetCharacter* Pawn, TFunctionRef<void()> CancelBowInput);

    private:
        AGHGroundItem* ValidTarget() const;
        TWeakObjectPtr<AGHGroundItem> Target;
        double NextScan = 0.;
    };
}
