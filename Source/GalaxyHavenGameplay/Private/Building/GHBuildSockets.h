#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building::Sockets
{
    // 确认指向的安装位之后才校验占用与承载，禁止候选失效时偷偷换位。
    int32 PlacementSlot(EPart Kind, FVector Local, int32 Turns, int32 PreferredSlot);
    bool RodSeat(const FPiece& Rod, const FPiece& Deck);
    EPlacement SnapRodDeck(TConstArrayView<FPiece> Pieces, const FPiece& Rod, FVector Hit, int32 PreferredLevel,
        FPiece& Deck, FText* Hint = nullptr);
    bool BridgeSeat(const FPiece& Post, const FPiece& Deck);
    bool SnapBridge(TConstArrayView<FPiece> Pieces, const FPiece& Start, FVector Hit, FPiece& Deck);
}
