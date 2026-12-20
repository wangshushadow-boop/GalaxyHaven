#pragma once

#include "Debug/GHDebug.h"

// 只在调参提交时复制本域数据。预测帧共享不可变快照，重放期间不再查询世界。
struct FGHMoveRules
{
    explicit FGHMoveRules(const UGHDebugTuning* Source = nullptr, float Override = 0.f);
    bool operator==(const FGHMoveRules&) const = default;
    int32 Revision = 0;
    float SprintOverride;
    float Sprint;
#define GH_PARAM(Id, ...) float Id;
#include "Debug/GHMoveParams.inl"
#undef GH_PARAM
};
