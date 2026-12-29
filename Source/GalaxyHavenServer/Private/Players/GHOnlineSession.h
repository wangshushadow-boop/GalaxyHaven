#pragma once

#include "CoreMinimal.h"

class AGHPlanetCharacter;
class APlayerController;
class UGHPlayerSession;
class UWorld;

namespace GH::Players
{
    int32 IdentifyPlayer(const APlayerController& Player, const FString& Ticket);
    // 只确认当前在线身份。生命、任务和工单资格由各自的业务规则判断。
    UGHPlayerSession* FindOnlineSession(const AGHPlanetCharacter* Player, const UWorld* World);
    bool IsOnlineSession(const UGHPlayerSession* Session, const UWorld* World);
}
