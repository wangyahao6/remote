# 远程桌面系统

金山 C++ 课程大作业。被控端在本地开启桌面分享，主控端通过独立的 Go 中转连接。主控加入后可先观看，键鼠操作须由被控端批准。

## 构建

在 Windows 上配置本目录。Visual Studio 工具链可分别生成 x64 和 Win32 工程。

```powershell
cmake -S . -B build-x64 -A x64
cmake --build build-x64 --config Release
cmake -S . -B build-x86 -A Win32
cmake --build build-x86 --config Release
```

已有 MinGW 和 Ninja 时可使用 `cmake -S . -B build-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release`，再执行 `cmake --build build-mingw`。目标程序为 `RemoteSharer.exe` 和 `RemoteViewer.exe`。Windows 运行依赖为系统的 Win32、OLE、Windows Desktop Sharing、MSXML 6、Winsock 和 BCrypt。编译器运行库取决于工具链。

Go 中转使用 Go 1.22 或更高版本和标准库。

```sh
cd relay
go test ./...
go build -trimpath -o course-relay .
./course-relay -listen 127.0.0.1:47470
```

跨机演示时，将监听地址设为中转主机上双方均可达的私网 IPv4。第一阶段的配对协议直接传输密钥，需在受控私网或加密覆盖网中部署。

## 操作

1. 在被控机器的已登录桌面启动 `RemoteSharer.exe`，填写中转 IPv4 和端口。点「生成并复制密钥」，或输入之前生成的 32 位小写十六进制密钥。
2. 确认当前桌面适合分享，点「开始分享当前桌面」。看到等待连接的提示后，在主控的 `RemoteViewer.exe` 输入相同地址、端口和密钥，再点「连接」。
3. 要操作键鼠，主控点「申请键鼠控制」。被控端看到请求后点「批准控制」或随时「收回控制」。同一时刻只授予一位主控键鼠控制权，且只保留一个待处理申请。其他申请会收到忙碌或拒绝反馈。
4. 多人演示时再启动一个 Viewer 并复用同一密钥。双屏机器可在被控端用「切换显示器」更换分享区域。关闭分享会结束所有关联的中转连接。

`ctest --test-dir build-x64 -C Release --output-on-failure` 可检查邀请处理和 Windows Viewer COM 激活。执行 `DesktopSmoke.exe <中转IPv4> <端口>` 可额外验证两个 Windows 模拟主控通过中转的网络隧道。模拟端使用合成字节作为载荷，实际画面与键鼠需在交互桌面验收。

[设计和部署说明](设计说明.md)

## 会话和运维

- 勾选「记住连接」后，程序使用当前用户的 Windows 凭据管理器保存中转地址和固定密钥。取消勾选可删除保存项。被控端仍由本地人员开启分享，短时丢线后会自动重新登记。
- 主控连接后可「请求诊断」。被控端收回键鼠控制后可查看并批准请求。报告通过 RDP 虚拟通道只发给申请者，主控可复制到自己使用的 AI 工具。诊断通道初始化失败时，画面和基础键鼠功能仍可用，界面会显示通道错误。
- 主控也可点「运行状态批处理」。被控端收回现有键鼠控制后，点击「处理请求」并确认，程序才运行发布目录里预置的 `Scripts/course-status.bat`，向申请者返回状态和退出码。构建会复制脚本，分发时应一并保留。
- 「工具 → 映射网络驱动器」使用 Windows 的网络驱动器对话框。被控端先准备一个仅向演示账号开放的 SMB 文件夹，主控再输入 UNC 路径并使用该账号认证。可在资源管理器双向复制文件或下发调试器文件。
- 被控端停掉当前分享后，可以用「工具 → 以管理员身份重新打开」通过 Windows UAC 启动另一个实例，通过一次性本机管道接收当前填写的地址、端口和密钥，再由用户开始分享。仅勾选「记住连接」且实际开始分享时才在新账号下保存。取消 UAC 或交接失败时原窗口保留。

[扩展演示和验收说明](验收说明.md)
