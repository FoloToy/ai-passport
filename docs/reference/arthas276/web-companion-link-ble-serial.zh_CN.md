<p align="right">
  <strong>简体中文</strong> · <a href="web-companion-link-ble-serial.md">English</a>
</p>

# 网页联机：Web Bluetooth 与 Web Serial 双通道

来自**密码卡** v1.3 电脑联机功能开发过程的沉淀：同一张配套网页通过两条通道驱动设备——桌面上走 Web Serial、离开桌面走 Web Bluetooth。以下实测集中在 2026-12-10 至 2026-12-13，结论对任何想用浏览器页面（加一个小脚本）当主机工具的 AI Passport 应用都适用。

> **验证状态。** 实测环境为 Windows 11（build 29716，MediaTek RZ616 适配器，驱动 1.927.0.202）加 Chromium 内核浏览器，对端是 ESP32-C3 + NimBLE 从机（Nordic UART 服务）——只测过这一台机器；**其他 Windows 版本与蓝牙适配器未验证**。NimBLE 相关结论来自设备日志与下文引用的 ESP-IDF 5.5.3、Chromium 源码。网页的安卓侧行为（等待系统配对）**未**在真机验证——没有可用设备。

## Windows（实测 build 29716）上网页发起不了蓝牙配对

**现象**：本节只来自一台 Windows 机器——Windows 11 Insider Preview build 29716，MediaTek RZ616 适配器（驱动 1.927.0.202）；**其他 Windows 版本与适配器未验证**，需求文档自己的措辞也是「部分 Windows 版本无法从网页发起配对」。在这台机器上，网页对一个未配对的设备点连接，链路连上后卡约 30 秒：设备日志出现 `enc change status=7`，紧接着 `disconnect handle=1 reason=533`，网页在 `startNotifications()` 报 `NetworkError: Authentication failed`。2026-12-10 与 2026-12-11 两次从干净状态复现。Windows 事件日志里是 `Microsoft-Windows-DeviceAssociationService` 事件 3508（「Device Association Failed - Initialize Association」，错误 `0x80640012`），以及设备主动发起的安全请求被拒（`BTHUSB` 事件 37）。副作用更麻烦：这样失败过之后，Windows 的配对服务会卡住——在系统设置里配对也失败，提示「请尝试重新连接设备」；开关蓝牙无效；非管理员 shell 无法重启该服务。观察到一次隔夜恢复（2026-12-11 晚 → 2026-12-12 12:25，没有重启电脑），所以测试时绝不要让网页去连一台没配对的设备。

**原因**：`status=7` 是 `BLE_HS_ENOTCONN`——配对流程没有完成，连接在流程进行中断掉（NimBLE `ble_sm.c` 的 `ble_sm_connection_broken`）；它**不是** SMP 超时（超时的错误码是 13），这 30 秒里哪一侧先放弃没有查清，不要断言。拒绝本身不是漏掉了同意弹窗——Windows 在「关联」这一层就拒绝了配对，事件 3508 记录的正是它。2026 年 2–3 月更新之后，事件 3508 也是被广泛报告的 Windows 通用问题（elevenforum 论坛帖「OneCore-DeviceAssociationService after KB5079473」），同样的错误在别的设备上也有，不是这个固件特有的。

