#!/system/bin/sh
# WebUI 后端：核心破解状态查询与操作
# 用法: sh webui.sh <action>
#   status     -> 输出 key=value 状态行
#   patchlog   -> 输出打桩日志
#   bootlog    -> 输出启动日志
#   repatch    -> 强制重新打桩（清状态后触发 post-fs-data）
#   unmount    -> 卸载 bind mount（临时恢复原 jar）
MODDIR=${0%/*}
BB=/data/adb/ksu/bin/busybox
[ -x "$BB" ] || BB=busybox
STATE=/data/adb/corepatch_native
SRC=/system/framework/services.jar
JAR="$MODDIR/payload/services.jar"
TARGET=/system/framework/services.jar
ACTION=${1:-status}

case "$ACTION" in
  status)
    echo "device=$(getprop ro.product.device)"
    echo "model=$(getprop ro.product.model)"
    echo "incremental=$(getprop ro.build.version.incremental)"
    echo "android=$(getprop ro.build.version.release)"
    echo "abi=$(getprop ro.product.cpu.abi)"
    if $BB grep -q " $TARGET " /proc/mounts 2>/dev/null; then
      echo "mounted=1"
    else
      echo "mounted=0"
    fi
    if [ -f "$STATE/already" ]; then
      echo "mode=rom_builtin"
    elif [ -f "$JAR" ]; then
      echo "mode=patched"
    else
      echo "mode=none"
    fi
    [ -f "$JAR" ] && echo "patched_md5=$($BB md5sum "$JAR" | $BB cut -d' ' -f1)" || echo "patched_md5="
    echo "system_md5=$($BB md5sum "$SRC" 2>/dev/null | $BB cut -d' ' -f1)"
    [ -f "$STATE/src.md5" ] && echo "recorded_md5=$(cat "$STATE/src.md5")" || echo "recorded_md5="
    ;;
  patchlog)
    [ -f "$STATE/patch.log" ] && $BB tail -30 "$STATE/patch.log" || echo "(无打桩日志)"
    ;;
  bootlog)
    [ -f "$STATE/post-fs-data.log" ] && $BB tail -30 "$STATE/post-fs-data.log" || echo "(无启动日志)"
    ;;
  repatch)
    rm -f "$STATE/already" "$STATE/src.md5" "$JAR" "$STATE/patch.log"
    echo "状态已清除，重启后由 post-fs-data 自动重新打桩并挂载"
    ;;
  unmount)
    umount "$TARGET" 2>/dev/null && echo "已卸载 services.jar 的 bind mount（本次启动内生效，重启后恢复）" || echo "当前无挂载或卸载失败"
    ;;
  *)
    echo "unknown action: $ACTION"
    exit 1
    ;;
esac
