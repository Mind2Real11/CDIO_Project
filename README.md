# 智能门锁 · ELF2 × ESP32

一个基于 **RK3588 边缘视觉**和 **ESP32 舵机控制**的 CDIO 项目。ELF2 在板端采集并识别人脸，授权通过后经 Wi-Fi 指令驱动 ESP32。监控页实时展示摄像头、识别结果、设备连接和开锁回执。

![智能门锁监控页。左侧显示摄像头画面，右侧显示识别与开锁结果，下方是事件记录。](docs/images/monitor-demo.png)

*监控页实装界面截图，采用合成画面和示例事件。*

## 功能与数据流

- **本地人脸识别**。ELF2 采集 USB 摄像头的 MJPEG 帧。识别线程提取人脸特征，与板端已录入特征比对，并输出人脸框和匹配结果。
- **识别联动执行**。单人连续匹配通过才产生开锁事件。ESP32 的独立 FreeRTOS 任务执行开锁、保持和复位。若出现下一次有效识别，ELF2 等待上一轮复位回执，再发送新指令。
- **实时监控**。ELF2 的 Python 服务向浏览器提供 MJPEG 视频和 JSON 状态。看板显示识别结果、执行阶段、离线和超时。独立的本机监控入口可通过 systemd 和桌面自启动运行。

```mermaid
flowchart LR
    CAM["USB 摄像头"] --> CAP
    subgraph ELF["ELF2 / RK3588 · Ubuntu"]
        CAP["V4L2 · MJPEG 采集"] --> CV["InspireFace · 人脸检测与比对"]
        CV --> GATE["连续匹配、请求排队与回执跟踪"]
        CAP --> WEB["Python · MJPEG / JSON 服务"]
        CV --> WEB
        GATE --> WEB
    end
    subgraph ESP["ESP32 · Wi-Fi SoftAP"]
        HTTP["HTTP · HMAC-SHA256 校验"] --> MOTOR["FreeRTOS 状态机 · LEDC PWM"]
    end
    GATE -->|"局域网开锁请求"| HTTP
    MOTOR -->|"执行状态回执"| GATE
    MOTOR --> SERVO["GPIO22 → 舵机"]
    WEB -->|"本机浏览器或有线 SSH 转发"| UI["监控网页"]
```

```mermaid
sequenceDiagram
    participant C as ELF2 识别与联动
    participant E as ESP32
    participant S as 舵机
    C->>E: POST /api/unlock（事件 ID 与签名）
    E-->>C: 接收并返回执行阶段
    E->>S: 开锁位 → 保持 → 复位位
    Note over C: 后续有效识别等待复位回执
    C->>E: GET /api/status
    E-->>C: complete
    C->>E: 发送仍有效的下一次开锁请求
```

## 技术栈与求职展示

| 领域 | 技术栈 | 项目里的实现 |
| --- | --- | --- |
| 嵌入式固件 | C++、Arduino-ESP32 3.x、PlatformIO、FreeRTOS、LEDC PWM | SoftAP、HTTP 接口、GPIO22 舵机控制、独立执行任务、状态反馈与事件去重 |
| Linux 视觉 | ELF2、Rockchip RK3588、Ubuntu ARM64、V4L2、MJPEG | 使用 V4L2 流式采集，将视频帧同时供给推理和监控服务 |
| 边缘推理 | C++、InspireFace SDK、Gundam-RK3588 模型、RKNN/RKNPU | 集成 SDK 完成人脸检测、特征提取和匹配，在 ARM64 板端输出识别结果 |
| 板端应用 | Qt 5/Qt Network、QThread、CMake、Python 3、systemd | 采集和推理解耦，异步下发控制指令，轮询回执并管理服务启动 |
| 联网与联调 | IPv4、Wi-Fi、HTTP、HMAC-SHA256、NetworkManager、SSH | 双板局域网、一次性挑战值、有线调试通道、掉线与超时诊断 |
| 监控前端 | HTML、CSS、JavaScript、Canvas、MJPEG、Fetch API | 人脸框叠加、视频预览、设备在线状态和操作事件记录 |

**简历表述参考**

- 使用 C++、Qt 与 InspireFace 在 RK3588 上集成人脸识别链路，将板端推理结果与浏览器监控和 ESP32 门锁控制联动。
- 使用 ESP32、FreeRTOS 和 LEDC 实现非阻塞舵机控制，通过 HTTP 签名、事件去重和复位回执保证开锁动作按顺序执行。

## 项目结构

```text
CDIO_Project/
├── platformio.ini                # ESP32 板型、框架与平台版本
├── include/
│   └── lock_controller.h         # 固件控制器接口
├── src/
│   ├── main.cpp                  # Arduino 入口
│   └── lock_controller.cpp       # 热点、协议、PWM 与状态机
├── elf2/
│   ├── CMakeLists.txt             # 板端已有工程的构建配置
│   ├── faceengine.cpp             # InspireFace 封装与人脸特征比对
│   ├── backend/
│   │   ├── inference.cpp / .h   # 识别线程与结果快照
│   │   ├── doorlink.cpp / .h    # 识别后发指令、排队、记录回执
│   │   └── server.cpp            # 板端状态与视频接口
│   ├── deploy/                   # 免登录监控服务与桌面启动示例
│   └── web/                      # 人脸管理和实时监控网页
└── docs/images/                  # README 界面截图
```

## 使用方法

### 1. 准备硬件

- 一台 ELF2 / RK3588 开发板、USB UVC 摄像头、一块 ESP32 开发板和舵机。
- 摄像头接到 ELF2。舵机信号线接 ESP32 的 **GPIO22**，按舵机额定电压供电，电源地与 ESP32 共地。第一次联调先空载验证开锁和复位位置。
- 建议 ELF2 保留有线 SSH，`wlan0` 专用于接入 ESP32 控制热点。