**做法**：可行的流程是先在系统蓝牙设置里配对一次（添加设备 → 蓝牙 → 选设备；约 1 秒，无弹窗；设备日志 `enc change status=0 encrypted=1`，Windows 侧 BTHUSB 事件 8 与 DeviceAssociationService 事件 2500），之后网页一点就连，链路用已保存的配对重新加密（2026-12-11 08:42、2026-12-12 12:25 两次验证）。网页据此设计：Windows 上「蓝牙连接」按钮只弹页内提示条（带 `ms-settings:bluetooth` 链接），由提示条上的第二个按钮「已配对，继续连接」直接调用 `requestDevice()`，失败后绝不自动重试；电脑上首推数据线（Web Serial）；非 Windows 平台（含安卓）订阅被拒时页面显示「等待配对…」，约每秒重试一次订阅、最多等 20 秒，期间不向设备写任何数据。设备端与之配套：通知特征值要求链路加密（CCCD 写入带 ENC 标志），每次发通知前再查一次加密状态，未配对主机的订阅在 ATT 层就被拒——「订阅触发配对」走不通，必须由主机发起配对。设备因此不再主动发起配对（Windows 拒绝这种请求并弹失败的向导）；配对信息存 NVS，最多 3 条，存满挤掉最旧的。设备丢失配对记录（整片刷写或 NVS 重建）而系统里仍留着这台设备时，用网页连接的设备日志是 `connect status=19` 后立刻 `disconnect handle=1 reason=531`——系统当场断开连接，设备随即恢复广播，不进入配对流程（发布镜像上实测两次，2026-12-13 22:43）。Windows 不会自己丢掉旧条目，要在系统蓝牙设置里手动删除后重新配对（删除后一次配对成功）。如实记一句：这种情况下网页日志只有「已断开」，没有说明原因，应在日志里直接提示（连接刚建立就被断开，多半是设备忘了配对）——这是一个待改进点。

**怎么判断**：健康的 Windows 配对在设备侧日志是 `enc change status=0 encrypted=1`，Windows 事件侧是 BTHUSB 8 与 DeviceAssociationService 2500；网页发起的尝试（早期构建）则是 `enc change status=7` 加 `disconnect handle=1 reason=533`，外加事件 3508。发布镜像上网页发起的未配对连接是另一种形态：连上、订阅 Service Changed、约 5 秒后被系统断开，中间没有 `enc change`（详见下文「发布镜像上的三次补充观察」）。

### 发布镜像上的三次补充观察

- **错误文案不止一种。** 早先的构建上报 `NetworkError: Authentication failed`；2026-12-13 在发布镜像上报的是 `NetworkError: GATT Error: Not paired.`。网页不按错误名区分，除「不支持」外都按等待配对处理，所以两种文案都能给出指引。
- **未配对单次尝试的一次观察（2026-12-13 22:50）。** 系统连上并订阅 Service Changed 后，5 秒自己断开（`disconnect handle=1 reason=531`）；设备侧没有 SMP 流程，25 秒后在系统设置里配对成功——这一次没有拖坏配对服务。只有这一次观察：之前的构建与会话里确实见过 30 秒卡顿和配对服务卡死，所以规则不变——测试时不要在 Windows 上用网页连没配对的设备，网页上的提醒也保留。
- **刚配对完的第一次连接。** 网页停在「连接中」约 69 秒，刷新后才连上（2026-12-13，只观察到这一次，原因没有查清）。改进方向：给连接流程加超时和提示。

## 浏览器的用户手势只有 5 秒

**现象**（按规则推演的场景，非实际观察）：同一个按钮，有的用户能弹出选择框，有的用户被拒：`SecurityError: Must be handling a user gesture to show a permission request.`——明明都点了按钮。

**原因**：Chromium 的瞬时用户激活只保留 5 秒（`third_party/blink/public/common/frame/user_activation_state.h`，`kActivationLifespan = base::Seconds(5)`）。`Bluetooth::requestDevice` 与 `Serial::requestPort` 都检查它（`modules/bluetooth/bluetooth.cc`、`modules/serial/serial.cc`，经由 `LocalFrame::HasTransientUserActivation`），而 `window.confirm()` / `alert()` 不会续这 5 秒。实测（2026-12-12，Chromium 152）：点击后 6.5 秒再调用 `requestDevice()` 被拒；隔 8 秒的第二次真实点击正常弹出选择框。

**做法**：第一版在调用前放了 `window.confirm()` 二次确认，读对话框超过 5 秒的用户必然失败。改成页内两步确认：第二个按钮在自己的 click 处理函数里直接调用 `requestDevice()`，前面不 `await` 任何东西。规则：`requestDevice()` / `requestPort()` 前面不要放模态对话框。

