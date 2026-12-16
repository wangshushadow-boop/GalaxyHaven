# GalaxyHaven 开发约定

- 先阅读根目录 README 和目标模块代码。保持 Unreal Engine、GameTools 和当前项目为平级独立仓库。
- 具体游戏逻辑、引擎接入、网络与表现归本仓库。纯算法需要跨游戏复用时再提取到 GameTools，不复制依赖源码。
- 客户端负责输入、预测和表现。服务端复核权限与状态，再提交影响玩法的结果。共享规则放在 GalaxyHavenGameplay，遵守各 Target 的依赖边界。
- 修改 GameTools 依赖时先确认对应提交已推送，再更新 dependencies.yaml。不得自动重置已有的平级工作树。
- 提交前运行 python3 Tests/check_layout.py 和 ./Scripts/build.sh tools。修改 UE 模块时验证对应构建目标，缺少引擎时明确说明未验证项。不要提交编译缓存、引擎文件或密钥。
