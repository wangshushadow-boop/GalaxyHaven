#pragma once

#include "Interaction/GHInteraction.h"
#include "Shared/GHAction.h"

namespace GH::UI
{
    FText ResultText(EGHResult Result);
    FText ResultText(EGHResult Result, EGHAction Action);
    FText ResultText(GH::Interaction::EVerb Verb, EGHResult Result);
    FText MoveText(EGHResult Result);
}
