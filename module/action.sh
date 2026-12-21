#!/system/bin/sh
# KernelSU 模块页「执行」按钮：查看核心破解状态
MODDIR=${0%/*}
BB=/data/adb/ksu/bin/busybox
[ -x "$BB" ] || BB=busybox
STATE=/data/adb/corepatch_native
JAR="$MODDIR/payload/services.jar"
TARGET=/system/framework/services.jar

echo "=== 核心破解·原生版 状态 ==="
echo "设备: $(getprop ro.product.device) / $(getprop ro.build.version.incremental)"

if [ -f "$STATE/already" ] && [ ! -f "$JAR" ]; then
  echo "核心破解: 系统 services.jar 已内置，模块未做替换"
elif [ -f "$JAR" ]; then
  A=$($BB md5sum "$JAR" | $BB cut -d' ' -f1)
  B=$($BB md5sum "$TARGET" 2>/dev/null | $BB cut -d' ' -f1)
  echo "补丁 jar md5: $A"
  echo "系统 jar md5: $B"
  if [ "$A" = "$B" ]; then
    echo "核心破解: 已生效（当前 services.jar 为补丁版）"
  else
    echo "核心破解: 未生效（重启后由 post-fs-data 挂载）"
  fi
else
  echo "核心破解: 尚未生成补丁（请重新刷入模块）"
fi

if $BB grep -q " $TARGET " /proc/mounts 2>/dev/null; then
  echo "挂载方式: bind mount 生效中"
else
  echo "挂载方式: 未挂载"
fi

[ -f "$STATE/patch.log" ] && { echo "--- 最近打桩日志 ---"; $BB tail -4 "$STATE/patch.log"; }
[ -f "$STATE/post-fs-data.log" ] && { echo "--- 最近启动日志 ---"; $BB tail -3 "$STATE/post-fs-data.log"; }
