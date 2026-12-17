<p align="right">
  <strong>简体中文</strong> · <a href="README.md">English</a>
</p>

# 参考（Reference）

本目录存放 AI Passport 开发中**不构成硬性要求**的参考资料：可复用的开发经验与已归档的应用档案。开发新东西时参考它们，而不是把它们当作强制规则。参考资料按贡献者的 GitHub 用户名组织：每个相对仓库根目录的 `docs/reference/<username>/` 目录下，经验条目以平铺文件存放，应用档案以子目录存放。

工程规则本身位于 [`../development/`](../development/README.zh_CN.md)；协作规范位于 [`../contribution/`](../contribution/README.zh_CN.md)。

## 贡献者

### Shinku-Chen

**经验条目：**

- [ESP32-C3 上音频压缩方式的权衡](shinku-chen/audio-compression-trade-offs.zh_CN.md) — 在有限 Flash 上如何为语音播放应用选编解码（IMA-ADPCM vs Opus vs MP3），含实测容量与解码器成本。
- [发布后收尾：AI Passport 发布流程的衔接](shinku-chen/post-release-follow-up.zh_CN.md) — 确认发布目的地、发布时包含数据分区、以及发布后收尾各轨道的同意门槛。
- [ESP32-C3（无 PSRAM）上的显示刷新与深睡](shinku-chen/display-refresh-and-deep-sleep.zh_CN.md) — 直接刷新单个图片矩形、RTC GPIO 深睡唤醒，以及 LVGL 对象类型误用的崩溃特征。
- [深睡前关闭板载外设](shinku-chen/deep-sleep-peripheral-power-off.zh_CN.md) — 寄存器校验关闭、共享总线顺序、终端 GPIO 状态、LCD deep-sleep hold、`esp_codec_dev_close()` 打开状态陷阱及剩余硬件负载。
- [常连 BLE 链路下的空闲省电](shinku-chen/ble-active-idle-power.zh_CN.md) — 链路在用时只降频不开系统浅睡、只把真正的流量算作活动、空闲时挂起 codec 并在活动时唤醒，以及用设备自己报的帧计数对账。
- [横屏旋转与深睡按键唤醒](shinku-chen/landscape-rotation-and-deep-sleep-key-wake.zh_CN.md) — 通过 LVGL 把竖屏面板转成 320 × 240 横屏、圆角遮罩为何必须跟随逻辑分辨率，以及被 ADC 占用的引脚如何让低电平深睡唤醒在入睡瞬间就成立。
- [空闲省电分档与唤醒守卫](shinku-chen/idle-power-stages-and-wake-guards.zh_CN.md) — 深睡启动期间一直按着的键为何被判成长按、以及跟随便手的守卫如何解决；自动 light sleep 为何会拉长基于 `skip_unhandled_events` 定时器的倒计时；以及协议持续重试时停射频的真实代价。
- [设备端对弈 AI 的墙钟预算](shinku-chen/on-device-game-ai-wall-clock-budget.zh_CN.md) — 为什么节点数上限在这块板上会跑偏（约每秒 1.5 万节点）、用时间预算迭代加深、让出 CPU 避免饿死空闲任务，以及用失误率表达难度。
- [静态缓冲按面板算，并验证已发布的产物](shinku-chen/release-artifact-verification.zh_CN.md) — 一处 51KB 缓冲错误导致空闲堆只剩 8KB、读已发布合并镜像的启动日志，以及替换刚发布的版本而不是另发后续版本。
- [无 PSRAM 的 AI Passport 双机 BLE 联机](shinku-chen/two-device-ble-link.zh_CN.md) — 用地址大小做对等发现、把角色选择从界面里去掉；无 PSRAM 上联机的实测堆开销及其与静态截图缓冲的冲突；两个只在真机暴露的 NimBLE GATT 陷阱（缺 `access_cb`、订阅成功后的 `EDONE`）；NVS 与射频校准；回合制对战的停等可靠层。
- [打包素材的名字是打包器与固件之间的契约](shinku-chen/asset-pack-name-contract.zh_CN.md) — 查不到的名字是静默黑屏、占位包为何掩盖了不一致、把打包器声明与固件查询字面量对比的宿主测试，以及分区预算。
- [烧写合并镜像对已存数据做了什么](shinku-chen/merged-image-flashing-and-stored-data.zh_CN.md) — 合并镜像在 NVS 区间是 `0xFF`，却并不能可靠地清空它；以及如何有意地保留或清空数据。
- [LVGL 9 的中文位图字体子集](shinku-chen/lvgl-cjk-font-subsets.zh_CN.md) — 为固定屏幕定制中文字集：LVGL 的 cmap 查找语义、PLAIN 4bpp 打包、为何 `lv_font_conv` 在当前 Node.js 下写出坏位图、U+3000 这类空白字形，以及把生成的 C 文件逐像素自校验。
- [把视觉小说打包成一块内存映射的数据块](shinku-chen/packed-visual-novel-data.zh_CN.md) — 从 Flash 直接读的一块小端数据、打包期剥离剧本引擎指令、背景预裁与 1bpp 遮罩立绘，以及可追溯的来源信息。
- [验证移植视觉小说的剧情图](shinku-chen/visual-novel-story-graph-verification.zh_CN.md) — 证明每一章每一幕可达、枚举选项组合证明每个结局可达，以及压在图上的交互规则（快进在选项处停下；跳过章节停在未遇到的选项上）。
- [AI Passport 上三按键的阅读器交互](shinku-chen/three-key-reader-interaction.zh_CN.md) — 按键驱动会把快速连按合并成双击、按住重复需要长按阈值加松开事件、列表要在两端夹紧而不是绕圈。
- [LVGL 字符格式陷阱与缺字门禁](shinku-chen/lvgl-font-format-and-glyph-coverage.zh_CN.md) — LVGL 9.6 上的 `FORMAT0_FULL` 崩溃、任意 CJK 子集改用 TINY 与 SPARSE_TINY、对产出字体做逐像素回读，以及对应用字符串做静态覆盖检查。
- [无 PSRAM 的整屏合成](shinku-chen/lossless-sprite-compositing-without-psram.zh_CN.md) — 背景 JPEG 直接解码进画布，立绘与叠加用 RGB565 加 4bpp alpha 遮罩并按包围盒裁剪；含实测资源包构成与合成成本。
- [三键输入语义：只有单击与长按算用户意图](shinku-chen/three-key-input-event-semantics.zh_CN.md) — 长按开关为何被自己的抬起事件关掉、按键时序常量、共享定时器任务里的回调纪律，以及空闲计时中「活动」与「等待」的区分。
- [无人值守的自动推进：从文字结束开始计时](shinku-chen/hands-off-auto-advance-modes.zh_CN.md) — 打字机结束后固定停 700ms、跨章节过场不中断、遇到决策点停下，以及把该模式算作活动以保证屏幕常亮。
- [从 LVGL 刷屏路径抓真机画面](shinku-chen/lvgl-flush-path-frame-capture.zh_CN.md) — 复用画面区画布当帧缓冲、为什么 `lv_snapshot` 会抹掉画布式界面、整段传输为何要持 LVGL 锁、一次整屏重画对调试任务栈的要求，以及钩在哪里才能拿到 LVGL 原生字节序。
- [资源包字段漂移：要让它响亮地失败](shinku-chen/asset-pack-field-drift.zh_CN.md) — 打包器写、解析器从不读的立绘归属字段；为什么计数阈值照样通过；以及三个能抓住它的习惯（断言分布、同一条记录两侧各 dump 一次、让生产侧也断言不变量）。
- ["立绘跟随说话人"这条规则要花多少](shinku-chen/speaker-driven-sprite-cost.zh_CN.md) — 11777 个对白步里 3444 步会画立绘、全剧本 5837 次整屏重合成、为什么 84KB 干净底缓存在无 PSRAM 下放不下，以及值得依次尝试的旋钮。
- [LVGL 内存池按最坏一屏配，并用门禁证明 CJK 字形覆盖](shinku-chen/lvgl-pool-and-glyph-coverage.zh_CN.md) — 池子按最坏一屏而非均值配（24KB 会把界面弄花、56KB 可用）、LVGL 9 改过的池键名，以及为什么数据生成的 CJK 子集需要一道同时扫源码的门禁。
- [在无多余帧缓冲的板子上实现 `FAP_SCREENSHOT_V1`](shinku-chen/fap-screenshot-without-frame-buffer.zh_CN.md) — 社区 publisher 的串口协议在无 PSRAM 板子上的做法：复用画面区画布分两段抓、省下额外的 150KB 帧缓冲；驱动快路径把整帧从 56 秒压到 1.7 秒；短写丢 2048 字节块、日志字节混入负载，以及 USB-Serial-JTAG 驱动该装在哪。
- [行距按字体度量算而非生成字号算](shinku-chen/cjk-line-pitch-from-font-metrics.zh_CN.md) — 为什么生成的 16px 中日韩子集报告 20px 行高、抄来的「字号减 16」如何把五行正文溢出文本框，以及把分页版面与标签盒子绑在一起的静态断言。
- [移植剧本进入阅读器之前先清洗](shinku-chen/ported-script-text-cleanup.zh_CN.md) — 人工编辑过的数据集里混着内联排版指令与译者备注，在打包器里只删非对白内容、不动正文的规则，以及保住正常标点的回归用例。
- [共用解块缓冲只能有一个所有者](shinku-chen/shared-block-buffer-caches.zh_CN.md) — 一块共用解块缓冲上"每路各自记缓存"会让第二页起解到另一路的数据；为什么单帧截图看不见它；以及能看见它的连续性验证。
- [源工程是"线性页表"的作品怎么移植](shinku-chen/linear-page-table-ports.zh_CN.md) — 把 JavaScript 分支配置编译成经穷举校核的数据表、页表与正文按块流打包、章节表按页号排序，以及发布前要跑的"重复块死循环"与"路线可达性"检查。

