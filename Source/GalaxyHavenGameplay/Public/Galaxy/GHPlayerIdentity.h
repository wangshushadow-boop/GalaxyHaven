#pragma once

#include "CoreMinimal.h"

class AActor;
class UNetConnection;
class APlayerController;

namespace GH::Players
{
    // 本机地址只限制开发凭据的使用范围。玩家编号必须由专服验证后给出。
    GALAXYHAVENGAMEPLAY_API bool IsLoopback(UNetConnection* Connection);
    // 成功回执或公共物品交接前先保存角色。写入失败时关闭会话，下一次从已提交状态恢复。
    GALAXYHAVENGAMEPLAY_API bool CommitCharacter(AActor* Owner);
    DECLARE_DELEGATE_RetVal_TwoParams(int32, FIdentify, const APlayerController&, const FString&);
    extern GALAXYHAVENGAMEPLAY_API FIdentify Identify;
}
