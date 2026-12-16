<p align="right">
  <strong>简体中文</strong> · <a href="publish-to-community.md">English</a>
</p>

# 发布到 AI Passport 社区

本文说明如何把本项目的固件发布到 [AI Passport 社区](https://ai-passport.folotoy.cn)。本页是面向人的入口；它告诉 AI 助手从官方包安装发布 skill，并运行该工作流。

## 何时使用

当项目进入**发布**时使用——也就是**代码开发完毕、能够使用、可以交付**的时候。发布不是提交：提交是开发过程中保存进度，而发布只在开发完成、固件真正可用时才发生。本页讲发布决策；开发本身遵循开发与提交规则。

当开发者说"发布"或"发版"时，第一件事是决定**发到哪里**。不要默认其中一条。

- **发布到社区** —— 把固件发布到 [AI Passport 社区市场](https://ai-passport.folotoy.cn)。走下面的 publisher 工作流；发布后见[项目开发完成流程](project-completion.zh_CN.md)。
- **发布到 Git** —— 把开发完成的代码发布到版本仓库。逻辑：先**提交**完成后的代码，再为它**开 release 流程**。release 产物可由 **CI/CD 流水线生成（推荐）**，tag 触发 `.github/workflows/build-firmware.yml` 自动构建；也**可用开发者本地已构建的 `.bin` 文件**。遵循仓库提交与 PR 规则（`docs/contribution/commit-and-pr.md`）与 fork 工作流（`docs/fork-guide.md`）；自动构建与产物见 [`CI-build-and-release.md`](../ci/CI-build-and-release.zh_CN.md)。
- **还没到发布时机** —— 代码尚未开发完成、不能使用；继续开发，不发布。

该工作流由官方发布 skill 驱动。运行一次提示词，让助手从官方包安装 skill；仓库无需提交任何东西。

## 使用内置提示词

要运行发布工作流，把这段提示词交给你的 AI 助手：

```text
请安装 FoloToy AI Passport 发布助手：https://ai-passport.folotoy.cn/skills/folotoy-ai-passport-publisher.zip
然后分析当前项目并准备发布到 AI Passport 社区。请检查完整固件，从 README、文档和代码中整理中英文标题与简介，准备项目封面，并使用当前 GitHub、Gitee 或其他 HTTPS Git 仓库地址。如果尚未登录，请引导我在官网注册或登录并完成授权；正式上传前，先把全部内容展示给我确认。
```

skill 的 `SKILL.md` 定义了精确流程：检查项目、准备中英文标题与简介、解析 HTTPS Git 源码、准备并校验封面、经官方站点授权，然后在真正上传前展示每个字段并取得批准。

## 你需要提供给助手的东西

- **固件**：固定使用单个合并镜像 `build/FoloToy-AI-Passport-full.bin`，
  且必须通过 `./tools/validate.sh --firmware` 与[当前配置的固件布局](../engineering/firmware-layout.zh_CN.md)。
  不得用 `idf.py build` 生成的应用单镜像替代。
- **封面**：一张代表产品的 JPEG / PNG / WebP 图（≤ 10 MiB）。
- **源码**：固件仓库的公开 HTTPS Git 项目页——GitHub、Gitee、GitLab、Codeberg 或其它公开可达的 HTTPS Git 仓库页。fork 所有者从其 fork 的来源页发布，从 `git remote -v` 解析。

## 配套网页

有些玩法附带一个通过 Web Bluetooth 或 Web Serial 与设备通信的网页。发布流程里没有专门的字段，作者通常把网址写进玩法说明。发布前请检查：

- **托管。** 网页必须以 `text/html` 提供。可以用你 fork 上的 GitHub Pages：推送一个包含网页和 `.nojekyll` 文件的分支，再为该分支启用 Pages。`raw.githubusercontent.com` 和 jsDelivr 会把 `.html` 以 `text/plain` 加 `nosniff` 返回，浏览器只会显示源码；`raw.githack.com` 曾被报告无法访问。发布后用干净的浏览器打开网址，确认能正常显示。
- **在点击处理函数里直接打开选择器。** Chromium 只把一次点击的用户激活保留 5 秒，而 `requestDevice()` 和 `requestPort()` 都需要它。点击和调用之间不要放 `window.confirm()`、`alert()` 或耗时的 `await`；需要二次确认时，改用页面内的第二个按钮。
- **Windows 蓝牙配对。** 在实测的那台 Windows 11 上，网页无法发起 BLE 配对，失败的尝试还可能让系统配对服务数小时不可用。请提示用户先在系统蓝牙设置里配对，连接失败不要自动重试，并在桌面端提供 Web Serial（USB 线）通道。整片重新烧录后设备会丢失配对记录，用户需要先在系统设置里删除旧条目再重新配对。
- **固件更新与用户数据。** 从 `0x0` 写入合并镜像可能会重置 NVS，见[固件布局](../engineering/firmware-layout.zh_CN.md)。如果网页提供导出和导入，请提醒玩家在更新前先导出。

每条规则背后的实测、日志和原因见经验条目[网页联机：Web Bluetooth 与 Web Serial 双通道](../../reference/arthas276/web-companion-link-ble-serial.zh_CN.md)。

## 安全与边界

- 只上传到 `https://ai-passport.folotoy.cn`。发布与更新是外部变更。
- 未经作者确认的验证、起草与预览**不授权上传**。
- 助手绝不索取、接收或存储授权凭证。由创作者在官方站点注册或登录并批准显示的代码；助手不接触其密码。
- 不自动重试被拒的上传。先把服务端响应展示给创作者，查清原因再处理。
- 不得为了让社区提交通过而弱化、绕过或删除固件布局门禁；应修复镜像布局或打包流程。

## 助手如何安装该 skill

助手从提示词里的 URL 拉取官方包，并按其中 `SKILL.md` 描述的工作流执行。本仓库无需保留或提交该 skill；提示词每次都会复现官方安装源。

## 发布之后：归档到参考区

固件发布后，询问开发者是否把该应用归档到上游仓库的 [`docs/reference/`](../../reference/README.zh_CN.md)
应用档案。若同意，在相对仓库根目录的 `docs/reference/<username>/<app-name>/` 下生成该应用的 AI 功能总结（双语
`README.md` / `.zh_CN.md`）。档案为**纯文本**：封面图只记录文件名与格式作为发布元数据，
**不要**把封面图提交进 `docs/reference/`（约定见 [`docs/reference/README.md`](../../reference/README.zh_CN.md)），
并在该索引的中英文版本中登记应用。
也不要在这里存固件 `.bin`。用 `plays-archive` skill，它会向上游
`FoloToy/ai-passport` 开归档 PR。

这样发布后的应用能在上游仓库留存、便于后续查询。
