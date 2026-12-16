<p align="right">
  <strong>简体中文</strong> · <a href="offline-cjk-subset-font-generation.md">English</a>
</p>

# 离线生成 CJK 子集字体

已提交进仓库的 LVGL 子集字体是生成产物，只在字符串清单变化时重新生成——对一个卡片式应用来说，就是卡库变化时。字形该怎么选、哪种位图格式能在 LVGL 9 下存活，已有别的条目覆盖：生成流程见[LVGL 中文显示：接入与排查](../../development/engineering/lvgl-chinese-fonts.zh_CN.md)，子集设计与格式陷阱见[LVGL 9 的中文位图字体子集](../shinku-chen/lvgl-cjk-font-subsets.zh_CN.md)。本条更窄：在一台只有 node 和 npm 缓存、没有 bun 的机器上，如何完全离线地把转换器（`lv_font_conv`）真正跑起来。

## 离线路径：npx --no-install

`npx --no-install lv_font_conv ...` 从本地 npm 缓存解析转换器，绝不碰网络。这个包只要曾经装过一次就够——不需要全局安装，不需要访问 registry，也不需要 bunx。

## 在 Windows 上从脚本里拉起它

生成器以子进程方式启动转换器，而在 Windows 上，想当然的调用都会失败：

- 直接 spawn `npx` 会失败（ENOENT，某些环境是 EINVAL）：npm 把 shim 装成 `.cmd` 文件，`CreateProcess` 不经 shell 无法启动 `.cmd` 文件。
- 加 `shell: true` 能启动了，但参数表会被弄坏——转换器的 `--symbols` 参数是一长串 CJK 字符，经过 shell 的引号与代码页处理可能被搅乱，生成的子集就不再匹配字符清单。

可行的做法是把 shell 排除在外，让 node 自己来拉起。在运行中的解释器旁边找 npm 自己的入口脚本（`node_modules/npm/bin/npx-cli.js`，相对 `process.execPath`），然后 spawn
`process.execPath npx-cli.js --no-install lv_font_conv ...`。POSIX 的包管理器安装方式在 node 旁边没有 npx-cli.js，此时回退到裸 `npx`——仍然不经 shell。

还剩一个 Windows 特有的坑，靠守卫而不是修复：npm 的 npx 自己仍会经 cmd.exe 启动转换器二进制，CJK 参数有一段不在你手里。下面这步自检就是抓住被搅乱子集的手段——在 Windows 上不要跳过。

## 输出路径卫生

给转换器传相对输出路径（形如 `-o main/cheer_font.c`），并以仓库根为工作目录运行：生成的头文件里就不会带绝对检出路径，提交进仓库的文件在不同检出之间保持字节一致。

## 自检必须真正验证覆盖

「转换器打印的字符数对」不是证据。真正要紧的是生成字体的 cmap 覆盖了内置字符串字面量里的每个字符，所以生成器的最后一步是跑仓库自己的门禁（`tools/check_glyphs.py`，与静态构建门禁同一调用方式），并以其退出码判定成败。这样生成与验证就不会漂移。同时记住门禁的局限——它查的是所有内置字体的并集，因此界面框架字符串仍需要按文件的 ASCII 规则来兜底（见[LVGL 的 CJK 断行与标签像素预算](lvgl-cjk-text-layout-and-label-budgets.zh_CN.md)）。

## 只在清单变化时重新生成

子集由卡库派生，卡库是字符集的唯一事实来源；生成器直接解析它。卡库没变时，生成文件和其他已提交源码一视同仁——心血来潮就重新生成，只会让干净的源码树无缘无故地和 CI 不一致。
