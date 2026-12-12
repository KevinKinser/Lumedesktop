#!/usr/bin/env python3
"""Analyze the downloaded PR diffs and produce a merge-conflict report.

Reads patches/pr-<n>.diff, extracts touched files and the pre-image blob ids
from `index <old>..<new>` lines, then computes which PRs touch the same files.
This is a static prediction: a real 3-way git merge is still authoritative.
"""
from __future__ import annotations

import json
import re
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATCHES = ROOT / "patches"

TITLES = {
    87: "灵动岛卡顿/闪烁修复 + 卡片拖拽排序 + 三材质托盘弹窗",
    84: "灵动岛下拉跟手延迟、白块闪烁、玻璃同步跳变",
    70: "合并 LumeMusicHost 与 LumeIconHost 至 LumeShell 内进程",
    59: "seed per-user UI mirror，防止清理器抹掉界面",
    56: "Dock 忽略偏好文件里不认识的键",
    55: "Dock 重命名时把键盘焦点交给输入框",
    33: "非打包构建也能用无边框捕获（玻璃不再整片透明）",
    32: "玻璃不再显示已经不在屏幕上的窗口",
    23: "支持 MSVC 14.51 (VS 2026) 与非标准路径 VS",
    22: "帧预算、玻璃材质可见性、壁纸遮挡、灵动岛材质迁移",
    7: "修复 Dock 和启动台打开应用时工作目录错误",
}
# Base commit each PR was opened against (from GitHub API base.sha).
BASE = {
    87: "340e278", 84: "340e278", 70: "340e278", 59: "340e278",
    56: "340e278", 55: "340e278",
    33: "243917a", 32: "243917a", 23: "243917a", 22: "243917a",
    7: "6ac2587",
}

DIFF_RE = re.compile(r"^diff --git a/(.+?) b/(.+)$")
INDEX_RE = re.compile(r"^index ([0-9a-f]+)\.\.([0-9a-f]+)")


def parse(path: Path):
    files = []
    blobs = {}
    cur = None
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = DIFF_RE.match(line)
        if m:
            cur = m.group(2)
            files.append(cur)
            continue
        m = INDEX_RE.match(line)
        if m and cur:
            blobs[cur] = m.group(1)[:8]
    return files, blobs


def main():
    data = {}
    for path in sorted(PATCHES.glob("pr-*.diff")):
        n = int(path.stem.split("-")[1])
        files, blobs = parse(path)
        data[n] = {"files": files, "blobs": blobs, "base": BASE.get(n, "?"), "title": TITLES.get(n, "")}

    by_file = defaultdict(list)
    for n, d in data.items():
        for f in d["files"]:
            by_file[f].append(n)

    shared = {f: sorted(v) for f, v in by_file.items() if len(v) > 1}
    pairs = defaultdict(list)
    for f, prs in shared.items():
        for i, a in enumerate(prs):
            for b in prs[i + 1:]:
                pairs[(a, b)].append(f)
    # Disagreement on the pre-image blob = both sides changed the same file
    # starting from different revisions -> higher conflict probability.
    risky = {}
    for (a, b), files in pairs.items():
        diff_blob = [f for f in files if data[a]["blobs"].get(f) != data[b]["blobs"].get(f)]
        if diff_blob:
            risky[f"{a}-{b}"] = diff_blob

    lines = ["# PR 合并冲突预分析", "",
             f"分析对象：{len(data)} 个开放 PR 的 .diff，基线 main = 340e278（v1.1.6）。", "",
             "## 各 PR 概览", "",
             "| PR | 基线 | 改动文件数 | 标题 |", "|---|---|---|---|"]
    for n in sorted(data, reverse=True):
        d = data[n]
        lines.append(f"| #{n} | `{d['base']}` | {len(d['files'])} | {d['title']} |")
    lines += ["", "## 基线分组（决定冲突风险）", "",
              "- `340e278`（1.1.6，最新）：#87 #84 #70 #59 #56 #55 —— 可直接 merge 到 main。",
              "- `243917a`（1.1.4 之后的 showcase 提交）：#33 #32 #23 #22 —— 落后 main 1 个源码快照，3-way 合并时 main 侧已变，冲突概率高。",
              "- `6ac2587`（1.1.4）：#7 —— 落后最多。", "",
              "## 共同改动的文件（潜在冲突点）", ""]
    if shared:
        for f, prs in sorted(shared.items(), key=lambda kv: (-len(kv[1]), kv[0])):
            lines.append(f"- `{f}` — PR " + ", ".join(f"#{p}" for p in prs))
    else:
        lines.append("- 无重叠文件。")
    lines += ["", "## 双方起始 blob 不同的文件（最高冲突风险）", ""]
    if risky:
        for pair, files in sorted(risky.items()):
            lines.append(f"- PR #{pair.replace('-', ' / #')}：" + ", ".join(f"`{f}`" for f in files[:8]))
    else:
        lines.append("- 无。")
    lines += ["", "## 结论与推荐合并顺序", "",
              "1. #23 必须最先合 —— CI runner 的 MSVC 是 14.5x，官方是 14.44；#23 修的 `<experimental/coroutine>` STL1011 硬错误会直接阻断编译。",
              "2. #87 已包含 #84 的全部提交（作者明确说明），只合 #87，跳过 #84 避免重复/冲突。",
              "3. #70 删除 LumeMusicHost.exe / LumeIconHost.exe 并改 `LumeSetup.iss`、`BUILDING.md`、`LayerApps.cmake` 等，与 #23（也改 BUILDING.md）冲突，且会改变安装包结构；建议单独分支验证。",
              "4. 老基线的 #33 #32 #22 集中在材质/玻璃相关代码，与 #87 的灵动岛材质改动可能重叠，建议按需挑选而非全量合并。",
              "5. 推荐默认组合：`23,87,59,56,55,33,32,22,7`（跳过 84 与 70）；想要减进程效果再单独加 70。", ""]
    (ROOT / "MERGE-ANALYSIS.md").write_text("\n".join(lines), encoding="utf-8")
    (ROOT / "merge-plan.json").write_text(json.dumps({
        "base": "340e278", "recommended": [23, 87, 59, 56, 55, 33, 32, 22, 7],
        "optional": [70], "skip": [84],
        "shared_files": shared, "risky_pairs": risky,
        "pr_files": {str(k): v["files"] for k, v in data.items()},
    }, indent=2, ensure_ascii=False), encoding="utf-8")
    print("\n".join(lines[:12]))
    print(f"\nshared files: {len(shared)}, risky pairs: {len(risky)}")


if __name__ == "__main__":
    main()
