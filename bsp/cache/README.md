# ARM926 缓存回调契约检查

仅用于主机；不链接 SDK，不执行 CP15、MMIO、真实跳转或 DMA，不将数字地址解引用。此处用本地参考序列向注入的记录回调发事件，检查[规格](../../docs/ARM926_CACHE.md)的范围和顺序；它不是实际驱动，也不验证地址属性、别名授权或 DMA 完成信号。ELF 的多段规划、装载及写前别名移交在测试入口之外，由将来的调用者验证。

在 SDK 根目录运行（构建目录可指定到工作区外的临时目录）：

```sh
cmake -S bsp/cache -B out/cache-host
cmake --build out/cache-host --config Release
ctest --test-dir out/cache-host -C Release --output-on-failure
```