- [在无 PSRAM 的板子上打视觉小说剧本包](shinku-chen/vn-script-pack-budget-and-failure-modes.zh_CN.md) — 5.06 MB 剧本压到 1.45 MB、块大小为什么由「最大连续空闲块 7.7 KB」而不是空闲堆决定，以及三个互不相关的缺陷为什么都表现为「一进阅读就全剧终」，还有让它们现形的启动自检。
- [让手机做网络、设备只做 BLE 语音上行](shinku-chen/ble-voice-uplink-and-pairing.zh_CN.md) — 让设备保持纯 BLE 外设，从而把凭据与 Wi-Fi 配网都挡在板外：NUS 帧 + magic 重同步、LE Secure Connections 与 6 位配对码、无 PSRAM 上约 3 KB/s 的 Opus 上行、音频限流，以及由按下事件驱动的屏幕反馈加兜底超时。
- [换了新工具链，固件就起不来了](shinku-chen/iram-dram-alias-and-toolchain-pitfall.zh_CN.md) —— ESP32-C3 上 IRAM 代码与 DRAM 数据共用同一片 SRAM：16 字节的源码改动加一个新版编译器就能吃掉 4 KB 堆（`\.dram0\.dummy` 是 IRAM 镜像的影子），以及刷机前该对比的三个数字。
- [ADC 阶梯键盘会把长按读成另一个键](shinku-chen/adc-ladder-keypad-long-press-misread.zh_CN.md) — 三个键共用一个 ADC 引脚靠电压窗口区分；按住的键触点短暂失联时电压会扫过别的键的窗口、把它报成一次单击；修掉它的键位锁，以及把每个事件当时的 ADC 毫伏值记下来的按键黑匣子。
- [无 PSRAM 把视觉小说装进 8 MB](shinku-chen/packing-a-visual-novel-into-8mb-no-psram.zh_CN.md) — 在最大连续空闲块只有 7.7 KB 的前提下塞进 5.26 MB 图片包与 1.43 MB 剧本包：ROM inflate 为何不可用、3 KB 块上限及其压缩率代价、按设备原生几何打包，以及两次由固定上限导致的静默失败。

