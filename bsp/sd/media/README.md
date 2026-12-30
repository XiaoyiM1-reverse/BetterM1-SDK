# 主机虚拟 SD 介质

`betterm1_virtual_sd` 只用于主机测试，链接 SDK `BetterM1::Storage`。不访问设备、镜像文件、寄存器或系统挂载点。可从 SDK 根目录独立构建：

```sh
cmake -S bsp/sd/media -B build/vsd
cmake --build build/vsd --config Release --target test_virtual_sd
ctest --test-dir build/vsd -C Release -V
```

可在配置时传 `-DBETTERM1_FATFS_READONLY=ON` 验证只读挂载，或 `-DBETTERM1_FATFS=OFF` 仅测块设备。

`virtual_sd_init(&sd)` 一次性创建全新空白 FAT32 超级软盘：131072 个 512 B 扇区，32 个保留扇区，两份各 1024 扇区的 FAT，128992 个单扇区簇，根目录簇 2，启动扇区与 FSInfo 在 0/1 和 6/7。无需 `f_mkfs`。64 位主机索引占 2.5 MiB，按需分配扇区，已同步与待同步两份数据合计最多 128 MiB（不计分配器开销）。

1. 调用方串行访问。`virtual_sd_open(&sd, &session)` 成功后使用 `&session.dev` 或绑定至 `fatfs_diskio_bind`。同一张盘仅允许一个活动会话，每个会话对象只服务一张盘。使用期间盘和会话都保持原地址。
2. `virtual_sd_inject(&sd, VSD_WRITE, 1, VSD_FAIL)` 跳过一次写回调，在第二次写之前失败一次。读、写按扇区计，状态和同步按各自回调计。新注入替换旧注入，`virtual_sd_clear_fault` 取消。`VSD_REMOVE` 额外触发拔卡。`calls` 统计有效会话的尝试，`syncs` 仅计成功同步。
3. 写入立即可读，`blockdev_sync` 成功才持久化；失败保留待同步数据，拔卡丢弃全部待同步数据。`completed` 仅表示已传输的前缀，不代表已持久化。写保护只阻止新写入。此确定性模型不模拟物理卡写撕裂、时序或断电原子性。
4. 正常退出先同步、关闭文件、卸载、解绑，再 `virtual_sd_close(&session)`；关闭会话本身不刷新。拔卡使当前会话失效，`virtual_sd_set_present(&sd, 1)` 不恢复旧会话。先退役所有切片、关闭旧会话，再重新打开、挂载。复用会话存储前必须丢弃所有旧视图。最后 `virtual_sd_destroy(&sd)` 释放内存。
