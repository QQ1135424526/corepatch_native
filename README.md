# 核心破解·原生版（corepatch_native）

[![Release](https://img.shields.io/github/v/release/QQ1135424526/corepatch_native?style=flat-square&label=release)](https://github.com/QQ1135424526/corepatch_native/releases/latest)


纯 KernelSU 原生实现的核心破解：**不依赖 LSPosed / Xposed**，安装时**动态解析** `services.jar` 的 dex 并打桩，`post-fs-data` 阶段 bind mount 到 `/system/framework/services.jar`，不修改系统分区。

## 安装 / 下载

- **最新版下载**：[GitHub Releases](https://github.com/QQ1135424526/corepatch_native/releases/latest)（或点页面顶部 Release 徽章直达），下载 `corepatch_native-<versionCode>-<version>.zip`
- KernelSU 系管理器 → 模块 → 从本地安装 → 选择 zip → 重启
- 也可在 KSU 管理器「在线模块」中搜索「核心破解·原生版」直接安装（上架审核通过后）

## v3.0.0 新特性

- **双架构**：内置 arm64 + arm32 两个静态打桩器，按 `ro.product.cpu.abi` 自动选择，覆盖 64/32 位设备
- **多版本目标**：目标表按 group 分组，加入 Android 9~13 的 PMS 单体类备用路径（`PMS.verifySignatures`、`isDowngradePermitted`、`PMS.checkDowngrade` 等），存在即打桩；必需判定改为「任一签名验证核心命中」而非固定方法
- **WebUI 控制面板**：`webroot/index.html`，可在模块页直接查看状态、打桩/启动日志，一键重新打桩、临时卸载挂载（后端 `webui.sh`）

## WebUI

模块页点模块卡片即可打开面板（KernelSU 4.x）。功能：
- 状态横幅：核心破解已内置 / 已生效 / 待重启 / 尚未打桩
- 设备、系统版本、Android/ABI、挂载状态、系统 jar MD5
- 「重新打桩」清除状态并触发自动重打；「临时卸载挂载」本次启动内恢复原 jar
- 打桩日志 / 启动日志切换查看

## 动态打桩（v2.0.0 起，v2.1.0 扩展目标）

模块内置一个静态链接的 arm64 小工具 `bin/corepatch`（C 编写，源码 `src/corepatch.c`，用 zig 交叉编译），在安装时对当前系统的 `services.jar` 实时处理：

1. 解析 zip，找到所有未压缩的 `classes*.dex`
2. 解析 dex 结构（string/type/proto/method/class_def/class_data/code_item），按 **类名 + 方法名 + 返回类型** 定位下列方法（打桩方向全部对照 LSPosed CorePatch 源码核定）：

**核心 7 处（必需，找不到则中止安装）：**

| 类 | 方法 | 打桩结果 |
| --- | --- | --- |
| `PackageManagerServiceUtils` | `verifySignatures` | `const/4 v0,0; return v0` |
| `PackageManagerServiceUtils` | `checkDowngrade`（全部 3 个重载） | `return-void` |
| `PackageManagerServiceUtils` | `canJoinSharedUserId` | `const/4 v0,1; return v0` |
| `InstallPackageHelper` | `doesSignatureMatchForPermissions` | `const/4 v0,1; return v0` |
| `ScanPackageUtils` | `assertMinSignatureSchemeIsValid` | `return-void` |
| `KeySetManagerService` | `checkUpgradeKeySetLocked` | `const/4 v0,1; return v0` |
| `KeySetManagerService` | `shouldCheckUpgradeKeySetLocked` | `const/4 v0,0; return v0` |

**CorePatch 同源扩展目标（存在即自动打桩，不存在则跳过）：**

| 类 | 方法 | 打桩结果 |
| --- | --- | --- |
| `PackageInstallerSession` | `shouldUseVerificationService` | `const/4 v0,0; return v0` |
| `VerifyingSession` | `isAdbVerificationEnabled` | `const/4 v0,0; return v0` |
| `VerificationParams` | `isVerificationEnabled` | `const/4 v0,0; return v0` |
| `PackageManagerServiceImpl` | `verifyInstallFromShell` | `return-void` |
| `PackageManagerService` | `checkDowngrade`（void 重载） | `return-void` |
| `PackageManagerService` | `checkDowngrade`（boolean 重载） | `const/4 v0,1; return v0` |
| `PackageManagerService` | `isVerificationEnabled` | `const/4 v0,0; return v0` |
| `PackageManagerService` | `doesSignatureMatchForPermissions` | `const/4 v0,1; return v0` |

3. 把原方法体替换为桩（剩余指令填 `nop`，保留 code_item 长度、寄存器数、try/catch 结构不变）
4. 重算 dex 的 adler32 checksum 与 SHA-1 signature，更新 zip 条目 CRC32（本地头 + 中央目录）
5. 输出补丁版 `services.jar` 到模块目录 `payload/services.jar`

检测到系统 jar 里这些方法已经是桩（例如刷机包自带核心破解）时返回码 2，模块跳过替换，不做任何改动。`/data/adb/corepatch_native/patch.log` 会打印每个目标的 `found/already` 数量，便于确认哪些命中。

## 启动流程

- `customize.sh`：安装时调用 `bin/corepatch` 生成 `payload/services.jar`，并记录原 jar 的 md5 到 `/data/adb/corepatch_native/src.md5`
- `post-fs-data.sh`：zygote 启动前校验 `src.md5`；若系统 jar 变了（OTA 升级）会自动重新打桩；与系统 jar 不同时清掉 `services.jar` 的 dexopt 缓存（`/data/misc/apexdata/com.android.art/dalvik-cache/arm64/system@framework@services.jar@classes.*`）、设置 SELinux 上下文 `u:object_r:system_file:s0`，然后 `mount --bind` 覆盖
- `action.sh`：模块页「执行」查看状态
- 日志：`/data/adb/corepatch_native/patch.log`、`post-fs-data.log`

## 兼容性

- 依赖 Android 14+ 的 `PackageManagerServiceUtils` 等方法结构；只要方法名/返回类型匹配就能自动打桩（其他 ROM 版本可试，打桩日志会打印每个方法的 found/already 数量）
- 若目标方法一个都找不到，安装会中止并提示不兼容，不会破坏系统
- 实测：小米17（pudding）/ HyperOS 4.0.8.0.XPCCNXM（Android 17），打桩后 `dex2oat --compiler-filter=verify` 校验通过
- 仅支持 `classes*.dex` 未压缩存储的 `services.jar`（AOSP/小米系统 jar 默认如此）

## 注意

- 与 LSPosed 版 CorePatch 功能重叠，建议二选一
- 仅用于已解锁 BL 且已 root 的设备
- 源码编译：`zig cc -target aarch64-linux-musl -Os -static -s -o bin/corepatch src/corepatch.c`