- [Galgame 阅读器移植经验](shinku-chen/galgame-port-lessons.zh_CN.md) —— 十二部视觉小说共用的阅读器需求、打包与分带渲染能力、只在真机上才暴露的十二个缺陷（LVGL 9 标签换行模式、tjpgd 的 BGR 输出、`lv_image_set_src` 重置对象尺寸、带高之和超过屏幕导致 root 滚动条、每带独立缓冲、栈大小与吞点击的坑），以及发版前的验收清单。
- [新一代 Galgame 批量移植经验](shinku-chen/newer-galgame-port-lessons.zh_CN.md) — 八部 2026 移植共用的规则：固定手环源、短按立即推进的按键语义、试读隔离、分带显示预算、永久进度分离、OP 降帧与源剧情图对账。
- [AI Passport 网络音频流与内存预算](shinku-chen/network-audio-streaming.zh_CN.md) — 无 PSRAM 的 ESP32-C3 上从 HTTP 流到 ES8311 的有界播放链路：流式解码、I2S DMA 大小、真正会触发崩溃的 JSON/TLS 内存峰值，以及如何判断是哪一类预算先耗尽。
- [AI Passport SoftAP 配网、DHCP 与强制门户](shinku-chen/softap-provisioning.zh_CN.md) — 带 DHCP、强制门户探测与有界 HTTP 表单的配网热点：启动 Wi-Fi 前要释放哪些资源、如何限制每一段请求长度，以及应先检查的故障特征。
**应用档案：**

