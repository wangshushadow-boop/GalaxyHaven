#pragma once

class AGHPlanetCharacter;
class UGHJourney;
class UWorld;

namespace GH::Journey::Server
{
    // 只确认当前在线身份。生命、任务和工单资格由各自的业务规则判断。
    UGHJourney* FindOnlineSession(const AGHPlanetCharacter* Player, const UWorld* World);
    bool IsOnlineSession(const UGHJourney* Session, const UWorld* World);
}