**怎么判断**：桩 DOM 的行为测试测不出这个问题——带 `window.confirm()` 的版本同样能通过（本页测试共 414 条断言）；现在能拦住它的是后来加的一条源码级断言：页面源码里不得出现 `confirm(`。即便如此，仍要在真实引擎里把真实流程点一遍：点一下、等超过 5 秒、看选择框还会不会弹出（不会）。

## NimBLE 恢复加密时也会报 pairing complete

**现象**：睡眠唤醒后重连，设备日志再次出现 `pairing complete status=0`——很容易误读成「配对没持久化、又配了一次」。

**原因**：ESP-IDF 5.5.3 的 NimBLE 里，用已保存的密钥恢复加密时，`ble_sm.c` 的 `ble_sm_process_result` 先调用 `ble_gap_pairing_complete_event`（也就是看到的 `BLE_GAP_EVENT_PAIRING_COMPLETE`），再调用 `ble_gap_enc_event`（带 `security_restored`），随后 `ble_gatts_bonding_restored` 恢复订阅，触发 `BLE_GAP_EVENT_SUBSCRIBE`，reason=3（RESTORE）。

**做法**：配对持久化用 `CONFIG_BT_NIMBLE_NVS_PERSIST=y`（配对信息在 NVS 命名空间 `nimble_bond`）；睡眠唤醒即重启，唤醒后的连接走恢复路径（实测通过）。另外留意主机任务栈：一次完整的 Windows 配对会话后，NimBLE 主机任务（4096 字节）最低只剩 900 字节，日志等级 INFO——别往主机任务上加大东西。

**怎么判断**：恢复的日志顺序是 `pairing complete status=0` → `enc change status=0 encrypted=1 bonded=1` → `subscribe ... reason=3`（两条），约 120 毫秒后才出现 GAP 的 `connect status=0`（回调在 Read Remote Version 之后才跑）；没有 reason=1 的订阅写入、没有「重复配对」日志行。实测时间 2026-12-12 12:46。只看到 `pairing complete status=0` 很容易误读成「配对没持久化、又配了一次」——要看这一串。

## Windows 上串口控制线会把板子复位

**现象**：关闭串口会让板子复位，网页或脚本「只是连一下再断开」也会打断设备上正在进行的联机；打开端口本身没有观察到复位（Chromium 打开时把两根线同时拉高）。

**原因**：Chromium 的 Windows 串口实现（`services/device/serial/serial_io_handler_win.cc`）在打开端口时于同一次 `SetCommState` 里同时拉高 DTR 与 RTS，而 `SetControlSignals` 先改 DTR 再改 RTS——一次 `setSignals()` 把两根线同时拉低的过程中，会出现「DTR 低、RTS 高」的中间态，ESP32-C3 的自动复位电路恰好在这个组合拉低 EN。pyserial 在 Windows 上同理：按默认的 DTR/RTS 打开端口，关闭时板子会复位。

**做法**：打开端口用 `{ baudRate, dataTerminalReady: false, requestToSend: false }`；关闭时先拉低 `requestToSend`，再拉低 `dataTerminalReady`，再关端口。pyserial 则在打开前把两根线都设为 `False`。随这条一起记住一个设计约束：板子的 USB 日志与联机应答走同一个串口，日志行会和协议流量混在一起，主机工具必须忽略非协议行。

**怎么判断**：端口开关前后看设备有没有重新打印开机横幅——会话中间冒出开机横幅，就是控制线把板子复位了。

## 配套网页放哪里

**现象**：网页要能在任意浏览器里打开，但几个显而易见的静态托管方式都以「像网络问题」的方式失败，而不像一次托管选型问题。