### 2. 构建并烧录 ESP32

```bash
git clone https://github.com/Mind2Real11/CDIO_Project.git
cd CDIO_Project
python -c "import secrets; print(secrets.token_urlsafe(18)); print(secrets.token_hex(32))"
```

在本机建一个已被 Git 忽略的 `include/lock_secrets.h`，填入上一步生成的热点密码和设备密钥。ESP32 和 ELF2 使用同一份设备密钥。

```cpp
#pragma once
constexpr char cHotspotPassword[] = "REPLACE_WITH_GENERATED_WIFI_PASSWORD";
constexpr char cLockKey[] = "REPLACE_WITH_GENERATED_64_HEX_DEVICE_KEY";
```

```bash
pio run
pio device list
pio run -t upload
```

烧录后，ESP32 开启 `ELF2-Lock` 热点，其控制接口在 `192.168.4.1`。ESP32 串口波特率为 `115200`，可读取热点启动日志。板型默认是 `mhetesp32devkit`。USB 口较多时使用 `--upload-port` 指定端口。

### 3. 配置 ELF2 并启动视觉服务

当前公开的 [`elf2/`](elf2/) 是开发板源码快照，包含识别、联动和网页实现。**运行视觉端需要已有的完整 `smart_clock` 工程**，其中包含采集模块、特征存储、头文件和 Qt 界面所需文件。本仓库还缺少这些板端组件。以下命令用于安装到已有工程上。

板端需具备 Qt 5 Core/Gui/Widgets/Network、CMake、OpenCV、OpenSSL、Python 3，以及与 RK3588 匹配的 InspireFace SDK 和模型。原部署使用 InspireFace 1.2.4 与 Gundam-RK3588。模型和 SDK 从上游获取。

```bash
# 在 ELF2 上的 CDIO_Project 仓库目录执行
lock_root="$HOME/smart_lock"
cp -a elf2/. "$lock_root/source/smart_clock/"
cmake -S "$lock_root/source/smart_clock" -B "$lock_root/build" \
  -DCMAKE_BUILD_TYPE=Release \
  -DINSPIREFACE_ROOT="/absolute/path/to/InspireFace"
cmake --build "$lock_root/build" -j2 --target smart_lock_backend rknn_core_mask
```

把与 ESP32 相同的设备密钥（64 个十六进制字符）保存到 `~/.config/smart-lock/wifi-lock.key`，设置权限为 `600`。用 NetworkManager 让 `wlan0` 加入热点，同时保留有线网口的默认路由。下面是新建 Wi-Fi 配置的示例，已有同名配置时直接修改并启用该配置。

```bash
sudo nmcli connection add type wifi ifname wlan0 con-name ELF2-Lock ssid ELF2-Lock \
  wifi-sec.key-mgmt wpa-psk ipv4.method auto ipv4.never-default yes \
  ipv4.ignore-auto-routes yes ipv4.ignore-auto-dns yes ipv6.method disabled
sudo nmcli --ask connection up ELF2-Lock ifname wlan0
ip -4 route get 192.168.4.1
curl --noproxy '*' http://192.168.4.1/api/status
```

最后，在已有板端部署上重启服务。首次使用需设置自己的管理和开门密码，并在管理界面录入授权人脸。

```bash
systemctl --user restart smart-lock.service smart-lock-web.service
systemctl --user status smart-lock.service smart-lock-web.service
```

### 4. 打开监控页面

| 场景 | 入口 |
| --- | --- |
| ELF2 本机监控 | `http://127.0.0.1:19484/monitor`，启用本机监控服务后可直接查看 |
| 人脸管理 | `http://127.0.0.1:19483/`，使用门锁管理员密码登录 |
| 电脑查看 | 保持有线 SSH 隧道，在电脑浏览器打开 `http://127.0.0.1:19483/monitor` |

若要启用本机入口，从 [`elf2/deploy/`](elf2/deploy/) 安装 `smart-lock-local-monitor.service` 到 `~/.config/systemd/user/`。将模板中的部署路径替换为实际路径，运行 `systemctl --user daemon-reload`，再运行 `systemctl --user enable --now smart-lock-local-monitor.service`。图形桌面的全屏自启动模板也在该目录。

在电脑端建立转发时，将 `<ELF2_IP>` 换成开发板实际有线地址：

```bash
ssh -NT -L 127.0.0.1:19483:127.0.0.1:19483 elf@<ELF2_IP>
```

### 5. 联调检查

1. 监控页显示新视频帧，ESP32 状态为在线。
2. 已录入人员离开画面后重新进入，识别通过应产生一条开锁事件。
3. 桌面端能看到接收、运动、复位和完成状态。同一人持续停留只触发一次，下一次有效识别在上一轮复位后执行。

## 验证范围与授权

- 当前舵机结果表示 **PWM 动作流程执行完成**。实际机械角度需按舵机型号校准，门扇位置需另接门磁或位置传感器。
- 当前识别阈值用于项目演示。活体检测、实际误识率及长时间运行的可靠性需要独立验证。
- 仓库尚未声明项目许可证。InspireFace SDK 和模型遵循各自的上游授权，模型、设备凭据和人脸录入数据不随仓库发布。 [InspireFace 授权说明](https://github.com/HyperInspire/InspireFace#license)

## 相关文档

- [Arduino-ESP32 Wi-Fi API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/wifi.html)
- [PlatformIO ESP32 平台](https://docs.platformio.org/en/latest/platforms/espressif32.html)
- [Linux V4L2 流式采集](https://www.kernel.org/doc/html/latest/userspace-api/media/v4l/mmap.html)
- [InspireFace SDK](https://github.com/HyperInspire/InspireFace)
