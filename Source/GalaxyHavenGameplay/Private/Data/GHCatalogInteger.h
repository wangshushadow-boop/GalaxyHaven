#pragma once

#include "Containers/UnrealString.h"

namespace GH::Data
{
    // 只读十进制数字。格式错误或超过上限不写入，低于下限仍保留解析值。
    inline bool ParseInteger(const FString& Text, int32 Minimum, int32 Maximum, int32& Out)
    {
        if (Text.IsEmpty()) return false;
        int64 Value = 0;
        for (TCHAR Digit : Text)
        {
            if (Digit < '0' || Digit > '9') return false;
            Value = Value * 10 + (Digit - '0');
            if (Value > Maximum) return false;
        }
        Out = int32(Value);
        return Value >= Minimum;
    }
}