- [音效钥匙扣](shinku-chen/voice-keychain/README.zh_CN.md) — 把 AI Passport 变成口袋音频播放器的音效钥匙扣。
- [今天吃啥](shinku-chen/eat-what/README.zh_CN.md) — 按键驱动的食物轮盘，把 AI Passport 变成「今天吃什么」小转盘。
- [四子棋](shinku-chen/connect-four/README.zh_CN.md) — 横屏 10 列 × 7 行的四子连珠游戏，带三档电脑难度、双人模式、合成音效与空闲自动深睡。
- [飞鸟会长不肯认输](shinku-chen/asunabi/README.zh_CN.md) — 竖屏视觉小说阅读器，承载完整的 30 章故事（原作是小米手环快应用），带六个存档位、选章与自动阅读。
- [沙耶之歌](shinku-chen/saya-no-uta/README.zh_CN.md) — 横屏视觉小说阅读器：44 章、4,078 段对白、3 个结局，全程离线，三个按键读完。
- [亚托莉阅读器](shinku-chen/atri-reader/README.zh_CN.md) — 把完整《亚托莉 -My Dear Moments-》剧情装进 AI Passport 的竖屏视觉小说阅读器：34 章、1,069 幕、12,188 句对白、立绘跟说话人、三个结局，全程离线。
- [星空列车与白的旅行](shinku-chen/starry-sky-railroad/README.zh_CN.md) — 把 39 章的同人移植剧本离线装进机身的竖屏视觉小说阅读器，立绘跟随说话人、每次换场景自动存档。
- [千恋＊万花](shinku-chen/senren-banka/README.zh_CN.md) — 竖屏视觉小说阅读器，把整部剧情连通背景、立绘与事件插图装进设备，支持自动阅读、快进、跳过章节与多档存档。
- [魔女的夜宴](shinku-chen/sanoba-witch/README.zh_CN.md) — 101 章、五条线五个结局、全部装进 Flash 的竖屏视觉小说阅读器。
- [随身 AI 对讲机](shinku-chen/intercom/README.zh_CN.md) — 挂在手机上的 AI 对讲机：按住 OK 说话，配套安卓应用把话交给自己的 AI 助理，回答回到设备屏与手机；设备本身不联网，只有三个键。
- [anemoi](shinku-chen/port-anemoi/README.zh_CN.md) — 《anemoi》共通篇的横屏阅读器：覆盖 71/264 场景，身体与表情两层立绘、30 个手动存档加自动档。
- [命运石之门](shinku-chen/port-steins/README.zh_CN.md) — 把《命运石之门》完整剧本、背景、立绘与事件 CG 离线装进机身的横屏阅读器。
- [命运石之门0](shinku-chen/port-steins0/README.zh_CN.md) — 《命运石之门0》横屏阅读器：104 个章节入口、6 个结局、34 字节带版本解锁 blob。
- [CLANNAD](shinku-chen/port-clannad/README.zh_CN.md) — 212 场景 / 195 章的《CLANNAD》横屏阅读器，立绘跟随说话人、对话框贴底。
- [Summer Pockets REFLECTION BLUE](shinku-chen/port-summer/README.zh_CN.md) — 422 场景、81,040 句正文的《Summer Pockets REFLECTION BLUE》横屏阅读器，14 条路线、136 组 CG。
- [魔法少女的魔女审判](shinku-chen/port-manosaba/README.zh_CN.md) — 包内是源引擎指令的《魔法少女的魔女审判》横屏阅读器：C 虚拟机执行 90,243 条指令。
- [PARQUET](shinku-chen/port-parquet/README.zh_CN.md) — 用双带画布渲染的《PARQUET》横屏阅读器，带章节自动续播与按内容去重的立绘。
- [男娘恋爱物语](shinku-chen/port-nianniang/README.zh_CN.md) — 《男娘恋爱物语》竖屏 240×320 阅读器：13 场景、4 结局、四条独立渲染分带。
- [想成为Galgame领域大神！！！](shinku-chen/port-galgod/README.zh_CN.md) — 自带阅读层的《想成为Galgame领域大神！！！》横屏阅读器：条带画布 pivot 修正、按内容去重立绘。
- [eden*](shinku-chen/port-eden/README.zh_CN.md) — 《eden\*》横屏阅读器：真机没有大块连续堆，所以用单图缩放铺满而不是分带。
- [星之终途](shinku-chen/port-stella/README.zh_CN.md) — 21 章的《星之终途》横屏阅读器，本批分区最紧（99.20%）。
- [纸上的魔法使](shinku-chen/port-paper/README.zh_CN.md) — 《纸上的魔法使》横屏阅读器：修正 BGR→RGB565 换序，CG 铺满比按画布高度运行时计算。
- [天使☆騒々 RE-BOOT!](shinku-chen/tsxx-reboot/README.zh_CN.md) — 竖屏阅读器：61,436 页剧本、六条女主线、十五个结局，由原作的数据驱动分支系统驱动。
- [死馆](shinku-chen/shinuyakata/README.zh_CN.md) — 无声竖屏阅读器：198 个运行页、17,409 条文本记录、56 组 CG；保留源中未解析节点，不虚构内容。
- [星光咖啡馆与死神之蝶](shinku-chen/cafestella/README.zh_CN.md) — 横屏阅读器：923 个剧情节点、七个结局、五个后日谈，保留完整音频与 OP 视频，画面用三条 224×42 条带绘制。
- [爱上火车·二六线](shinku-chen/maitetsu/README.zh_CN.md) — 横屏阅读器：二六线四章、35 张 CG、鉴赏室试读不授予永久结局，并保留完整 283.88 秒标题曲。
- [9-nine- 九次九日九重色](shinku-chen/nine-kokoiro/README.zh_CN.md) — 横屏阅读器：17 章、两个二周目结局、30 个手动存档位，并把永久进度放在独立记录中。
- [9-nine- 天色天歌天籁音](shinku-chen/nine-sorairo/README.zh_CN.md) — 横屏阅读器：21 章、22 组 CG，鉴赏室 OP 从本地资源包播放且不需要通关。
- [9-nine- 春色春恋春熙风](shinku-chen/nine-haruiro/README.zh_CN.md) — 横屏阅读器：15 章、13 个选项、两个结局，对白与源剧情图逐行对账。
- [9-nine- 雪色雪花雪之痕](shinku-chen/nine-yukiiro/README.zh_CN.md) — 横屏阅读器：23 章、47 个选项节点、两个结局，章节预览不会写入永久进度。

