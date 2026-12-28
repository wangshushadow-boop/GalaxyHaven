#include "Debug/GHBuildParams.inl"
GH_PARAM(BaseFov, TEXT("Camera.BaseFovDeg"), TEXT("地表视野"), TEXT("Camera"), TEXT("°"), 90, 45, 140, 1, false, TEXT("本机"))
GH_PARAM(AimFov, TEXT("Camera.AimOffsetDeg"), TEXT("瞄准视野缩减"), TEXT("Camera"), TEXT("°"), 24, 0, 60, 1, false, TEXT("本机"))
GH_PARAM(Sensitivity, TEXT("Camera.Sensitivity"), TEXT("环视灵敏度"), TEXT("Camera"), TEXT("倍"), 1, 0.05, 8, 0.05, false, TEXT("本机"))
GH_PARAM(AimSensitivity, TEXT("Camera.AimSensitivity"), TEXT("瞄准灵敏度"), TEXT("Camera"), TEXT("倍"), 0.48, 0.01, 4, 0.01, false, TEXT("本机"))
GH_PARAM(AimInterp, TEXT("Camera.AimInterp"), TEXT("瞄准过渡"), TEXT("Camera"), TEXT("/s"), 16, 1, 100, 1, false, TEXT("本机"))
GH_PARAM(Shoulder, TEXT("Camera.ShoulderCm"), TEXT("肩位"), TEXT("Camera"), TEXT("cm"), 50, -150, 150, 1, false, TEXT("本机"))
GH_PARAM(SnapEnter, TEXT("Building.SnapEnterCm"), TEXT("吸附进入"), TEXT("Placement"), TEXT("cm"), 10, 0, 50, 1, false, TEXT("下次选位"))
GH_PARAM(SnapExit, TEXT("Building.SnapExitCm"), TEXT("吸附退出"), TEXT("Placement"), TEXT("cm"), 15, 0, 75, 1, false, TEXT("下次选位"))
GH_PARAM(Power, TEXT("Combat.MultiHit.Power"), TEXT("双段威力"), TEXT("Combat"), TEXT("点"), 20, 1, 1000, 1, true, TEXT("下一招"))
GH_PARAM(Sprint, TEXT("Movement.SprintSpeedCmS"), TEXT("快跑速度"), TEXT("Movement"), TEXT("cm/s"), 700, 1, 4000, 10, false, TEXT("下一步"))
GH_PARAM(VerticalSensitivity, TEXT("Camera.VerticalScale"), TEXT("纵向灵敏度倍率"), TEXT("Camera"), TEXT("倍"), 1, 0.05, 6, 0.05, false, TEXT("本机"))
GH_PARAM(PitchLow, TEXT("Camera.PitchMinDeg"), TEXT("俯视下限"), TEXT("Camera"), TEXT("°"), -78, -89, 0, 1, false, TEXT("本机"))
GH_PARAM(PitchHigh, TEXT("Camera.PitchMaxDeg"), TEXT("仰视上限"), TEXT("Camera"), TEXT("°"), 70, 1, 89, 1, false, TEXT("本机"))
GH_PARAM(ZoomSpeed, TEXT("Camera.ZoomSpeed"), TEXT("远近跟随速度"), TEXT("Camera"), TEXT("/s"), 9, 0.1, 60, 0.5, false, TEXT("本机"))
GH_PARAM(ZoomRatio, TEXT("Camera.ZoomRatio"), TEXT("滚轮缩放比例"), TEXT("Camera"), TEXT("倍"), 0.82, 0.25, 0.99, 0.01, false, TEXT("本机"))
GH_PARAM(WorkLift, TEXT("Camera.WorkLiftCm"), TEXT("地形工具机位抬高"), TEXT("Camera"), TEXT("cm"), 100, 0, 240, 5, false, TEXT("本机"))
GH_PARAM(HudScale, TEXT("UI.SurfaceScale"), TEXT("地表界面缩放"), TEXT("Presentation"), TEXT("倍"), 1, 0.6, 1.5, 0.05, false, TEXT("本机"))
GH_PARAM(TravelBlend, TEXT("Animation.EvadeBlend"), TEXT("程序闪避混入占比"), TEXT("Presentation"), TEXT("比例"), 0.22, 0.01, 0.5, 0.01, false, TEXT("本机"))
GH_PARAM(StrikeReach, TEXT("Animation.StrikeReach"), TEXT("出拳姿态幅度"), TEXT("Presentation"), TEXT("倍"), 1, 0, 1.5, 0.05, false, TEXT("本机"))
GH_PARAM(FrameCap, TEXT("Performance.MaxFPS"), TEXT("帧率上限，零为不限"), TEXT("Network"), TEXT("FPS"), 0, 0, 500, 30, false, TEXT("本机"))
GH_PARAM(NetDelay, TEXT("Network.OutLagMs"), TEXT("本端发包延迟"), TEXT("Network"), TEXT("ms"), 0, 0, 500, 10, true, TEXT("本机"))
GH_PARAM(NetVariance, TEXT("Network.OutVarianceMs"), TEXT("本端发包延迟浮动"), TEXT("Network"), TEXT("ms"), 0, 0, 250, 5, true, TEXT("本机"))
GH_PARAM(NetLoss, TEXT("Network.OutLossPct"), TEXT("本端模拟丢包率"), TEXT("Network"), TEXT("%"), 0, 0, 30, 1, true, TEXT("本机"))
#include "Debug/GHMoveParams.inl"
#include "Debug/GHWorldParams.inl"
#include "Debug/GHCombatParams.inl"
#include "Debug/GHJourneyParams.inl"
#include "Debug/GHAnimationParams.inl"
#include "Debug/GHArcheryParams.inl"
#include "Debug/GHWildArcheryParams.inl"
#include "Debug/GHTrainingArcheryParams.inl"
#include "Debug/GHHitFeedbackParams.inl"
#include "Debug/GHFirearmParams.inl"
