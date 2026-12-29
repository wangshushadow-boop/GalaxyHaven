#pragma once
#include "CoreMinimal.h"

// 键的序号只用于相同构建内传输。文件、控制台和外部工具使用稳定名称。
enum class EGHParam : uint16
{
#define GH_PARAM(Id, ...) Id,
#include "Debug/GHParams.inl"
#undef GH_PARAM
    FirstOffer,  // 按稳定键排序的配置项从这里接续编号。
    Invalid = 0xffff
};
