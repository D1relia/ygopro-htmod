# ygopro-htmod 项目规范

## 构建与验证方式
- 本项目在本地 Windows 环境编辑源码，依赖 **GitHub Actions 云编译（MSVC）**，本地没有完整 C++ 编译环境。
- **禁止**执行 `./ygopro-build.sh`，也不要维护 `.gitlab-ci.yml` 或添加 `moenext` 内网缓存前缀（这些均为上游残留配置）。
- 可以按需排查或修改 `.github/workflows/` 下的云编译配置。
- 修改涉及跨文件符号（如 `Game::ShowCardInfo`、`cntBuf`、类成员或结构体字段）时，动手前必须先全库检索头文件声明与引用，静态核对前置声明和类型完整定义，避免推送后触发云端 MSVC `C2027` 等编译错误。

## 云编译监控与排错（GitHub CLI）
- 推送代码到 GitHub 后，使用 `gh run list -L 3` 获取最新一次构建的 RUN_ID，然后运行 `gh run watch RUN_ID --exit-status` 等待云编译完成。
- 若云编译失败，运行 `gh run view RUN_ID --log-failed` 拉取失败日志；若输出过长，用 PowerShell 过滤核心报错（例如 `gh run view RUN_ID --log-failed | Select-String -Pattern "error C|error LNK|fatal error"`）定位具体的 MSVC 报错代码、文件路径与行号，修复并完成头文件核对后汇报给我。

## 上游同步与合并冲突规范
- 所有『解决合并冲突』的任务，使用 3-way diff 法判定争议点如何处理。
- 面对高争议改动，停下来询问我的意见，不要自行裁决。
- 注意识别上游以 squash 形式合并 PR 引发的假冲突/二次冲突，正确识别而非推翻已有改动重新合并。

## 双机开发与交接规范（家里 PC / 店里 PC）
- 本项目在多台 Windows 电脑间切换开发，**严禁**在脚本或命令中硬编码用户目录路径（两台机器用户名不同），一律使用仓库相对路径。
- 当我说**「收工」**时：
  1. 将本次已完成项、当前云编译状态、未解决的问题与下一步计划精简写入根目录的 `PROGRESS.md`（覆盖更新，保持简短）。
  2. 执行 `git status` 提醒我有哪些未提交或未推送的改动，方便我离开前全部推送到 GitHub。
- 当我说**「换机」**（或提示刚换了电脑）时：
  1. 先执行 `git status` 确认本地无未提交冲突，再执行 `git pull` 拉取最新代码。
  2. 读取 `PROGRESS.md` 与 `git log -n 5 --oneline`，向我简要汇报当前最新进度和待办事项，确认后再动手改代码。
- 若当前机器为浅克隆（`--depth 1`）且需要执行上游合并/3-way diff，先执行 `git fetch --unshallow` 补全历史后再操作。