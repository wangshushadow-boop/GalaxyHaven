#pragma once

#include "Action/GHActorIntent.h"
#include "Building/GHBuildRequest.h"

class AGHGalaxyGameState;
class AGHPlanetCharacter;

// 只在当前专服请求内使用。通过公共校验后，各动作独立复算并提交。
class FGHBuildAuthority
{
public:
    static GH::Building::EPlacement Decide(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId);

private:
    using EPlacement = GH::Building::EPlacement;
    FGHBuildAuthority(AGHPlanetCharacter& InPlayer, AGHGalaxyGameState& InState, const FGHBuildRequest& InRequest)
        : Player(InPlayer), State(InState), Request(InRequest), Builder(InPlayer) {}

    EPlacement StrikeJoint(int32& PieceId) const;
    EPlacement Blast(int32& PieceId) const;
    EPlacement Place(int32& PieceId) const;

    AGHPlanetCharacter& Player;
    AGHGalaxyGameState& State;
    const FGHBuildRequest& Request;
    const FGHActorIntent Builder;
};
