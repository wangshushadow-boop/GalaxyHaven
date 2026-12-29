#pragma once

#include "CoreMinimal.h"

class UNetConnection;
class APlayerController;

namespace GH::Players
{
    // 本机地址只限制开发凭据的使用范围。玩家编号必须由专服验证后给出。
    GALAXYHAVENGAMEPLAY_API bool IsLoopback(UNetConnection* Connection);
    DECLARE_DELEGATE_RetVal_TwoParams(int32, FIdentify, const APlayerController&, const FString&);
    extern GALAXYHAVENGAMEPLAY_API FIdentify Identify;
}
