# Lume Desktop 社区 PR 整合构建套件

目标：在作者尚未合并 PR 的情况下，提前拿到"合并后"的可用安装包。

## 这个目录里已经有什么

| 路径 | 内容 |
|---|---|
| `patches/pr-*.diff` | 11 个开放 PR 的原始 diff（已从 GitHub 拉到本地） |
| `MERGE-ANALYSIS.md` / `merge-plan.json` | 基于真实 diff 的冲突预分析：改动文件、共同文件、双方起始 blob 不同的高风险对 |
| `scripts/merge-prs.sh` | 真正的合并脚本：按序 `git merge` PR 引用，冲突时自动尝试 3-way patch，再不行跳过并记录 |
| `scripts/analyze_prs.py` | 重新生成冲突分析 |
| `.github/workflows/build-integrated.yml` | 云端全流程：合并 PR → MSVC 编译 → 产出便携包 + `LumeSetup` 安装包 + Release |
| `scripts/ship.ps1` | 一键脚本：建 fork → 推送套件 → 触发云端构建 → 下载 exe 到 `out/` |
| `scripts/build-local.cmd` / `package-local.cmd` | 本机有工具链时的编译/打包命令 |
| `ref/` | 上游打包脚本副本，用于核对参数 |

## 为什么"合并"要这样绕

GitHub 把每个 PR 暴露为 `refs/pull/<N>/head`。**不需要作者合并**，任何 fork 都能直接 fetch 并 merge 这些引用，这就是"提前拿到合并态"的技术依据。上游没有 CI（workflow 数 = 0），89 个 fork 也没有发过 Release，所以没有现成的整合包可下载，必须自己编译。

## 实测结论：哪些 PR 能一起合

从 11 份 diff 解析出 **10 个共同改动文件、6 组高风险对**：

- PR 基线分三批：`340e278`（1.1.6）上的 #87 #84 #70 #59 #56 #55；`243917a`（1.1.4 之后）上的 #33 #32 #23 #22；`6ac2587`（1.1.4）上的 #7。老基线 PR 合到 1.1.6 时冲突概率高。
- **#87 已包含 #84 的全部提交** → 推荐列表跳过 #84。
- **#23 必须最先合**：GitHub `windows-2022` runner 的 MSVC 是 14.5x，官方构建用 14.44；#23 修的 `<experimental/coroutine>` → `STL1011` 硬错误会直接让 configure/编译失败。
- **#70 单独验证**：它删除 `LumeMusicHost.exe`/`LumeIconHost.exe`，改 `LumeSetup.iss`、`CMakeLists.txt`、`package-original-pages.ps1`，与 #23、#22、#7 都有共同文件，且会改变安装包结构。
- 默认组合：`23,87,59,56,55,33,32,22,7`。

详见 `MERGE-ANALYSIS.md`；真实 3-way 合并结果以 `merge-report.txt` 为准。

## 拿到安装包：一键路径（推荐）

本机没有 MSVC/CMake/Ninja/Inno Setup，且当前账号无管理员权限、没有 GitHub 凭据，所以**编译必须放到云端**（`windows-2022` runner 已具备 VS 2022 17.14、SDK 10.0.26100.0、CMake 3.31.6、Ninja 1.13.2、Inno Setup 6.7.1、Node）。

1. 安装并登录 GitHub CLI（只需一次）：
   ```
   winget install --id GitHub.cli
   gh auth login
   ```
2. 运行：
   ```
   powershell -ExecutionPolicy Bypass -File scripts\ship.ps1
   ```
   它会：创建/复用 fork → 把本套件推到 fork 的 main → 触发 `build-integrated.yml` → 等待完成 → 把产物下载到 `out/`。

3. 或者手动：fork 仓库 → 把本目录内容推到 fork 的 `main` → Actions 页选 `build-integrated-installer` → Run workflow（可改 `prs` 列表）→ 从 Artifacts / Release 下载 `LumeSetup-1.1.6.exe`。

产物有两份：
- `Lume-integrated-portable`：`build-artifacts/native-rebuild/release/` 全部二进制。**最稳的用法**：先装官方 1.1.6，再用这些文件覆盖安装目录，立即获得 PR 修复，绕开签名与稀疏包身份问题。
- `Lume-integrated-installer`：Inno Setup 打出的完整安装包（脚本内固定命名为 `LumeSetup-1.1.6.exe`）。

## 打包脚本的硬性要求（已写进 workflow）

从上游 `package-original-pages.ps1` 核对过：

- `LUME_ISCC` / `LUME_INNOUNP` 指向 Inno Setup 6 与 innounp；workflow 用 vswhere 定位 MSVC、自动探测 ISCC、`choco install innounp`。
- `mpv.exe` 与 `d3dcompiler_43.dll` **必须**在 `build-artifacts/native-rebuild/wallpaper-runtime/`，且 SHA-256 被脚本硬校验（`3BA74E88…` / `4B074A39…`）。仓库不含这两个文件 → workflow 从官方 1.1.6 安装包用 innounp 解出并复制到位。
- 在线音乐运行库需要 `node.exe` 恰好 **v24.15.0**（`build-folia-runtime.ps1` 会抛错），workflow 用 `setup-node` 精确安装；它会走 npm 联网安装锁文件依赖。
- 打包脚本要求干净 git 工作区，workflow 传 `-AllowDirtySource`。
- 参数：`-IncludeWallpaperValidationRuntime -WallpaperValidationOnly -VerificationMode Quick -OutputDirectory <dir>`。

## 本机自行编译（可选）

装齐 VS 2022 Build Tools（含 x86/x64 工具集与 C++ CMake）、Windows SDK 10.0.26100.0、CMake ≥3.25、Ninja、Inno Setup 6、innounp、Node 24.15.0 后：

```
git clone https://github.com/HloongDev/Lumedesktop.git lume-src
cd lume-src && bash ..\scripts\merge-prs.sh
scripts\build-local.cmd
scripts\package-local.cmd
```

注意 `merge-prs.sh` 假定 `origin` 是上游仓库（可直接 fetch `refs/pull/*/head`）。

## 风险与合规

- **AGPL-3.0 第 7 条**：分发修改版不得使用 "Lume" 名称、标志和图标，需改名换图标。自用不受影响。
- 自编译包**无代码签名**：SmartScreen 会告警；稀疏包身份/通知身份相关功能（见 issue #24）可能异常。
- 客户端连接的账号、壁纸目录、更新服务地址写死在源码里，仍指向作者服务端（issue #101 显示登录页服务已出现 503）。
- 源码快照与官网安装包发布不同步，同版本号也可能含后续修复。
- 本项目不提供担保；整合构建属个人使用，请勿公开分发带原商标的包。
