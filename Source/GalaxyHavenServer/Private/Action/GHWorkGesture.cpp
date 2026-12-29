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
        switch (Action)
        {
        case A::Harvest:
        case A::Mine:
        {
            const bool bWood = Action == A::Harvest;
            const FVector Point = Camp.GetActorTransform().TransformPosition(FVector(bWood ? -31. : 33., 0., 76.));
            Hands.ShowGesture(bWood ? EGHWorkGesture::Harvest : EGHWorkGesture::Mine, Point);
            break;
        }
        case A::StartRecipe:
        case A::CraftRecipe:
        case A::StockCraft:
            Hands.ShowGesture(EGHWorkGesture::Operate);
            break;
        case A::BuildMill:
            Hands.ShowGesture(EGHWorkGesture::Place);
            break;
        case A::Collect:
            Hands.ShowGesture(EGHWorkGesture::Pickup);
            break;
        default: break;
        }
    }
}