### PhoenixZHC

**经验条目：**

- [AI Passport 网络音频流与内存预算经验](phoenixzhc/network-audio-streaming-and-memory.zh_CN.md) — 有边界的 HTTP 音频流、ES8311/I2S 资源归属，以及解码、JSON、DMA 与 LVGL 的统一内存预算。
- [AI Passport SoftAP 配网与资源预算经验](phoenixzhc/softap-provisioning-and-resource-budget.zh_CN.md) — DHCP 状态、弹窗认证兼容、表单与上传边界，以及无 PSRAM 条件下的资源规划。
- [AI Passport BLE Xbox 手柄与键盘接入经验](phoenixzhc/ble-xbox-keyboard.zh_CN.md) — BLE 协议边界、广播与扫描响应合并、Xbox 绑定、键盘配对码、HID 媒体报告状态，以及断连重连的验证方法。

### Y2Lin

**经验条目：**

- [实现 FAP_SCREENSHOT_V1 串口截屏协议](y2lin/serial-screenshot-protocol.zh_CN.md) — 先装 USB-Serial-JTAG 驱动、按子串匹配命令、快照渲染进静态整屏缓冲、按发送环形缓冲分块流载荷、二进制窗口内静默日志。
- [音量计 UI：读数平滑、动画锚定与杂色块](y2lin/meter-ui-smoothing-and-layout.zh_CN.md) — 非对称 EMA 平滑实时读数、吉祥物动画锚定到创建位置、屏上杂色块的常见根因，以及 LVGL 池耗尽导致开机白屏。

