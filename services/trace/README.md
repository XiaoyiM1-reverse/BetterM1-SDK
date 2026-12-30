# RAM Trace

通过 `BetterM1::Trace` 链接[公共接口](include/betterm1/trace.h)。调用方持有独立的记录区和时基，所有访问必须串行化。每个实例保留最近 128 条结构化事件和独立的首次错误。无堆分配、格式化或 I/O，逻辑复位不擦除旧数据。

[容量、时序与错误语义](../../docs/TRACE_API.md) · [实现](src/trace.c) · [主机测试](tests/test_trace.c)

从 SDK 根目录使用独立 C11 主机工具链运行：

```sh
cmake -S services/trace -B out/trace -G Ninja -DBUILD_TESTING=ON
cmake --build out/trace
ctest --test-dir out/trace --output-on-failure
```
