# USB 日志主机模型

使用本机 C11 编译器和 CMake 3.21+，默认读取与 Labs 同级的 SDK；可用 `-DBETTERM1_SDK=/path/to/BetterM1-SDK` 指定其他位置。在本目录执行：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

| 测试 | 验收点 |
|---|---|
| `usb_model`、`tinyusb_cdc`、`log` | SDK 原有的总线、CDC、环形队列测试 |
| `usb_log_model` | 暂停主机读，使 FIFO 仅剩 1 字节；确认部分接受、满时连续 8 次零进展；恢复读取后按字节比对顺序，包括跨环尾写入。两次写入超限恰计 2 次，背压、断线及重连不额外计数。中途断开的已接受字节不重放，未接受字节保留至重新配置并置 DTR。 |

仅复测最小环可用下列命令；将 `2` 换为 `2048` 可检查较大环。使用独立构建目录，避免继承其他测试的缓存配置。

```sh
cmake -S . -B build-min -DBETTERM1_LOG_CAPACITY=2 -DCMAKE_BUILD_TYPE=Release
cmake --build build-min --config Release --target test_usb_log_model
ctest --test-dir build-min -C Release -R '^usb_log_model$' --output-on-failure --no-tests=error
```

测试使用 SDK 实际 Log、TinyUSB、CDC、USB 后端和注入式 USB 总线模型，不连接硬件，不访问串口，不上传代码。模型中的断线结果不代表真实主机已接收数据。

## PC 接收器

| 参数 | 行为 |
|---|---|
| `port` | 显式指定 CDC 串口；打开后置 DTR，不发送串口数据。 |
| `--output` | 新建原始字节文件，已有文件报错；省略时输出到 stdout。 |
| `--reconnect` | 串口报错后每秒重试同一端口，不查找其他设备，不补发丢失数据。 |

```sh
python -m pip install pyserial
python receive.py COM7 --output capture.bin --reconnect
python -B test_receive.py
```

接收器不改变字节编码，不检测或补齐断线间隔；Ctrl+C 结束。只有目标确实枚举为 CDC 串口后才使用，当前 M1 物理 CDC 未验收。

## CDC 回显验收（主动收发）

只在自制回显 ELF 已枚举且确认对应端口之后运行。与日志接收器不同，回显测试会主动发送数据。首测不同时开启日志，以免额外字节干扰比对。

```sh
python echo_check.py COM7
python -B test_echo_check.py
```

每轮生成新的二进制数据，覆盖 1、63、64、65、127、128、129、257 字节长度。短写、超时、内容不符或随后一次限时读取出现额外字节均报失败。不自动找设备、重连或重试；不以原厂 MSC 为目标。