**原因**（实测，2026-12-12，开发者自己的网络）：`raw.githack.com` 超时不可达；`raw.githubusercontent.com` 与 jsDelivr 能访问，但 `.html` 以 `text/plain` 返回（带 `X-Content-Type-Options: nosniff`），浏览器显示的是源码，页面跑不起来。

**做法**：在 fork 上开 GitHub Pages——推一个带页面与 `.nojekyll` 的 `gh-pages` 分支，第一次推送后 Pages 就启用了（本 fork 上的一次观察）。git 传输本身（`github.com:443`）时断时续而 `api.github.com` 正常，因此推送用后台重试，每次发布操作的回执都存文件。

**怎么判断**：打开托管地址看页面是否真的运行（按钮可渲染、屏上无源码文本）；只看到源码就说明内容类型不对。

## 合并镜像整片刷写可能清空用户数据

**现象**：仅有的这次实测整片写入（2026-12-12 19:00）里，合并的 `full.bin` 从 0x0 刷入后，设备像出厂新机一样启动：种子、站点、蓝牙配对记录全部清空。上游已有一条同主题经验：[烧写合并镜像对已存数据做了什么](../shinku-chen/merged-image-flashing-and-stored-data.zh_CN.md)——它把机制讲清楚了，措辞也谨慎：合并镜像**可能**清空数据，不要把整片写入当成擦除。

**原因**：合并镜像覆盖 0x0–0x12CFCF（1,232,848 字节），包含 0x9000 的 NVS 分区，整片写入会替换整个分区。留有记录的整片写入只有一次（2026-12-12 19:00）。只有分段刷写（bootloader、分区表、应用各刷各的地址）才保留数据。

**做法**：发布说明必须写「升级前先导出备份」——只要发布产物是合并镜像，这一句就该在说明里。配套网页自己的提示只是「备份含明文种子，请妥善保管」，并没有要求升级前导出。本条相对上游条目独有的内容，是设备端的两手处理：命名空间不存在（出厂新机或整片刷写后）按首启处理，不报「存储不可用」；数据读不出来时停在「存储不可用」页，等用户按 OK 才重建，绝不自动擦除。

**怎么判断**：把合并镜像刷进测试机后读开机日志：首启生成种子的日志行加 `sites=0` 的就绪行，就是清空动作本身的表现。

## 发布镜像验证

发布镜像 `PwCard-1.3-1165677.bin`（1,232,848 字节，sha256 `4c49d3413b7e13f7cce1f24ecfe8ec5e41e5c3a6d342701d2f53bffe98819ac4`），2026-12-12 从 0x0 刷入真机，12-12 与 12-13 两日完成检查：

