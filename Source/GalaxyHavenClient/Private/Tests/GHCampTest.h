#pragma once

#include "Shared/GHAction.h"

class SWidget;
class UGHJourney;

namespace GH::Camp
{
    bool RejectsStaleClick(const TSharedRef<SWidget>& Root, FName Tag, const UGHJourney& Journal);
    // 商品、配方和设施允许同号，按钮必须同时匹配操作和定义编号。
    bool ClickDefinition(const TSharedRef<SWidget>& Root, EGHAction Command, int32 Id);
    bool ClickEquipment(const TSharedRef<SWidget>& Root, int32 Id);
    bool NextTradePage(const TSharedRef<SWidget>& Root);
    bool ClickQuest(const TSharedRef<SWidget>& Root, int32 Id);
    bool ClickSkill(const TSharedRef<SWidget>& Root, EGHAction Op, int32 Id);
    bool HasSkillButton(const TSharedRef<SWidget>& Root, EGHAction Op, int32 Id);
}
