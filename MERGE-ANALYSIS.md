# PR 合并冲突预分析

分析对象：11 个开放 PR 的 .diff，基线 main = 340e278（v1.1.6）。

## 各 PR 概览

| PR | 基线 | 改动文件数 | 标题 |
|---|---|---|---|
| #87 | `340e278` | 21 | 灵动岛卡顿/闪烁修复 + 卡片拖拽排序 + 三材质托盘弹窗 |
| #84 | `340e278` | 4 | 灵动岛下拉跟手延迟、白块闪烁、玻璃同步跳变 |
| #70 | `340e278` | 31 | 合并 LumeMusicHost 与 LumeIconHost 至 LumeShell 内进程 |
| #59 | `340e278` | 4 | seed per-user UI mirror，防止清理器抹掉界面 |
| #56 | `340e278` | 2 | Dock 忽略偏好文件里不认识的键 |
| #55 | `340e278` | 1 | Dock 重命名时把键盘焦点交给输入框 |
| #33 | `243917a` | 3 | 非打包构建也能用无边框捕获（玻璃不再整片透明） |
| #32 | `243917a` | 2 | 玻璃不再显示已经不在屏幕上的窗口 |
| #23 | `243917a` | 2 | 支持 MSVC 14.51 (VS 2026) 与非标准路径 VS |
| #22 | `243917a` | 15 | 帧预算、玻璃材质可见性、壁纸遮挡、灵动岛材质迁移 |
| #7 | `6ac2587` | 2 | 修复 Dock 和启动台打开应用时工作目录错误 |

## 基线分组（决定冲突风险）

- `340e278`（1.1.6，最新）：#87 #84 #70 #59 #56 #55 —— 可直接 merge 到 main。
- `243917a`（1.1.4 之后的 showcase 提交）：#33 #32 #23 #22 —— 落后 main 1 个源码快照，3-way 合并时 main 侧已变，冲突概率高。
- `6ac2587`（1.1.4）：#7 —— 落后最多。

## 共同改动的文件（潜在冲突点）

- `native-rebuild/platform/windows/material/material_engine.cpp` — PR #22, #84, #87
- `native-rebuild/CMakeLists.txt` — PR #23, #70
- `native-rebuild/apps/shell/dynamic_island_session.cpp` — PR #22, #87
- `native-rebuild/platform/windows/dock/launchpad_window.cpp` — PR #22, #55
- `native-rebuild/platform/windows/dynamic_island/island_window.cpp` — PR #84, #87
- `native-rebuild/platform/windows/lume_window_ids.h` — PR #84, #87
- `native-rebuild/platform/windows/minimize_animation/build-minimize-hosts.ps1` — PR #22, #23
- `native-rebuild/tests/scripts/package-original-pages.ps1` — PR #22, #70
- `native-rebuild/tests/unit/dynamic_island_test.cpp` — PR #84, #87
- `native-rebuild/tests/unit/organizer_icon_host_test.cpp` — PR #7, #70

## 双方起始 blob 不同的文件（最高冲突风险）

- PR #22 / #55：`native-rebuild/platform/windows/dock/launchpad_window.cpp`
- PR #22 / #70：`native-rebuild/tests/scripts/package-original-pages.ps1`
- PR #22 / #84：`native-rebuild/platform/windows/material/material_engine.cpp`
- PR #22 / #87：`native-rebuild/apps/shell/dynamic_island_session.cpp`, `native-rebuild/platform/windows/material/material_engine.cpp`
- PR #23 / #70：`native-rebuild/CMakeLists.txt`
- PR #7 / #70：`native-rebuild/tests/unit/organizer_icon_host_test.cpp`

## 结论与推荐合并顺序

1. #23 必须最先合 —— CI runner 的 MSVC 是 14.5x，官方是 14.44；#23 修的 `<experimental/coroutine>` STL1011 硬错误会直接阻断编译。
2. #87 已包含 #84 的全部提交（作者明确说明），只合 #87，跳过 #84 避免重复/冲突。
3. #70 删除 LumeMusicHost.exe / LumeIconHost.exe 并改 `LumeSetup.iss`、`BUILDING.md`、`LayerApps.cmake` 等，与 #23（也改 BUILDING.md）冲突，且会改变安装包结构；建议单独分支验证。
4. 老基线的 #33 #32 #22 集中在材质/玻璃相关代码，与 #87 的灵动岛材质改动可能重叠，建议按需挑选而非全量合并。
5. 推荐默认组合：`23,87,59,56,55,33,32,22,7`（跳过 84 与 70）；想要减进程效果再单独加 70。
