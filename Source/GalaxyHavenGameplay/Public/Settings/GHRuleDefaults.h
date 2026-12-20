#pragma once

// UE 类默认对象和不依赖世界的快照从参数声明取编译期初值，构造时无需加载资产。
// 业务键故意不提供可转成数值的常量，必须经过运行时配置读取。
namespace GH::Defaults
{
    struct FFromTable {};
#define GH_CSV FFromTable{}
#define GH_PARAM(Id, Key, Label, Domain, Unit, Value, ...) inline constexpr auto Id = Value;
#include "Debug/GHParams.inl"
#undef GH_PARAM
#undef GH_CSV
}