### sunny0826

**应用档案：**

- [离线宝可梦图鉴](sunny0826/offline-pokedex/README.zh_CN.md) — 把全部 1025 只宝可梦与精灵、叫声内嵌固件的全离线图鉴。

### starsms007

**经验条目：**

- [ESP32-C3（无 PSRAM）上的 LVGL 内存池预算](starsms007/lvgl-pool-budget-without-psram.zh_CN.md) — 从开机起就打 `lv_mem_monitor()`，判余量看 `maxused` 而不是 `free`，采样够长才分得清峰值与泄漏，并把池子耗尽认成「一帧画到一半的定格」而不是崩溃。

**应用档案：**

- [去远方](starsms007/faraway/README.zh_CN.md) — 一只橘猫的旅行手账：送它出门 15 秒到 12 小时，收集 24 张明信片与 24 件纪念品，解锁四个小游戏，看七种天气图层飘过。
### Noah-1106

**应用档案：**

- [小诺简录（语音 AI 清单）](noah-1106/xiaonuo-jianlu/README.zh_CN.md) — 按住说话、由自托管中枢用 AI 整理的简录系统：堆叠卡片清单 UI、断网可录可回放、BLUFI + mDNS 零配置首配、工作域看门狗。

### Raymond-Fan

**应用档案：**

- [拼音易错题](raymond-fan/pinyin-quiz/README.zh_CN.md) — 48 道只收易错点的拼音练习，干扰项复现真实写错方式，错题本要答对才逐次移出。

### Jiaqingrun

**经验条目：**

- [让持续演化的世界在三键掌机上活下来](jiaqingrun/persistent-world-simulation-on-a-handheld.zh_CN.md) —— 由跳长推导增长、随科技成长的软承载力，以及阻止周期性虫潮反复重置世界的四层反雪球机制。
- [无 FPU 掌机上的实时浮层、重绘与音频](jiaqingrun/live-overlays-and-audio-on-a-handheld.zh_CN.md) —— 全屏不透明度动画为何拖垮板子、16 kHz 柔和波形音频、缺字门禁，以及能容纳亿级数字的顶部布局。
- [240 × 320 掌机上的整屏旋转地图页](jiaqingrun/rotated-full-screen-map-page.zh_CN.md) —— 用索引转置代替旋转像素、LVGL 9 换源会重置尺寸与对齐的顺序陷阱，以及整屏图片上叠动画浮层为何是冻住而不是崩溃。
- [可能还不存在的实体，怎么给它们建网格行](jiaqingrun/grid-rows-for-optional-entities.zh_CN.md) —— 混血尚未出现时一进物种页就重启，「只建一次」的守卫如何同时修好绘制、隐藏与选中，以及「不存在」为何不等于「隐藏」。

**应用档案：**

- [世界之尘 · 上帝模拟器](jiaqingrun/dust-of-worlds/README.zh_CN.md) —— 上帝视角的世界模拟器：六族与四支混血自行演化，五页界面、三位固定统治者、祈愿与奇观，玩家只降灾、赐福与回应。

### arthas276

**经验条目：**

