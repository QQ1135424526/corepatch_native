#!/system/bin/sh
# post-fs-data：zygote 启动前确保补丁版 services.jar 就绪并挂载
MODDIR=${0%/*}
BB=/data/adb/ksu/bin/busybox
[ -x "$BB" ] || BB=busybox
STATE=/data/adb/corepatch_native
SRC=/system/framework/services.jar
JAR="$MODDIR/payload/services.jar"
ABI=$(getprop ro.product.cpu.abi 2>/dev/null)
case "$ABI" in
  armeabi-v7a|armeabi) BIN="$MODDIR/bin/corepatch_arm32" ;;
  *) BIN="$MODDIR/bin/corepatch" ;;
esac
chmod 755 "$MODDIR/bin/corepatch" "$MODDIR/bin/corepatch_arm32" 2>/dev/null
LOG="$STATE/post-fs-data.log"

mkdir -p "$STATE" 2>/dev/null
log() { echo "$(date '+%m-%d %H:%M:%S') $*" >> "$LOG"; }

mount_jar() {
  [ -f "$JAR" ] || return 0
  if $BB cmp -s "$JAR" "$SRC"; then
    log "skip: system services.jar already patched"
    return 0
  fi
  # 清掉旧的 dexopt 缓存，让 ART 重新编译补丁版 services.jar
  rm -f /data/misc/apexdata/com.android.art/dalvik-cache/arm64/system@framework@services.jar@classes.* 2>/dev/null
  rm -f /data/dalvik-cache/arm64/system@framework@services.jar@classes.* 2>/dev/null
  chcon u:object_r:system_file:s0 "$JAR" 2>/dev/null
  if $BB mount --bind "$JAR" "$SRC"; then
    log "bind mount ok"
  else
    log "bind mount FAILED"
  fi
}

SRC_MD5=$($BB md5sum "$SRC" 2>/dev/null | $BB cut -d' ' -f1)
OLD_MD5=$(cat "$STATE/src.md5" 2>/dev/null)

# 与上次记录一致：直接使用现有状态
if [ -n "$SRC_MD5" ] && [ "$SRC_MD5" = "$OLD_MD5" ]; then
  [ -f "$STATE/already" ] && exit 0
  mount_jar
  exit 0
fi

# 首次启动或系统 jar 变化（OTA 升级）：重新动态打桩
if [ -x "$BIN" ] && [ -f "$SRC" ]; then
  mkdir -p "$MODDIR/payload" 2>/dev/null
  TMP="$JAR.tmp"
  "$BIN" "$SRC" "$TMP" >> "$STATE/patch.log" 2>&1
  rc=$?
  if [ $rc -eq 0 ]; then
    mv -f "$TMP" "$JAR"
    echo "$SRC_MD5" > "$STATE/src.md5"
    rm -f "$STATE/already"
    log "repatch ok"
    mount_jar
  elif [ $rc -eq 2 ]; then
    rm -f "$TMP" "$JAR"
    echo "$SRC_MD5" > "$STATE/src.md5"
    touch "$STATE/already"
    log "system services.jar already patched by rom"
  else
    rm -f "$TMP"
    log "patch failed rc=$rc, skip mount"
  fi
fi
exit 0