- 12-12 19:00:11 —— 整片刷入后的第一次开机：`App version: 1165677` → `首启:已生成新卡种子` → `pwcard v1.3` → `密码卡就绪 sites=0`，无错误行。
- 12-12 19:02:17 —— 空存储：`LIST 0`；添加站点 `FIRST PW 1 A 8` 成功，再次列出为 1 条；3 项检查全过。
- 12-12 19:02:58 —— v1.0 旧数据（3 个站点）：迁移后启动 `sites=3`，无错误行。19:12:54 —— 迁移后的数据与主机端参考实现核对：列表、卡片、导出全部一致，3 项全过（迁移后的站点都是密码模式）。
- 12-12 19:13–19:15 —— raw 阶段：联机页开着时发一条 96 字节超长行、行尾夹一条删除指令——只报一次「行太长」、夹带的删除没有执行；联机页关着时发一条删除指令——没有任何应答；重进后站点原样。3 项全过。
- 12-12 19:16:54 —— 旧名称数据（前导空格、连续空格、空名字）：启动后名称已规范化（去首尾空格、连续空格合并），空名字站点原样保留；删除、导出正常。4 项全过。
- 12-13 21:52:03 —— 残留记录数据（v1.2 删除站点后留在空闲槽里的旧记录）：列表只有 4 个有效站点，卡片与导出一致，3 项全过。
- 12-13 21:52:55 —— 读不出来的数据：启动日志 `存储不可用(ESP_ERR_INVALID_STATE),进入存储页等待重建`，设备停在「存储不可用」页，不自动擦除。22:07:01 —— 用户短按 OK 确认后：`重建:已生成新种子`、`存储已重建,按首启继续`，随后显示帮助页。22:07:19 —— 进联机页后列表为空、添加站点正常，3 项全过。
- 12-13 22:41:06 —— 刷机前导出的备份恢复：确认页 60 秒不按键会自动取消（连续六次如此），按 OK 后设备应答恢复完成，8/8 个站点、种子已应用。
- 12-13 22:43:14 与 22:43:21 —— 设备已忘记配对、系统里还留着旧记录时用网页连接（两次）：设备日志 `connect status=19` 后立刻 `disconnect handle=1 reason=531`（系统当场断开），随即恢复广播，没有进入配对流程；网页日志只有「已断开」两行，没有说明原因（提示条文字仍可见）。
- 12-13 22:45:45–46 —— 手动删除旧条目后在系统设置里配对成功：`pairing complete status=0`、`enc change status=0 encrypted=1 bonded=1`；说明前面两次被拒的连接没有拖坏配对服务。
- 12-13 22:45:46–22:46:55 —— 刚配对完，网页第一次连接停在「连接中」约 69 秒没有任何进展（设备侧链路一直被 Windows 保持，没有网页的任何操作），刷新网页后连接断开。
- 12-13 22:46:57 —— 刷新后第二次连接 2 秒内成功，走已保存配对的恢复路径（`pairing complete` → `enc change ... bonded=1` → `subscribe handle=8 reason=3`），站点列表正常。
- 12-13 22:50:07–12 —— 「没配对就点已配对，继续连接」单次尝试：系统连上并订阅 Service Changed，5 秒后系统自己断开（`disconnect handle=1 reason=531`），设备侧没有 SMP 流程（没有 `enc change status=7`，没有 30 秒卡顿）；网页日志报「通知订阅被拒（链路未加密）」：`NetworkError: GATT Error: Not paired.`，附配对指引，没有「连接失败」。
- 12-13 22:50:37–38 —— 25 秒后在系统设置里配对成功（`repeat pairing, old bond delete rc=0` → `pairing complete status=0`），即这次未配对尝试没有拖坏配对服务。

仍未验证：安卓真机（没有设备）；除测试机之外的 Windows 版本和适配器；发布镜像上深睡唤醒后的配对恢复（同源码的构建在 2026-12-12 12:46 验证过，发布镜像上没有重做）；向导模式页和配色的目检等用户反馈。

## 对下次发布的通用化

- Windows 上的配对交给操作系统：绝不让网页驱动一台未配对设备的配对；用提示条加明确的「已配对，继续连接」步骤，电脑上首推 Web Serial。
- `requestDevice()` / `requestPort()` 紧跟在一次真实点击之后——前面不放模态对话框、不 `await` 任何东西——并至少在真实引擎里把真实流程点一遍；桩 DOM 行为测试看不见激活过期，再用一条源码级断言兜底（调用前不得出现 `confirm(`）。
- 别把 NimBLE 的 pairing-complete 事件当成「发生了配对」；用日志顺序（`bonded=1`、subscribe reason=3）区分恢复与重新配对，并少往主机任务上加东西（4096 字节只剩 900 字节）。
- 把 DTR/RTS 当成自动复位电路旁边的复位线：打开串口时不置位两根线（pyserial 是在打开前把两根线设为 `False`）、关闭前按安全顺序拉低，Web Serial 与 pyserial 都一样。
- 浏览器页面托管在 GitHub Pages（带 `.nojekyll` 的分支）；裸文件 CDN 会把 `.html` 当 `text/plain` 返回，页面跑不起来。
- 发布产物是合并镜像时，发布说明必须写「升级前先导出备份」，并让设备端失败得安全：命名空间不存在按首启处理，重建只在确认之后。