- [LVGL 的 CJK 断行与标签像素预算](arthas276/lvgl-cjk-text-layout-and-label-budgets.zh_CN.md) —— LVGL 在任意两个字形之间断行、没有行首禁则；标签的像素预算要从同行邻居推导；全字体并集的字形门禁挡不住「错字体里的缺字」，要按文件定 ASCII 规则。
- [设备测试的存储镜像](arthas276/device-test-storage-images.zh_CN.md) —— 用 ESP-IDF 生成整块 NVS 分区镜像并刷到分区偏移，让设备测试从后期状态开始（差一次到里程碑、已静音、越界值），以及围绕它的串口操作纪律。
- [离线生成 CJK 子集字体](arthas276/offline-cjk-subset-font-generation.zh_CN.md) —— 没有 bun 时再生成已提交的 LVGL 子集字体：npx 走 npm 缓存、由 node 直调 npx-cli.js、输出用相对路径，并用真正的覆盖检查自校验。
- [网页联机：Web Bluetooth 与 Web Serial 双通道](arthas276/web-companion-link-ble-serial.zh_CN.md) —— 实测的那台 Windows 11 上网页发起不了蓝牙配对（先在系统设置里配对；失败的尝试可能卡住配对服务）、`requestDevice()`/`requestPort()` 前的 5 秒用户手势窗口、NimBLE 恢复加密时也报 pairing complete、串口 DTR/RTS 在关闭端口时复位板子、配套网页托管在 GitHub Pages，以及合并镜像刷写可能清空用户数据。

**应用档案：**

- [口袋密码卡](arthas276/pocket-password-card/README.zh_CN.md) —— 离线派生密码卡：128-bit 种子生成固定 8 × 10 字符网格，站点=行+列+长度+模式，密码默认遮蔽 8 秒显示；PIN 值不出现在卡上；种子 CRC-8 校验加机上录入实现免电脑换机迁移；v1.3 新增电脑联机（Web Serial 与 Web Bluetooth）、可打印钱包卡（标题、网格和可选的校验码页脚——没有站点清单，没有种子）与夜航蓝配色。
- [CHEER 夸夸精灵](arthas276/cheer/README.zh_CN.md) —— 全离线的夸夸卡小伙伴：224 张手写卡分九个场景、不放回的夸夸袋抽取，11 行场景选择器、心爱收藏、六阶段提亮灯笼加七档光辉段位、静音开关，收卡数/场景/收藏/静音全部存进 NVS。

### jakegu10086

**应用档案：**

- [物理题闯关](jakegu10086/physics-quiz/README.zh_CN.md) — 60 道离线物理题，每轮随机抽 10 道，提交即判分并给出一句话解析，最后按正确率结算本轮成绩。

### lewangdev

**经验条目：**

- [游戏与动画怎样绕过 LVGL，直接写入 RGB565 帧缓冲](lewangdev/direct-rgb565-games.zh_CN.md) —— 用条带送屏，等 DMA 传完再复用对应行，按场景实测帧耗时。
- [在游戏中使用陀螺仪和加速度计](lewangdev/motion-input-games.zh_CN.md) —— 校准握姿，让飞机随手转动、跑酷换道保持稳定，并识别一次晃动。

## 新增经验条目

一次发布可沉淀**一条或多条**可复用经验，每条作为独立条目新增，以发布版本（tag 或 commit）作为上下文。遵守仓库语言规则：默认 `.md` 路径用英文、配套 `.zh_CN.md` 用简体中文，并在同一次变更中对齐。

条目是放在 `docs/reference/<username>/` 下的单个 `.md`（及其 `.zh_CN.md`），按条目内容概要命名（小写连字符，例如 `audio-compression-trade-offs.md`），描述主题而非时间戳。每条经验在提交前分流：通用、上游也受益的经验作为 PR 提交到上游 `FoloToy/ai-passport`；纯 fork 定制按 [`docs/fork-guide.md`](../fork-guide.zh_CN.md) 留在 fork。

## 归档应用

应用发布后，在相对仓库根目录的 `docs/reference/<username>/<app-name>/` 下归档，附一份 AI 生成的双语功能说明（`README.md` / `.zh_CN.md`），可选配一份使用指南。档案为**纯文本**——封面图仅记录文件名与格式，不存放固件 `.bin`。`plays-archive` skill 驱动归档及其约定。同一次变更中，在本索引及其英文版本中登记该应用。

## 相关

- 仓库总览与 demo 分支：[`../README.md`](../README.zh_CN.md)
