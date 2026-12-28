#!/system/bin/sh
# Save kernel/userspace logs for post-mortem debugging on the cache partition.
# The cache partition survives reboots and is not encrypted.
mkdir -p /cache_dbg
mount -t ext4 -o rw /dev/block/platform/bootdevice/by-name/cache /cache_dbg 2>/dev/null
[ -w /cache_dbg ] || exit 0

# Preserve pstore/ramoops logs from the previous boot (kernel panic traces)
for f in /sys/fs/pstore/*; do
    [ -f "$f" ] && cat "$f" > "/cache_dbg/$(basename "$f")" 2>/dev/null
done
cat /proc/last_kmsg > /cache_dbg/last_kmsg.log 2>/dev/null
cat /tmp/recovery.log > /cache_dbg/recovery.log 2>/dev/null

n=0
while [ $n -lt 120 ]; do
    dmesg > /cache_dbg/dmesg_last.log 2>/dev/null
    logcat -d -t 100 > /cache_dbg/logcat_last.log 2>/dev/null
    echo kick > /sys/kernel/init_watchdog/init 2>/dev/null
    sleep 1
    n=$((n + 1))
done
