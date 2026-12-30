#include "Action/GHMotionCommands.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Action
{
    using A = EGHAction;

    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action)
    {
        // 仅首次提交播放手势。重放由请求层直接返回，不进入提交路径。
        auto& Hands = Player.Hands();
        if (const int32 Slot = Resource::CampSlot(Action); Slot != INDEX_NONE)
        {
            const bool bWood = Resource::CampSources[Slot].Item == Inventory::Wood;
            const FVector Point = Camp.GetActorTransform().TransformPosition(FVector(bWood ? -31. : 33., 0., 76.));
            Hands.ShowGesture(bWood ? EGHWorkGesture::Harvest : EGHWorkGesture::Mine, Point);
        }
        else if (Action == A::StartRecipe || Action == A::CraftRecipe || Action == A::StockCraft)
            Hands.ShowGesture(EGHWorkGesture::Operate);
        else if (Action == A::BuildMill) Hands.ShowGesture(EGHWorkGesture::Place);
        else if (Action == A::Collect) Hands.ShowGesture(EGHWorkGesture::Pickup);
    }
}
