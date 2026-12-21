#!/system/bin/sh
# KernelSU 安装脚本：刷入时动态解析 services.jar 并打桩
if ! command -v ui_print >/dev/null 2>&1; then
  ui_print() { echo "$@"; }
fi
if ! command -v abort >/dev/null 2>&1; then
  abort() { ui_print "$1"; exit 1; }
fi

BB=/data/adb/ksu/bin/busybox
[ -x "$BB" ] || BB=busybox
STATE=/data/adb/corepatch_native

ui_print "*******************************"
ui_print " 核心破解·原生版 (KernelSU)"
ui_print " 动态解析 dex 打桩 · 无需 LSPosed"
ui_print "*******************************"

SRC=/system/framework/services.jar
JAR="$MODPATH/payload/services.jar"

# 按 CPU ABI 自动选择对应架构的打桩二进制
ABI=$(getprop ro.product.cpu.abi 2>/dev/null)
case "$ABI" in
  arm64-v8a) BIN="$MODPATH/bin/corepatch" ;;
  armeabi-v7a|armeabi) BIN="$MODPATH/bin/corepatch_arm32" ;;
  *) BIN="$MODPATH/bin/corepatch" ;;
esac
chmod 755 "$MODPATH/bin/corepatch" "$MODPATH/bin/corepatch_arm32" 2>/dev/null

[ -f "$SRC" ] || abort "! 找不到 $SRC"
[ -f "$BIN" ] || abort "! 模块缺少 corepatch 二进制 ($ABI)"
chmod 755 "$BIN" "$MODPATH/post-fs-data.sh" "$MODPATH/action.sh" 2>/dev/null
ui_print "- CPU ABI: $ABI → $(basename "$BIN")"

mkdir -p "$STATE" "$MODPATH/payload"
rm -f "$JAR"

ui_print "- 正在解析 $SRC 的 dex 并打桩..."
"$BIN" "$SRC" "$JAR" > "$STATE/patch.log" 2>&1
rc=$?
SRC_MD5=$($BB md5sum "$SRC" | $BB cut -d' ' -f1)

if [ $rc -eq 0 ]; then
  echo "$SRC_MD5" > "$STATE/src.md5"
  rm -f "$STATE/already"
  ui_print "- 动态打桩成功，已生成补丁版 services.jar"
  ui_print "- 重启后由 post-fs-data 挂载生效"
elif [ $rc -eq 2 ]; then
  rm -f "$JAR"
  echo "$SRC_MD5" > "$STATE/src.md5"
  touch "$STATE/already"
  ui_print "- 系统 services.jar 已内置核心破解，模块不做替换"
  ui_print "- 安装完成，无需重启"
else
  rm -f "$JAR"
  ui_print "! 打桩失败（未找到目标方法，系统结构可能不兼容）"
  ui_print "! 详情见 $STATE/patch.log"
  abort "! 安装中止"
fi

ui_print "- 模块页点「执行」可查看状态"
