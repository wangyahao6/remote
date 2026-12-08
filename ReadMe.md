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
3. 要操作键鼠，主控点「申请键鼠控制」。被控端看到请求后点「批准控制」或随时「收回控制」。同一时刻只授予一位主控键鼠控制权。
4. 多人演示时再启动一个 Viewer 并复用同一密钥。双屏机器可在被控端用「切换显示器」更换分享区域。关闭分享会结束所有关联的中转连接。

`ctest --test-dir build-x64 -C Release --output-on-failure` 可检查邀请处理和 Windows Viewer COM 激活。执行 `DesktopSmoke.exe <中转IPv4> <端口>` 可额外验证两个 Windows 模拟主控通过中转的网络隧道。模拟端使用合成字节作为载荷，实际画面与键鼠需在交互桌面验收。

[设计和部署说明](设计说明.md)
