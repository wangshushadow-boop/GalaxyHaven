#pragma once

#include "Action/GHActorIntent.h"
#include "Building/GHConstruction.h"

class UGHBlueprintComponent;
struct FGHStockPayment;

class AGHGalaxyGameState;
class AGHPlanetCharacter;
class UGHConstructionComponent;

// 只在当前专服请求内使用。通过公共校验后，各动作独立复算并提交。
class FGHBuildAuthority
{
public:
    static TOptional<GH::Building::EPlacement> Submit(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId);
    static GH::Building::EPlacement Decide(AGHPlanetCharacter& Player, const FGHBuildRequest& Request, int32& PieceId);
    static TOptional<FGHBuildReply> Handle(UGHConstructionComponent& Build, const FGHActionEpoch& Epoch,
        const FGHBuildRequest& Request, int32 Operation);

private:
    using EPlacement = GH::Building::EPlacement;
    FGHBuildAuthority(AGHPlanetCharacter& InPlayer, AGHGalaxyGameState& InState, const FGHBuildRequest& InRequest)
        : Player(InPlayer), State(InState), Request(InRequest), Builder(InPlayer) {}

    EPlacement StrikeJoint(int32& PieceId) const;
    EPlacement Blast(int32& PieceId) const;
    EPlacement EditBlock(int32& PieceId) const;
    EPlacement UseWinch(int32& PieceId) const;
    EPlacement Place(int32& PieceId, const UGHBlueprintComponent* Blueprint = nullptr) const;
    EPlacement CommitPlacement(GH::Building::FConstructionPlan& Plan, FGHStockPayment&& Payment, int32& PieceId) const;

    AGHPlanetCharacter& Player;
    AGHGalaxyGameState& State;
    const FGHBuildRequest& Request;
    const FGHActorIntent Builder;
};
